/*
Rodent, a UCI chess playing engine derived from Sungorus 1.4
Copyright (C) 2009-2011 Pablo Vazquez (Sungorus author)
Copyright (C) 2011-2017 Pawel Koziol

Rodent is free software: you can redistribute it and/or modify it under the terms of the GNU
General Public License as published by the Free Software Foundation, either version 3 of the
License, or (at your option) any later version.

Rodent is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without
even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
General Public License for more details.

You should have received a copy of the GNU General Public License along with this program.
If not, see <http://www.gnu.org/licenses/>.
*/

#include "rodent.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>

const int cEngine::mscSnpDepth = 3;       // Standard depth for static null move pruning
const int cEngine::mscRazorDepth = 4;     // Standard depth for razoring
const int cEngine::mscFutDepth = 8;       // Standard depth for futility pruning

										  // this variable controls when evaluation function needs to be called for the sake of pruning
const int cEngine::mscSelectiveDepth = Max(Max(mscSnpDepth, mscRazorDepth), mscFutDepth);

const int cEngine::mscRazorMargin[5] = { 0, 300, 360, 420, 480 };  // Standard margins
const int cEngine::mscFutMargin[9] = { 0, 100, 160, 220, 280, 340, 400, 460, 520 };  // Standard margins
int cEngine::msLmrSize[2][MAX_PLY][MAX_MOVES];

void cParam::InitAsymmetric(POS *p) {

	prog_side = p->mSide;

	if (prog_side == WC) { // TODO: no if/else, but progside/op_side
		sd_att[WC] = values[W_OWN_ATT];
		sd_att[BC] = values[W_OPP_ATT];
		sd_mob[WC] = values[W_OWN_MOB];
		sd_mob[BC] = values[W_OPP_MOB];
	}
	else {
		sd_att[BC] = values[W_OWN_ATT];
		sd_att[WC] = values[W_OPP_ATT];
		sd_mob[BC] = values[W_OWN_MOB];
		sd_mob[WC] = values[W_OPP_MOB];
	}
}

void cGlobals::ClearData() {

	Trans.Clear();
#ifndef USE_THREADS
	EngineSingle.ClearAll();
#else
	for (auto& engine : Engines)
		engine.ClearAll();
#endif
	should_clear = false;
}

bool cGlobals::MoveToAvoid(int move) {
	for (int i = 0; i <= MAX_PV; i++)
		if (avoidMove[i] == move) return true;
	return false;
}

void cGlobals::ClearAvoidList() {
	for (int i = 0; i <= MAX_PV; i++)
		avoidMove[i] = 0;
}

void cGlobals::SetAvoidMove(int loc, int move) {
	avoidMove[loc] = move;
}

void cEngine::InitSearch() { // static init function

							 // Set depth of late move reduction (formula based on Stockfish)

	for (int dp = 0; dp < MAX_PLY; dp++)
		for (int mv = 0; mv < MAX_MOVES; mv++) {

			int r = 0;

			if (dp != 0 && mv != 0) { // +-inf to int is undefined
				double d = log((double)dp) * log((double)Min(mv, 63)) / 1.75;
				// reduce more aggressively at high depth, less at low depth
				if (dp >= 12) d += (dp - 11) * 0.25;
				r = (int)d;
			}

			msLmrSize[0][dp][mv] = r;     // zero window node
			msLmrSize[1][dp][mv] = r - 1; // principal variation node (checking for pos. values is in `Search()`)

										  // reduction cannot exceed actual depth
			if (msLmrSize[0][dp][mv] > dp - 1) msLmrSize[0][dp][mv] = dp - 1;
			if (msLmrSize[1][dp][mv] > dp - 1) msLmrSize[1][dp][mv] = dp - 1;
		}
}

void cEngine::Think(POS *p) {

	POS curr[1];
	mPvEng[0] = 0; // clear engine's move
	mPvEng[1] = 0; // clear ponder move
	Glob.ClearAvoidList();
	mFlRootChoice = false;
	*curr = *p;
	AgeHist();
	Iterate(curr, mPvEng);
}

// Pick a line the way a person would: the best line is the favorite, but
// close alternatives get played too. Rarely, the window widens for a real
// mistake - never an absurd one.
static int HumanLineChoice(int *val, int bestPv, int bestScore) {

	int window = Par.human_window;
	if (my_random(100) < 6) window *= 3;

	int cand[MAX_PV + 1], weight[MAX_PV + 1], n = 0, total = 0;
	for (int i = 1; i <= Glob.multiPv; i++) {
		int delta = bestScore - val[i];
		if (delta < 0) delta = 0;
		if (delta > window) continue;
		cand[n] = i;
		weight[n] = (window + 1 - delta) * 2;
		if (i == bestPv) weight[n] += 60;
		total += weight[n];
		n++;
	}
	if (n == 0) return bestPv;
	int r = my_random(total);
	for (int i = 0; i < n; i++) {
		r -= weight[i];
		if (r < 0) return cand[i];
	}
	return cand[0];
}

void cEngine::MultiPv(POS * p, int * pv) {

	int val[MAX_PV + 1];
	int bestPv = 1;
	int bestScore;

	Line line[MAX_PV + 1];

	for (int i = 0; i <= MAX_PV; i++)
		val[i] = 0;

	int completed_depths = 0;

	for (mRootDepth = 1; mRootDepth <= msSearchDepth; mRootDepth++) {
		Glob.ClearAvoidList();
		bestScore = -INF;
		bestPv = 0;

		// An aborted SearchRoot returns 0 without writing pv (early exit at
		// the top of the node). Assigning that result would poison val[]
		// with a fake score that can even hijack bestPv, so keep the
		// previous depth's value whenever the search was cut off mid-way.
		int v1 = Widen(p, mRootDepth, line[1].pv, val[1]);
		if (Glob.abort_search) break;
		val[1] = v1;
		if (val[1] > bestScore) { bestPv = 1; bestScore = val[1]; };
		Glob.SetAvoidMove(1, line[1].pv[0]);

		for (int i = 2; i <= Glob.multiPv; i++) {

			int vi = Widen(p, mRootDepth, line[i].pv, val[i]);
			if (Glob.abort_search) break;
			val[i] = vi;
			if (val[i] > bestScore) { bestPv = i; bestScore = val[i]; };
			Glob.SetAvoidMove(i, line[i].pv[0]);
		}
		if (Glob.abort_search) break;

		for (int i = Glob.multiPv; i > 0; i--) {
			if (p->Legal(line[i].pv[0])) DisplayPv(i, val[i], line[i].pv);
		}

		completed_depths++;
		pv = line[1].pv;
	}

	if (bestPv == 0) {
		// Cut off during the first Widen of a depth: bestPv/bestScore were
		// reset at the top of that iteration, but val[] and line[] still
		// hold the last completed depth intact. Other styles play line[1]
		// exactly as before; the Troll reconstructs the best from the intact
		// state so its move choice and game recording still run on timed
		// searches. completed_depths guards the pathological case of an
		// abort inside the very first Widen, where line[] is still garbage.
		if (Par.style_id == STYLE_TROLL && completed_depths > 0) {
			int tBest = 1;
			for (int i = 2; i <= Glob.multiPv; i++)
				if (val[i] > val[tBest]) tBest = i;
			bestPv = TrollLineChoice(val, tBest, val[tBest], p, line);
			TrollSearchDone(val[tBest]);
			ExtractMove(line[bestPv].pv);
		} else {
			ExtractMove(line[1].pv);
		}
	}
	else {
		if (Par.style_id == STYLE_HUMAN) {
			// No abort_search guard here, same reasoning as the Troll below:
			// `go movetime` sets abort_search when the clock runs out, which
			// is the normal completion path. Guarding on it left the Human
			// playing the raw bestmove in every timed search - including the
			// extension's - so its mistake simulator never ran where it was
			// used. The aborted-Widen fix above keeps val[]/line[] consistent
			// whenever this does run.
			bestPv = HumanLineChoice(val, bestPv, bestScore);
			// Mood: a big swing changes the next move's accuracy. Blunders
			// make the Human careful, windfalls make it relax.
			int swing = bestScore - Par.human_last_score;
			if (swing < -120) Par.human_window = Max(15, Par.human_window * 3 / 5);
			else if (swing > 120) Par.human_window = Min(80, Par.human_window * 5 / 4);
			Par.human_last_score = bestScore;
		}
		if (Par.style_id == STYLE_TROLL) {
			// No abort_search guard here, unlike the Human block above:
			// `go movetime` sets abort_search when the clock runs out, which
			// is the NORMAL completion path. Guarding on it would skip the
			// Troll's move choice (and its game recording) on every timed
			// search. A mid-search quit still exits right after MultiPv
			// returns, so the extra work here is harmless.
			bestPv = TrollLineChoice(val, bestPv, bestScore, p, line);
			TrollSearchDone(bestScore);
		}
		ExtractMove(line[bestPv].pv);
	}

}

void cEngine::Iterate(POS *p, int *pv) {

	int cur_val = 0;

	// Lazy SMP works best with some depth variance,
	// so every other thread will search to depth + 1

	int offset = mcThreadId & 0x01;

	for (mRootDepth = 1 + offset; mRootDepth <= msSearchDepth; mRootDepth++) {

		// If a thread is lagging behind too much, which makes it unlikely
		// to contribute to the final result, skip the iteration.

		if (Glob.depth_reached > mDpCompleted + 1) {
			mDpCompleted++;
			continue;
		}

		// Perform actual search. Above depth 4 use an aspiration window
		// around the previous score (Widen falls back to a full window
		// on fail-high/fail-low and for shallow iterations).

		if (mcThreadId == 0)
			printf("info depth %d\n", mRootDepth);
		if (mRootDepth > 4)
			cur_val = Widen(p, mRootDepth, pv, cur_val);
		else
			cur_val = SearchRoot(p, 0, -INF, INF, mRootDepth, pv);
		if (Glob.abort_search) break;

		// Shorten search if there is only one root move available

		if (mRootDepth >= 8 && mFlRootChoice == false) break;

		// Abort search on finding checkmate score

		if (cur_val > MAX_EVAL || cur_val < -MAX_EVAL) {
			int max_mate_depth = (MATE - Abs(cur_val) + 1) + 1;
			max_mate_depth *= 4;
			max_mate_depth /= 3;
			if (max_mate_depth <= mRootDepth) {
				mDpCompleted = mRootDepth;
				break;
			}
		}

		// Set information about depth

		mDpCompleted = mRootDepth;
		if (Glob.depth_reached < mDpCompleted)
			Glob.depth_reached = mDpCompleted;
	}

	if (!Par.shut_up) Glob.abort_search = true; // for correct exit from fixed depth search
}

// Aspiration search, progressively widening the window (based on Senpai 1.0)

int cEngine::Widen(POS *p, int depth, int *pv, int lastScore) {
	int cur_val = lastScore, alpha, beta;

	// Aspiration window around the previous score: try a moderate delta,
	// then a wider one, then fall back to a full window. Repeated geometric
	// re-searches cost more root re-searches than they save when the score
	// moves between iterations.
	if (depth > 4 && Abs(lastScore) < MAX_EVAL) {
		for (int delta = 32; delta <= 128; delta *= 4) {
			alpha = lastScore - delta;
			beta = lastScore + delta;
			cur_val = SearchRoot(p, 0, alpha, beta, depth, pv);
			if (Glob.abort_search) break;
			if (cur_val > alpha && cur_val < beta)
				return cur_val;              // finished within the window
			if (Abs(cur_val) >= MAX_EVAL) break; // verify mate scores with infinite bounds
		}
	}

	cur_val = SearchRoot(p, 0, -INF, INF, depth, pv); // full window search
	return cur_val;
}

int cEngine::SearchRoot(POS *p, int ply, int alpha, int beta, int depth, int *pv) {

	int best, score = -INF, move, new_depth, new_pv[MAX_PLY];
	int mv_type, reduction, victim, last_capt, hashFlag;
	int singMove = -1, singScore = -INF;
	int mv_tried = 0;
	int mv_played[MAX_MOVES];
	int quiet_tried = 0;
	int mv_hist_score = 0;
	int best_aggr = 0;
	int best_jitter = 0;
	MOVES m[1];
	UNDO u[1];
	eData e;

	bool fl_check;
	bool flExtended;
	bool is_pv = (alpha != beta - 1);
	bool canSing = false;

	// EARLY EXIT AND NODE INITIALIZATION

	Glob.nodes++;
	Slowdown();
	if (Glob.abort_search && mRootDepth > 1) return 0;
	if (ply) *pv = 0;
	if (p->IsDraw() && ply) return p->DrawScore();
	move = 0;

	// RETRIEVE MOVE FROM TRANSPOSITION TABLE

	if (Trans.Retrieve(p->mHashKey, &move, &score, &hashFlag, alpha, beta, depth, ply)) {
		if (score >= beta) UpdateHistory(p, -1, move, depth, ply);
		if (!is_pv) return score;
	}

	// PREPARE FOR SINGULAR EXTENSION, SENPAI-STYLE

	if (is_pv && depth > 5) {
		if (Trans.Retrieve(p->mHashKey, &singMove, &singScore, &hashFlag, alpha, beta, depth - 4, ply)) {
			if (hashFlag & LOWER) canSing = true;
		}
	}

	// SAFEGUARD AGAINST REACHING MAX PLY LIMIT

	if (ply >= MAX_PLY - 1) {
		int eval = Evaluate(p, &e);
#ifdef USE_RISKY_PARAMETER
		eval = EvalScaleByDepth(p, ply, eval);
#endif
		return eval;
	}

	fl_check = p->InCheck();

	// INTERNAL ITERATIVE DEEPENING

	if (is_pv
		&& !fl_check
		&& !move
		&& depth > 6) {
		Search(p, ply, alpha, beta, depth - 2, false, -1, -1, pv);
		Trans.RetrieveMove(p->mHashKey, &move);
	}

	// PREPARE FOR MAIN SEARCH

	best = -INF;
	InitMoves(p, m, move, Refutation(move), -1, ply);

	// MAIN LOOP

	while ((move = NextMove(m, &mv_type))) {

		// MAKE MOVE

		mv_hist_score = mHistory[p->mPc[Fsq(move)]][Tsq(move)];
		victim = p->TpOnSq(Tsq(move));
		if (victim != NO_TP) last_capt = Tsq(move);
		else last_capt = -1;
		p->DoMove(move, u);
		if (p->Illegal()) { p->UndoMove(move, u); continue; }

		// DON'T SEARCH THE SAME MOVES IN MULTI-PV MODE 

		if (Glob.MoveToAvoid(move)) { p->UndoMove(move, u); continue; }

		// Root bias on PVS bound scores promoted fail-low queen grabs to best
		// move. Tal style lives in the eval, not in overriding the search.
		int aggr = 0;

		// Per-thread xorshift: rand() is shared global state under Lazy SMP.
		int jitter = 0;
		if (Par.tal_random && !ply) {
			unsigned int r = mTalRng ? mTalRng : (0x9E3779B9u ^ (mcThreadId + 1) * 2654435761u);
			r ^= r << 13; r ^= r >> 17; r ^= r << 5;
			mTalRng = r;
			jitter = (int)(r % 12);
		}

		// GATHER INFO ABOUT THE MOVE

		flExtended = false;
		mv_played[mv_tried] = move;
		mv_tried++;
		if (!ply && mv_tried > 1) mFlRootChoice = true;
		if (mv_type == MV_NORMAL) quiet_tried++;
		if (ply == 0 && !Par.shut_up && depth > 16 && Glob.thread_no == 1)
			DisplayCurrmove(move, mv_tried);

		// SET NEW SEARCH DEPTH

		new_depth = depth - 1;

		// EXTENSIONS

		// 1. check extension

		if (is_pv || depth < 12) {
			if (p->InCheck()) { new_depth += 1; flExtended = true; }
		}

		// 2. pawn to 7th rank extension at the tips of pv-line

		if (is_pv
			&& depth < 6
			&& p->TpOnSq(Tsq(move)) == P
			&& (SqBb(Tsq(move)) & (RANK_2_BB | RANK_7_BB))) {
			new_depth += 1; flExtended = true;
		};

		// 3. singular extension, Senpai-style

		if (is_pv && depth > 5 && move == singMove && canSing && !flExtended) {
			int new_alpha = -singScore - 50;
			int mockPv;
			int sc = Search(p, ply, new_alpha, new_alpha - 1, depth - 4, false, -1, -1, &mockPv);
			if (sc <= new_alpha) { new_depth += 1; flExtended = true; }
		}

		// LMR 1: NORMAL MOVES

		reduction = 0;

		if (depth > 2
			&& mv_tried > 3
			&& !fl_check
			&& !p->InCheck()
			&& msLmrSize[is_pv][depth][mv_tried] > 0
			&& mv_type == MV_NORMAL
			&& mv_hist_score < Par.hist_limit
			&& MoveType(move) != CASTLE) {

		// read reduction amount from the table

			reduction = (int)msLmrSize[is_pv][depth][mv_tried];

			// Increase reduction on bad history score

			if (mv_hist_score < 0
				&& new_depth - reduction >= 2)
				reduction++;

			new_depth = new_depth - reduction;
		}

	research:

		// PRINCIPAL VARIATION SEARCH

		if (best == -INF)
			score = -Search(p, ply + 1, -beta, -alpha, new_depth, false, move, last_capt, new_pv);
		else {
			score = -Search(p, ply + 1, -alpha - 1, -alpha, new_depth, false, move, last_capt, new_pv);
			if (!Glob.abort_search && score > alpha && score < beta)
				score = -Search(p, ply + 1, -beta, -alpha, new_depth, false, move, last_capt, new_pv);
		}

		// DON'T REDUCE A MOVE THAT SCORED ABOVE ALPHA

		if (score > alpha && reduction) {
			new_depth = new_depth + reduction;
			reduction = 0;
			goto research;
		}

		// UNDO MOVE

		p->UndoMove(move, u);
		if (Glob.abort_search && mRootDepth > 1) return 0;

		// BETA CUTOFF

		if (score >= beta) {
			if (!fl_check) {
				UpdateHistory(p, -1, move, depth, ply);
				for (int mv = 0; mv < mv_tried; mv++) {
					DecreaseHistory(p, mv_played[mv], depth);
				}
			}
			Trans.Store(p->mHashKey, move, score, LOWER, depth, ply);

			// At root, change the best move and show the new pv

			if (!ply) {
				BuildPv(pv, new_pv, move);
				if (Glob.multiPv == 1) DisplayPv(0, score, pv);
			}

			return score;
		}

		// NEW BEST MOVE (jitter is the only bias left, and only with TalRandom)

		if (score + aggr + jitter > best + best_aggr + best_jitter) {
			best = score;
			best_aggr = aggr;
			best_jitter = jitter;
			// pv must track the chosen move even when its raw score did not
			// raise alpha - otherwise TT gets a wrong EXACT score for another move.
			BuildPv(pv, new_pv, move);
			if (score > alpha) alpha = score;
			if (Glob.multiPv == 1) DisplayPv(0, score, pv);
		}

		// TalRandom: if jitter picked a move that didn't actually raise alpha,
		// don't let it corrupt the TT with a fake EXACT score.
		// The EXACT flag should only be set when the stored move's raw score >= alpha.

	} // end of main loop

	  // RETURN CORRECT CHECKMATE/STALEMATE SCORE

	if (best == -INF)
		return p->InCheck() ? -MATE + ply : p->DrawScore();

	// SAVE RESULT IN THE TRANSPOSITION TABLE

	if (*pv) {
		if (!fl_check) {
			UpdateHistory(p, -1, *pv, depth, ply);
			for (int mv = 0; mv < mv_tried; mv++) {
				DecreaseHistory(p, mv_played[mv], depth);
			}
		}
		// Only store EXACT if the chosen move's raw score actually >= alpha.
		// TalRandom jitter can pick a lower-scoring move; don't corrupt TT with fake EXACT.
		int tt_flag = (best >= alpha) ? EXACT : UPPER;
		Trans.Store(p->mHashKey, *pv, best, tt_flag, depth, ply);
	}
	else
		Trans.Store(p->mHashKey, 0, best, UPPER, depth, ply);

	return best;
}


int cEngine::Search(POS *p, int ply, int alpha, int beta, int depth, bool was_null, int last_move, int last_capt_sq, int *pv) {

	int best, score = -INF, null_score, move, new_depth, new_pv[MAX_PLY];
	int mv_type, reduction, victim, last_capt, hashFlag, nullHashFlag;
	int null_refutation = -1, ref_sq = -1, singMove = -1, singScore = -INF;
	int mv_tried = 0;
	int mv_played[MAX_MOVES];
	int quiet_tried = 0;
	int mv_hist_score = 0;
	MOVES m[1];
	UNDO u[1];
	eData e;

	bool fl_check;
	bool flExtended;
	bool fl_futility = false;
	bool did_null = false;
	bool is_pv = (alpha != beta - 1);
	bool sherwinFlag;
	bool canSing = false;

	// QUIESCENCE SEARCH ENTRY POINT

	if (depth <= 0) return QuiesceChecks(p, ply, alpha, beta, pv);

	// EARLY EXIT AND NODE INITIALIZATION

	Glob.nodes++;
	Slowdown();
	if (Glob.abort_search && mRootDepth > 1) return 0;
	*pv = 0;
	if (p->IsDraw()) return p->DrawScore();
	move = 0;

	// MATE DISTANCE PRUNING

	int checkmating_score = MATE - ply;
	if (checkmating_score < beta) {
		beta = checkmating_score;
		if (alpha >= checkmating_score)
			return alpha;
	}

	int checkmated_score = -MATE + ply;
	if (checkmated_score > alpha) {
		alpha = checkmated_score;
		if (beta <= checkmated_score)
			return beta;
	}

	// RETRIEVE MOVE FROM TRANSPOSITION TABLE

	if (Trans.Retrieve(p->mHashKey, &move, &score, &hashFlag, alpha, beta, depth, ply)) {
		if (score >= beta) UpdateHistory(p, last_move, move, depth, ply);
		if (!is_pv) return score;
	}

	// PREPARE FOR SINGULAR EXTENSION, SENPAI-STYLE

	if (is_pv && depth > 5) {
		if (Trans.Retrieve(p->mHashKey, &singMove, &singScore, &hashFlag, alpha, beta, depth - 4, ply)) {
			if (hashFlag & LOWER) canSing = true;
		}
	}

	// SAFEGUARD AGAINST REACHING MAX PLY LIMIT

	if (ply >= MAX_PLY - 1) {
		int eval = Evaluate(p, &e);
#ifdef USE_RISKY_PARAMETER
		eval = EvalScaleByDepth(p, ply, eval);
#endif
		return eval;
	}

	fl_check = p->InCheck();

	// CAN WE PRUNE THIS NODE?

	int fl_prunable_node = !fl_check
		&& !is_pv
		&& alpha > -MAX_EVAL
		&& beta < MAX_EVAL;

	// GET EVAL SCORE IF NEEDED FOR PRUNING/REDUCTION DECISIONS

	int eval = 0;
	if (fl_prunable_node
		&& (!was_null || depth <= mscSelectiveDepth)) {
		eval = Evaluate(p, &e);
#ifdef USE_RISKY_PARAMETER
		eval = EvalScaleByDepth(p, ply, eval);
#endif
	}

	// BETA PRUNING / STATIC NULL MOVE

	if (fl_prunable_node
		&& depth <= mscSnpDepth
		&& !was_null) {
		int sc = eval - 120 * depth;
		if (sc > beta) return sc;
	}

	// NULL MOVE

	if (depth > 1
		&& !was_null
		&& fl_prunable_node
		&& p->MayNull()
		&& eval >= beta) {

		did_null = true;

		// V2: shallower null-move reduction keeps tactical compensation alive.
		new_depth = depth - ((700 + 67 * depth) / 256)
			- Min(2, (eval - beta) / 300);

		// omit null move search if normal search to the same depth wouldn't exceed beta
		// (sometimes we can check it for free via hash table)

		if (Trans.Retrieve(p->mHashKey, &move, &null_score, &nullHashFlag, alpha, beta, new_depth, ply)) {
			if (null_score < beta) goto avoid_null;
		}

		p->DoNull(u);
		if (new_depth <= 0) score = -QuiesceChecks(p, ply + 1, -beta, -beta + 1, new_pv);
		else                score = -Search(p, ply + 1, -beta, -beta + 1, new_depth, true, 0, -1, new_pv);

		// get location of a piece whose capture refuted null move
		// its escape will be prioritised in the move ordering

		Trans.Retrieve(p->mHashKey, &null_refutation, &null_score, &nullHashFlag, alpha, beta, depth, ply);
		if (null_refutation > 0) ref_sq = Tsq(null_refutation);

		p->UndoNull(u);
		if (Glob.abort_search && mRootDepth > 1) return 0;

		// do not return unproved mate scores, Stockfish-style

		if (score >= MAX_EVAL) score = beta;

		if (score >= beta) {

			// verification search

			if (new_depth > 8)
				score = Search(p, ply, alpha, beta, new_depth - 5, true, last_move, last_capt_sq, pv);

			if (Glob.abort_search && mRootDepth > 1) return 0;
			if (score >= beta) return score;
		}
	} // end of null move code

avoid_null:

	// RAZORING (based on Toga II 3.0)

	if (fl_prunable_node
		&& !move
		&& !was_null
		&& !(p->Pawns(p->mSide) & bb_rel_rank[p->mSide][RANK_7]) // no pawns to promote in one move
		&& depth <= mscRazorDepth) {
		int threshold = beta - mscRazorMargin[depth];

		if (eval < threshold) {
			score = QuiesceChecks(p, ply, alpha, beta, pv);
			if (score < threshold) return score;
		}
	} // end of razoring code

	  // INTERNAL ITERATIVE DEEPENING
	// PV nodes get a shallow reduction, cut (null-window) nodes a deeper
	// one: there a TT move mainly serves ordering, so it can be cheaper.
	if (!fl_check
		&& !move
		&& depth > 6) {
		Search(p, ply, alpha, beta, is_pv ? depth - 2 : depth - 4, false, -1, last_capt_sq, pv);
		Trans.RetrieveMove(p->mHashKey, &move);
	}

	// PREPARE FOR MAIN SEARCH

	best = -INF;
	InitMoves(p, m, move, Refutation(move), ref_sq, ply);

	// MAIN LOOP

	while ((move = NextMove(m, &mv_type))) {

		// SET FUTILITY PRUNING FLAG
		// before the first applicable move is tried

		if (mv_type == MV_NORMAL
			&& quiet_tried == 0
			&& fl_prunable_node
			&& depth <= mscFutDepth) {
			if (eval + mscFutMargin[depth] < beta) fl_futility = true;
		}

		// MAKE MOVE

		mv_hist_score = mHistory[p->mPc[Fsq(move)]][Tsq(move)];
		victim = p->TpOnSq(Tsq(move));
		if (victim != NO_TP) last_capt = Tsq(move);
		else last_capt = -1;

		// V2: reductions delete sacrifices before the attack behind them can be
		// seen. Only tag real material drops - routine minor-for-pawn captures
		// are not sacrifices and must stay pruneable.
		bool fl_sac = false;
		int att_tp = p->TpOnSq(Fsq(move));
		if (victim != NO_TP) {
			// giving up a major for a minor/pawn, or trading down at a real loss
			fl_sac = (att_tp >= R && victim <= B)
			      || (tp_value[att_tp] > tp_value[victim] + 150);
		} else if (att_tp != P && att_tp != K) {
			// quiet piece move onto a square the opponent attacks
			if (p->IsAttacked(Tsq(move), ~p->mSide)) fl_sac = true;
		}

		p->DoMove(move, u);
		if (p->Illegal()) { p->UndoMove(move, u); continue; }

		// GATHER INFO ABOUT THE MOVE

		flExtended = false;
		mv_played[mv_tried] = move;
		mv_tried++;
		if (!ply && mv_tried > 1) mFlRootChoice = true;
		if (mv_type == MV_NORMAL) quiet_tried++;
		if (ply == 0 && !Par.shut_up && depth > 16 && Glob.thread_no == 1)
			DisplayCurrmove(move, mv_tried);

		// SET NEW SEARCH DEPTH

		new_depth = depth - 1;

		// EXTENSIONS

		// 1. check extension

		if (is_pv || depth < 12) {
			// only extend (and only flag an extension) when actually in check
			if (p->InCheck()) { new_depth += 1; flExtended = true; }
		};

		// 2. recapture extension - Tal recaptures to maintain initiative

		if (Tsq(move) == last_capt_sq) { new_depth += 1; flExtended = true; };

		// 3. pawn to 7th rank extension at the tips of pv-line

		if (is_pv
			&& depth < 6
			&& p->TpOnSq(Tsq(move)) == P
			&& (SqBb(Tsq(move)) & (RANK_2_BB | RANK_7_BB))) {
			new_depth += 1; flExtended = true;
		};

		// 4. singular extension, Senpai-style

		if (is_pv && depth > 5 && move == singMove && canSing && flExtended == false) {
			int new_alpha = -singScore - 50;
			int mockPv;
			int sc = Search(p, ply, new_alpha, new_alpha - 1, depth - 4, false, -1, -1, &mockPv);
			if (sc <= new_alpha) { new_depth += 1; flExtended = true; }
		}

		// FUTILITY PRUNING

		if (fl_futility
			&& !p->InCheck()
			&& mv_hist_score < Par.hist_limit
			&& (mv_type == MV_NORMAL)
			&& mv_tried > 1
			&& !fl_sac) {
			p->UndoMove(move, u); continue;
		}

		// LATE MOVE PRUNING

		if (fl_prunable_node
			&& depth <= 3
			&& quiet_tried > 3 * depth
			&& !p->InCheck()
			&& mv_hist_score < Par.hist_limit
			&& mv_type == MV_NORMAL) {
			p->UndoMove(move, u); continue;
		}

		// set flag responsible for increasing reduction

		sherwinFlag = false;

		if (did_null && depth > 2 && !p->InCheck()) {
			int q_score = QuiesceChecks(p, ply, -beta, -beta + 1, pv);
			if (q_score >= beta) sherwinFlag = true;
		}

		// LMR 1: NORMAL MOVES

		reduction = 0;

		if (depth > 2
			&& mv_tried > 3
			&& !fl_check
			&& !p->InCheck()
			&& msLmrSize[is_pv][depth][mv_tried] > 0
			&& mv_type == MV_NORMAL
			&& mv_hist_score < Par.hist_limit
			&& MoveType(move) != CASTLE
			&& !fl_sac) {

		// read reduction amount from the table

			reduction = (int)msLmrSize[is_pv][depth][mv_tried];

			if (sherwinFlag
					&& new_depth - reduction >= 2)
					reduction++;

			// Increase reduction on bad history score

			if (mv_hist_score < 0
				&& new_depth - reduction >= 2)
				reduction++;

			new_depth = new_depth - reduction;
		}

		// LMR 2: MARGINAL REDUCTION OF BAD CAPTURES

		if (depth > 2
			&& mv_tried > 6
			&& alpha > -MAX_EVAL && beta < MAX_EVAL
			&& !fl_check
			&& !p->InCheck()
			&& (mv_type == MV_BADCAPT)
			&& !is_pv
			&& !fl_sac) {
			reduction = 1;
			new_depth -= reduction;
		}

	research:

		// PRINCIPAL VARIATION SEARCH

		if (best == -INF)
			score = -Search(p, ply + 1, -beta, -alpha, new_depth, false, move, last_capt, new_pv);
		else {
			score = -Search(p, ply + 1, -alpha - 1, -alpha, new_depth, false, move, last_capt, new_pv);
			if (!Glob.abort_search && score > alpha && score < beta)
				score = -Search(p, ply + 1, -beta, -alpha, new_depth, false, move, last_capt, new_pv);
		}

		// DON'T REDUCE A MOVE THAT SCORED ABOVE ALPHA

		if (score > alpha && reduction) {
			new_depth = new_depth + reduction;
			reduction = 0;
			goto research;
		}

		// UNDO MOVE

		p->UndoMove(move, u);
		if (Glob.abort_search && mRootDepth > 1) return 0;

		// BETA CUTOFF

		if (score >= beta) {
			if (!fl_check) {
				UpdateHistory(p, last_move, move, depth, ply);
				for (int mv = 0; mv < mv_tried; mv++) {
					DecreaseHistory(p, mv_played[mv], depth);
				}
			}
			Trans.Store(p->mHashKey, move, score, LOWER, depth, ply);

			return score;
		}

		// NEW BEST MOVE

		if (score > best) {
			best = score;
			if (score > alpha) {
				alpha = score;
				BuildPv(pv, new_pv, move);
			}
		}

	} // end of main loop

	  // RETURN CORRECT CHECKMATE/STALEMATE SCORE

	if (best == -INF)
		return p->InCheck() ? -MATE + ply : p->DrawScore();

	// SAVE RESULT IN THE TRANSPOSITION TABLE

	if (*pv) {
		if (!fl_check) {
			UpdateHistory(p, last_move, *pv, depth, ply);
			for (int mv = 0; mv < mv_tried; mv++) {
				DecreaseHistory(p, mv_played[mv], depth);
			}
		}
		Trans.Store(p->mHashKey, *pv, best, EXACT, depth, ply);
	}
	else
		Trans.Store(p->mHashKey, 0, best, UPPER, depth, ply);

	return best;
}

U64 GetNps(int elapsed) {

	U64 nps = 0;
	if (elapsed) nps = (Glob.nodes * 1000) / elapsed;
	return nps;
}

void DisplayCurrmove(int move, int tried) {

	if (!Glob.is_console) {
		printf("info currmove ");
		PrintMove(move);
		printf(" currmovenumber %d \n", tried);
	}
}

void cEngine::DisplayPv(int multipv, int score, int *pv) {

	// don't display information from threads that are late

	if (mRootDepth < Glob.depth_reached) return;

	const char *type; char pv_str[512];
	int64_t elapsed64 = GetMS() - msStartTime;
	int elapsed = (int)elapsed64;
	U64 nps = GetNps(elapsed);

	if (score > MAX_EVAL) {
		type = "mate";
		score = (MATE - score + 1) / 2;  // mate in N moves
		if (score <= 0) score = 1;       // guard against mate 0
	} else if (score < -MAX_EVAL) {
		type = "mate";
		score = (-MATE - score) / 2;     // mated in N moves (negative)
		if (score >= 0) score = -1;      // guard against mate 0
	} else {
		type = "cp";
	}

	PvToStr(pv, pv_str);

	if (multipv == 0)
		printf("info depth %d time %d nodes %" PRIu64 " nps %" PRIu64 " score %s %d pv %s\n",
			mRootDepth, elapsed, (U64)Glob.nodes, nps, type, score, pv_str);
	else
		printf("info depth %d multipv %d time %d nodes %" PRIu64 " nps %" PRIu64 " score %s %d pv %s\n",
			mRootDepth, multipv, elapsed, (U64)Glob.nodes, nps, type, score, pv_str);
}

void CheckTimeout() {

	char command[4096]; // enlarged from 80 so a long mid-search command buffered below is not truncated

	if (InputAvailable()) {
		ReadLine(command, sizeof(command));
		if (strcmp(command, "stop") == 0)
			Glob.abort_search = true;
		else if (strcmp(command, "quit") == 0) {
#ifndef USE_THREADS
			exit(0);
#else
			Glob.abort_search = true;
			Glob.goodbye = true; // will crash if just `exit()`. should wait until threads are terminated
#endif
		}
		else if (strcmp(command, "ponderhit") == 0)
			Glob.pondering = false;
		else
			// Not a search-control command: buffer it for the main UCI loop to
			// handle after the search instead of dropping it. Previously an
			// isready sent mid-search was consumed here and lost, so the GUI
			// never received its readyok. stop/quit/ponderhit are unaffected.
			QueuePendingCommand(command);
	}

	if (!Glob.pondering && cEngine::msMoveTime >= 0 && GetMS() - cEngine::msStartTime >= cEngine::msMoveTime)
		Glob.abort_search = true;
}

void cEngine::Slowdown() {

	// Handling search limited by the number of nodes

	if (msMoveNodes > 0) {
		if (Glob.nodes >= (unsigned)msMoveNodes)
			Glob.abort_search = true;
	}

	// Handling slowdown for weak levels

	if (Par.nps_limit && mRootDepth > 1) {
		int64_t time = GetMS() - msStartTime + 1;
		int nps = (int)GetNps((int)time);
		while (nps > Par.nps_limit) {
			WasteTime(10);
			time = GetMS() - msStartTime + 1;
			nps = (int)GetNps((int)time);
			if ((!Glob.pondering && msMoveTime >= 0 && GetMS() - msStartTime >= msMoveTime)) {
				Glob.abort_search = true;
				return;
			}
		}
	}

	// If Rodent is compiled as a single-threaded engine, Slowdown()
	// function assumes additional role and enforces time control
	// handling.

#ifndef USE_THREADS
	if ((!(Glob.nodes & 2047))
		&& !Glob.is_testing
		&&   mRootDepth > 1) CheckTimeout();
#endif

	// for MultiPv

	if (Glob.multiPv > 1) {
		if ((!(Glob.nodes & 2047))
			&& !Glob.is_testing
			&&   mRootDepth > 1) CheckTimeout();
	}

}

int POS::DrawScore() const {

	if (mSide == Par.prog_side) return -Par.draw_score;
	else                        return  Par.draw_score;
}
