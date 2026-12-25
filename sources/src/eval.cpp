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
#include "eval.h"
#include <cstdio>
#include <cstring>
#include <cmath> // round

// Defined in eval_pawn.cpp: per-thread cache of pawn-derived bitboards,
// keyed by the pawn hash (they depend only on pawn placement).
bool GetCachedPawnMaps(const POS *p, eData *e);
void StorePawnMaps(const POS *p, const eData *e);

void cEngine::ClearAll() {

    ClearPawnHash();
    ClearEvalHash();
    ClearHist();
}

void cEngine::ClearEvalHash() {

    ZEROARRAY(mEvalTT);
}

void cEngine::EvaluateMaterial(POS *p, eData *e, eColor sd) {

    eColor op = ~sd;

    int tmp = Par.np_table[p->mCnt[sd][P]] * p->mCnt[sd][N]    // knights lose value as pawns disappear
            - Par.rp_table[p->mCnt[sd][P]] * p->mCnt[sd][R];   // rooks gain value as pawns disappear

    if (p->mCnt[sd][N] > 1) tmp += Par.values[N_PAIR];        // knight pair
    if (p->mCnt[sd][R] > 1) tmp += Par.values[R_PAIR];        // rook pair
    if (p->mCnt[sd][B] > 1) tmp += Par.values[B_PAIR];        // bishop pair

    // "elephantiasis correction" for queen, idea by H.G.Mueller (nb. rookVsQueen doesn't help)

    if (p->mCnt[sd][Q])
        tmp -= Par.values[ELEPH] * (p->mCnt[op][N] + p->mCnt[op][B]);

    Add(e, sd, tmp);
}

void cEngine::EvaluatePieces(POS *p, eData *e, eColor sd) {

    U64 bb_pieces, bb_attack, bb_control, bb_possible, bb_contact, bb_zone, bb_file;
    int sq, cnt, own_p_cnt, opp_p_cnt;
    int r_on_7th = 0;
    int mob_mg = 0;
    int mob_eg = 0;
    int tropism_mg = 0;
    int tropism_eg = 0;
    int lines_mg = 0;
    int lines_eg = 0;
    int fwd_weight = 0;
    int fwd_cnt = 0;
    int outpost = 0;
    int center_control = 2 * BB.PopCnt(e->p_takes[sd] & Mask.center);

    // Init king attack zone

    eColor op = ~sd;
    int king_sq = p->KingSq(op);
    bb_zone = BB.KingAttacks(king_sq);
    bb_zone |= BB.ShiftFwd(bb_zone, op);

    // Init helper bitboards

    const U64 occ = p->OccBb();                 // occupancy is constant during eval
    const U64 own_bb = p->mClBb[sd];
    const U64 opp_takes = e->p_takes[op];
    const U64 opp_can_take = e->p_can_take[op];
    const U64 own_pawns = p->Pawns(sd);
    const U64 opp_pawns = p->Pawns(op);
    const U64 own_queens = p->Queens(sd);
    const U64 opp_queens = p->Queens(op);
    const U64 own_bishops = p->Bishops(sd);
    const U64 own_straight = p->StraightMovers(sd);
    const U64 own_diag = p->DiagMovers(sd);
    const U64 opp_kings = p->Kings(op);
    const U64 bb_king_att = BB.KingAttacks(king_sq);
    const U64 away = Mask.away[sd];
    const U64 center = Mask.center;
    const U64 outpost_map = Mask.outpost_map[sd];

    U64 n_checks = BB.KnightAttacks(king_sq) & ~own_bb & ~opp_takes;
    U64 b_checks = BB.BishAttacks(occ, king_sq) & ~own_bb & ~opp_takes;
    U64 r_checks = BB.RookAttacks(occ, king_sq) & ~own_bb & ~opp_takes;
    U64 q_checks = r_checks & b_checks;
    U64 bb_excluded = own_pawns;

    // Occupancy-independent reach tables: a slider can only attack the king
    // zone if it shares a diagonal/file with a zone square on an empty board.
    // Gating the (expensive, occupancy-dependent) king-attack magic lookup on
    // this test is exact: if the reach test fails, the attack is empty too.
    static const U64 *bish_reach = []() {
        static U64 t[64];
        for (int s = 0; s < 64; s++) t[s] = BB.BishAttacks(0, s);
        return t;
    }();
    static const U64 *rook_reach = []() {
        static U64 t[64];
        for (int s = 0; s < 64; s++) t[s] = BB.RookAttacks(0, s);
        return t;
    }();
    // Full-file bitboard per square (replaces FillNorth|FillSouth per rook).
    static const U64 *file_bb = []() {
        static U64 t[64];
        for (int s = 0; s < 64; s++) t[s] = BB.FillNorth(SqBb(s)) | BB.FillSouth(SqBb(s));
        return t;
    }();

    // Knight eval

    bb_pieces = p->Knights(sd);
    while (bb_pieces) {
        sq = BB.PopFirstBit(&bb_pieces);                    // get square

        // knight tropism to enemy king (based on Gambit Fruit)

        tropism_mg += Par.values[NTR_MG] * Dist.bonus[sq][king_sq];
        tropism_eg += Par.values[NTR_EG] * Dist.bonus[sq][king_sq];

        if (SqBb(sq) & away) {                     // forwardness (based on Toga II 3.0)
            fwd_weight += Par.values[N_FWD];
            fwd_cnt += 1;
        }

        bb_attack = BB.KnightAttacks(sq);
        bb_control = bb_attack & ~own_bb;                   // get control bitboard
        center_control += BB.PopCnt(bb_control & center);
        if (!(bb_control  & ~opp_takes & away))  // we do not attack enemy half of the board
            Add(e, sd, Par.values[N_OWH]);
        e->all_att[sd] |= bb_attack;
        e->ev_att[sd]  |= bb_control;
        if (bb_control & n_checks) e->att[sd] += Par.values[N_CHK];// check threats

        bb_possible = bb_control & ~opp_takes;              // reachable outposts
        bb_possible &= ~opp_can_take;
        bb_possible &= outpost_map;
        if (bb_possible) Add(e, sd, Par.values[N_REACH], 2);

        if (bb_attack & bb_zone) {                          // king attack
            e->wood[sd]++;
            e->att[sd] += Par.values[N_ATT1] * BB.PopCnt(bb_attack & (bb_zone & ~opp_takes));
            e->att[sd] += Par.values[N_ATT2] * BB.PopCnt(bb_attack & (bb_zone & opp_takes));
        }

        cnt = BB.PopCnt(bb_control & ~opp_takes);           // get mobility count
        mob_mg += Par.n_mob_mg[cnt];
        mob_eg += Par.n_mob_eg[cnt];

        EvaluateOutpost(p, e, sd, N, sq, &outpost);         // outpost
    }

    // Bishop eval

    bb_pieces = p->Bishops(sd);
    while (bb_pieces) {
        sq = BB.PopFirstBit(&bb_pieces);                    // get square

        // bishop tropism  to enemy king (based on Gambit Fruit)

        tropism_mg += Par.values[BTR_MG] * Dist.bonus[sq][king_sq];
        tropism_eg += Par.values[BTR_EG] * Dist.bonus[sq][king_sq];

        if (SqBb(sq) & away) {                     // forwardness (based on Toga II 3.0)
            fwd_weight += Par.values[B_FWD];
            fwd_cnt += 1;
        }

        bb_control = BB.BishAttacks(occ, sq);              // get control bitboard
        center_control += BB.PopCnt(bb_control & center);
        e->all_att[sd] |= bb_control;                       // update attack map
        e->ev_att[sd]  |= bb_control;
        if (!(bb_control & away))
             Add(e, sd, Par.values[B_OWH]);                 // we do not attack enemy half of the board
        if (bb_control & b_checks) e->att[sd] += Par.values[B_CHK];// check threats

        if (bish_reach[sq] & bb_zone) {                    // can geometrically reach king zone
            bb_attack = (own_queens == 0) ? bb_control : BB.BishAttacks(occ ^ own_queens, sq);
            if (bb_attack & bb_zone) {                      // evaluate king attacks
                e->wood[sd]++;
                e->att[sd] += Par.values[B_ATT1] * BB.PopCnt(bb_attack & (bb_zone & ~opp_takes));
                e->att[sd] += Par.values[B_ATT2] * BB.PopCnt(bb_attack & (bb_zone & opp_takes));
            }
        }

        cnt = BB.PopCnt(bb_control & ~opp_takes & ~bb_excluded); // get mobility count
        mob_mg += Par.b_mob_mg[cnt];
        mob_eg += Par.b_mob_eg[cnt];

        bb_possible = bb_control & ~opp_takes;              // reachable outposts
        bb_possible &= ~opp_can_take;
        bb_possible &= outpost_map;
        if (bb_possible) Add(e, sd, Par.values[B_REACH], 2);

        EvaluateOutpost(p, e, sd, B, sq, &outpost);         // outpost

        // Bishops side by side

        if (ShiftNorth(SqBb(sq)) & own_bishops)
            Add(e, sd, Par.values[B_TOUCH]);
        if (ShiftEast(SqBb(sq)) & own_bishops)
            Add(e, sd, Par.values[B_TOUCH]);

        // Pawns on the same square color as our bishop

        if (bbWhiteSq & SqBb(sq)) {
            own_p_cnt = BB.PopCnt(bbWhiteSq & own_pawns) - 4;
            opp_p_cnt = BB.PopCnt(bbWhiteSq & opp_pawns) - 4;
        } else {
            own_p_cnt = BB.PopCnt(bbBlackSq & own_pawns) - 4;
            opp_p_cnt = BB.PopCnt(bbBlackSq & opp_pawns) - 4;
        }

        Add(e, sd, Par.values[B_OWN_P] * own_p_cnt
                 + Par.values[B_OPP_P] * opp_p_cnt);
    }

    // Rook eval

    bb_pieces = p->Rooks(sd);
    while (bb_pieces) {
        sq = BB.PopFirstBit(&bb_pieces);                    // get square

        // rook tropism to enemy king (based on Gambit Fruit)

        tropism_mg += Par.values[RTR_MG] * Dist.bonus[sq][king_sq];
        tropism_eg += Par.values[RTR_EG] * Dist.bonus[sq][king_sq];

        if (SqBb(sq) & away) {                     // forwardness (based on Toga II 3.0)
            fwd_weight += Par.values[R_FWD];
            fwd_cnt += 1;
        }

        bb_control = BB.RookAttacks(occ, sq);              // get control bitboard
        e->all_att[sd] |= bb_control;                       // update attack map
        e->ev_att[sd] |= bb_control;

        if ((bb_control & ~own_bb & r_checks)
        && own_queens) {
            e->att[sd] += Par.values[R_CHK];                       // check threat bonus
            bb_contact = (bb_control & bb_king_att) & r_checks;     // get contact check bitboard

            while (bb_contact) {
                int contactSq = BB.PopFirstBit(&bb_contact);    // find a potential contact check
                if (p->Swap(sq, contactSq) >= 0) {              // rook exchanges are also accepted
                    e->att[sd] += Par.values[R_CONTACT];
                    break;
                }
            }
        }

        if (rook_reach[sq] & bb_zone) {                    // can geometrically reach king zone
            bb_attack = ((own_straight & ~SqBb(sq)) == 0) ? bb_control
                                                          : BB.RookAttacks(occ ^ own_straight, sq);
            if (bb_attack & bb_zone) {                          // evaluate king attacks
                e->wood[sd]++;
                e->att[sd] += Par.values[R_ATT1] * BB.PopCnt(bb_attack & (bb_zone & ~opp_takes));
                e->att[sd] += Par.values[R_ATT2] * BB.PopCnt(bb_attack & (bb_zone & opp_takes));
            }
        }

        cnt = BB.PopCnt(bb_control & ~bb_excluded);                        // get mobility count
        mob_mg += Par.r_mob_mg[cnt];
        mob_eg += Par.r_mob_eg[cnt];

        // FILE EVALUATION:

        bb_file = file_bb[sq];                              // get file

        if (bb_file & opp_queens) {                      // enemy queen on rook's file
            lines_mg += Par.values[ROQ_MG];
            lines_eg += Par.values[ROQ_EG];
        }

        if (!(bb_file & own_pawns)) {                    // no own pawns on that file
            if (!(bb_file & opp_pawns)) {
                lines_mg += Par.values[ROF_MG];
                lines_eg += Par.values[ROF_EG];
            } else {                                             // half-open file...
                if (bb_file & (opp_pawns & opp_takes)) {     // ...with defended enemy pawn
                    lines_mg += Par.values[RBH_MG];
                    lines_eg += Par.values[RBH_EG];
                } else {                                         // ...with undefended enemy pawn
                    lines_mg += Par.values[RGH_MG];
                    lines_eg += Par.values[RGH_EG];
                }
            }
        }

        // Rook on the 7th rank attacking pawns or cutting off enemy king

        if (SqBb(sq) & bb_rel_rank[sd][RANK_7]) {                // rook on 7th rank
            if (opp_pawns & bb_rel_rank[sd][RANK_7]           // attacking enemy pawns
            ||  opp_kings & bb_rel_rank[sd][RANK_8]) {        // or cutting off enemy king
                lines_mg += Par.values[RSR_MG];
                lines_eg += Par.values[RSR_EG];
                r_on_7th++;
            }
        }
    }

    // Queen eval

    bb_pieces = p->Queens(sd);
    while (bb_pieces) {
        sq = BB.PopFirstBit(&bb_pieces);                    // get square

        // queen tropism to enemy king (based on Gambit Fruit)

        tropism_mg += Par.values[QTR_MG] * Dist.bonus[sq][king_sq];
        tropism_eg += Par.values[QTR_EG] * Dist.bonus[sq][king_sq];

        if (SqBb(sq) & away) {                     // forwardness (based on Toga II 3.0)
            fwd_weight += Par.values[Q_FWD];
            fwd_cnt += 1;
        }

        U64 b_ctrl = BB.BishAttacks(occ, sq);
        U64 r_ctrl = BB.RookAttacks(occ, sq);
        bb_control = b_ctrl | r_ctrl;                       // get control bitboard
        e->all_att[sd] |= bb_control;                       // update attack map
        if (bb_control & q_checks) {                        // check threat bonus
            e->att[sd] += Par.values[Q_CHK];

            bb_contact = bb_control & bb_king_att;          // queen contact checks
            while (bb_contact) {
                int contactSq = BB.PopFirstBit(&bb_contact);    // find potential contact check square
                if (p->Swap(sq, contactSq) >= 0) {              // if check doesn't lose material, evaluate
                    e->att[sd] += Par.values[Q_CONTACT];
                    break;
                }
            }
        }

        bb_attack = 0;
        if (bish_reach[sq] & bb_zone)
            bb_attack |= (own_diag == SqBb(sq)) ? b_ctrl : BB.BishAttacks(occ ^ own_diag, sq);
        if (rook_reach[sq] & bb_zone)
            bb_attack |= (own_straight == SqBb(sq)) ? r_ctrl : BB.RookAttacks(occ ^ own_straight, sq);

        if (bb_attack & bb_zone) {                          // evaluate king attacks
            e->wood[sd]++;
            e->att[sd] += Par.values[Q_ATT1] * BB.PopCnt(bb_attack & (bb_zone & ~opp_takes));
            e->att[sd] += Par.values[Q_ATT2] * BB.PopCnt(bb_attack & (bb_zone & opp_takes));
        }

        cnt = BB.PopCnt(bb_control & ~bb_excluded);         // get mobility count
        mob_mg += Par.q_mob_mg[cnt];
        mob_eg += Par.q_mob_eg[cnt];

        if (SqBb(sq) & bb_rel_rank[sd][RANK_7]) {           // queen on 7th rank
            if (opp_pawns & bb_rel_rank[sd][RANK_7]      // attacking enemy pawns
            ||  opp_kings & bb_rel_rank[sd][RANK_8]) {   // or cutting off enemy king
                lines_mg += Par.values[QSR_MG];
                lines_eg += Par.values[QSR_EG];
            }
        }
    } // end of queen eval

    // Composite factors

    if (r_on_7th > 1) {  // two rooks on 7th rank
        lines_mg += Par.values[RS2_MG];
        lines_eg += Par.values[RS2_EG];
    }

    // Weighting eval parameters

    Add(e, sd, (Par.sd_mob[sd] * mob_mg)  / 100, (Par.sd_mob[sd] * mob_eg)  / 100);
    Add(e, sd, (Par.values[W_TROPISM] * tropism_mg) / 100, (Par.values[W_TROPISM] * tropism_eg) / 100);
    Add(e, sd, (Par.values[W_LINES] * lines_mg)     / 100, (Par.values[W_LINES] * lines_eg)     / 100);
    Add(e, sd, (Par.values[W_FWD] * fwd_bonus[fwd_cnt] * fwd_weight) / 100, 0);
    Add(e, sd, (Par.values[W_OUTPOSTS] * outpost) / 100);
    Add(e, sd, (Par.values[W_CENTER] * center_control) / 100, 0);

}

void cEngine::EvaluateKingAttack(POS *p, eData *e, eColor sd) {

    if (e->wood[sd] > 1) {
        if (e->att[sd] > 399) e->att[sd] = 399;
        if (p->mCnt[sd][Q] == 0) e->att[sd] = 0;
        Add(e, sd, (Par.danger[e->att[sd]] * Par.sd_att[sd]) / 100);
    }

}

void cEngine::EvaluateOutpost(POS *p, eData *e, eColor sd, int pc, int sq, int *outpost) {

    if (SqBb(sq) & Mask.home[sd]) {
        U64 stop = BB.ShiftFwd(SqBb(sq), sd);             // get square in front of a minor
        if (stop & p->Pawns(sd))                          // is it occupied by own pawn?
            *outpost += Par.values[BN_SHIELD];            // bonus for a pawn shielding a minor
    }

    int tmp = Par.sp_pst[sd][pc][sq];                     // get base outpost bonus
    if (tmp) {
        int mul = 0;                                      // reset outpost multiplier
        if (SqBb(sq) & ~e->p_can_take[~sd]) mul += 2; // is piece in hole of enemy pawn structure?
        if (SqBb(sq) & e->p_takes[sd]) mul += 1;          // is piece defended by own pawn?
        if (SqBb(sq) & e->two_pawns_take[sd]) mul += 1;   // is piece defended by two pawns?
        *outpost += (tmp * mul) / 2;                      // add outpost bonus
    }
}

void cEngine::EvaluatePawns(POS *p, eData *e, eColor sd) {

    U64 bb_pieces, front_span, fl_phalanx, fl_defended;
    int sq, fl_unopposed;
    eColor op = ~sd;
    int mass_mg = 0;
    int mass_eg = 0;

    const U64 own_p = p->Pawns(sd);
    const U64 opp_p = p->Pawns(op);

    bb_pieces = own_p;
    while (bb_pieces) {

        // Set data and flags

        sq = BB.PopFirstBit(&bb_pieces);
        front_span = BB.GetFrontSpan(SqBb(sq), sd);
        fl_unopposed = ((front_span & opp_p) == 0);
        fl_phalanx = (BB.ShiftSideways(SqBb(sq)) & own_p);
        fl_defended = (SqBb(sq) & e->p_takes[sd]);

        // Candidate passers

        if (fl_unopposed) {
            if (fl_phalanx || fl_defended) {
                if (BB.PopCnt((Mask.passed[sd][sq] & opp_p)) == 1)
                    AddPawns(e, sd, Par.cand_bonus_mg[sd][Rank(sq)], Par.cand_bonus_eg[sd][Rank(sq)]);
            }
        }

        // Doubled pawn

        if (front_span & own_p)
            AddPawns(e, sd, Par.values[DB_MID], Par.values[DB_END]);

        // Supported pawn

        if (fl_phalanx) {
            mass_mg += Par.sp_pst[sd][PHA_MG][sq];
            mass_eg += Par.sp_pst[sd][PHA_EG][sq];
        }
        else if (fl_defended) {
            mass_mg += Par.sp_pst[sd][DEF_MG][sq];
            mass_eg += Par.sp_pst[sd][DEF_EG][sq];
        }

        // Isolated and weak pawn

        if (!(Mask.adjacent[File(sq)] & own_p))
            AddPawns(e, sd, Par.values[ISO_MG] + Par.values[ISO_OF] * fl_unopposed, Par.values[ISO_EG]);
        else if (!(Mask.supported[sd][sq] & own_p))
            AddPawns(e, sd, Par.backward_malus_mg[File(sq)] + Par.values[BK_OPE] * fl_unopposed, Par.values[BK_END]);
    }

    AddPawns(e, sd, (mass_mg * Par.values[W_MASS]) / 100, (mass_eg * Par.values[W_MASS]) / 100);
}

void cEngine::EvaluatePassers(POS *p, eData *e, eColor sd) {

    U64 bb_pieces, bb_pawn, bb_stop;
    int sq, mg_tmp, eg_tmp, mul;
    eColor op = ~sd;
    int mg_tot = 0;
    int eg_tot = 0;

    const U64 occ = p->OccBb();
    const U64 opp_pawns = p->Pawns(op);
    const U64 opp_minors = p->Bishops(op) | p->Knights(op);
    const U64 opp_can_take = e->p_can_take[op];
    const int opp_king_sq = p->mKingSq[op];
    const int own_king_sq = p->mKingSq[sd];
    const U64 own_takes = e->p_takes[sd];
    const U64 all_att_own = e->all_att[sd];
    const U64 all_att_opp = e->all_att[op];

    bb_pieces = p->Pawns(sd);
    while (bb_pieces) {
        sq = BB.PopFirstBit(&bb_pieces);
        bb_pawn = SqBb(sq);
        bb_stop = BB.ShiftFwd(SqBb(sq), sd);

        // pawn can attack enemy piece

        if (!(bb_stop & occ)) {
            if (!(bb_stop & opp_can_take)) {
                if (BB.GetPawnControl(bb_stop, sd) & opp_minors)
                    Add(e, sd, Par.values[P_THR]);
                if (bb_pawn & (RANK_2_BB | RANK_7_BB)) { // possible attack by a double pawn move
                    U64 next = BB.ShiftFwd(bb_stop, sd);
                    if (!(next & occ)) {
                        if (!(next & opp_can_take)) {
                            if (BB.GetPawnControl(next, sd) & opp_minors)
                                Add(e, sd, Par.values[P_THR]);
                        }
                    }
                }
            }
        }

        // passed pawns

        if (!(Mask.passed[sd][sq] & opp_pawns)) {
            mul = 100;

            if (bb_pawn & own_takes) mul += Par.values[P_DEFMUL];
            if (bb_stop & own_takes) mul += Par.values[P_STOPMUL];

            if (bb_stop & occ) mul -= Par.values[P_BL_MUL];   // blocked passers score less

            else if ((bb_stop & all_att_own)  // our control of stop square
                 && (bb_stop & ~all_att_opp)) mul += Par.values[P_OURSTOP_MUL];

            else if ((bb_stop & all_att_opp)  // opp control of stop square
                 && (bb_stop & ~all_att_own)) mul -= Par.values[P_OPPSTOP_MUL];

            // in the midgame, we use just a bonus from the table
            // in the endgame, passed pawn attracts both kings.

            mg_tmp = Par.passed_bonus_mg[sd][Rank(sq)];
            eg_tmp = Par.passed_bonus_eg[sd][Rank(sq)]
                     - ((Par.passed_bonus_eg[sd][Rank(sq)] * Dist.bonus[sq][opp_king_sq]) / 30)
                     + ((Par.passed_bonus_eg[sd][Rank(sq)] * Dist.bonus[sq][own_king_sq]) / 90);

            mg_tot += (mg_tmp * mul) / 100;
            eg_tot += (eg_tmp * mul) / 100;
        }
    }

    Add(e, sd, (mg_tot * Par.values[W_PASSERS]) / 100, (eg_tot * Par.values[W_PASSERS]) / 100);
}

void cEngine::EvaluateUnstoppable(eData *e, POS *p) {

    U64 bb_pieces, bb_span;
    int w_dist = 8;
    int b_dist = 8;
    int sq, king_sq, pawn_sq, tempo, prom_dist;

    const U64 w_pawns = p->Pawns(WC);
    const U64 b_pawns = p->Pawns(BC);
    const U64 w_kings = p->Kings(WC);
    const U64 b_kings = p->Kings(BC);

    // White unstoppable passers

    if (p->mCnt[BC][N] + p->mCnt[BC][B] + p->mCnt[BC][R] + p->mCnt[BC][Q] == 0) {
        king_sq = p->KingSq(BC);
        if (p->mSide == BC) tempo = 1; else tempo = 0;
        bb_pieces = w_pawns;
        while (bb_pieces) {
            sq = BB.PopFirstBit(&bb_pieces);
            if (!(Mask.passed[WC][sq] & b_pawns)) {
                bb_span = BB.GetFrontSpan(SqBb(sq), WC);
                pawn_sq = ((WC - 1) & 56) + (sq & 7);
                prom_dist = Min(5, Dist.metric[sq][pawn_sq]);

                if (prom_dist < (Dist.metric[king_sq][pawn_sq] - tempo)) {
                    if (bb_span & w_kings) prom_dist++;
                    w_dist = Min(w_dist, prom_dist);
                }
            }
        }
    }

    // Black unstoppable passers

    if (p->mCnt[WC][N] + p->mCnt[WC][B] + p->mCnt[WC][R] + p->mCnt[WC][Q] == 0) {
        king_sq = p->KingSq(WC);
        if (p->mSide == WC) tempo = 1; else tempo = 0;
        bb_pieces = b_pawns;
        while (bb_pieces) {
            sq = BB.PopFirstBit(&bb_pieces);
            if (!(Mask.passed[BC][sq] & w_pawns)) {
                bb_span = BB.GetFrontSpan(SqBb(sq), BC);
                pawn_sq = ((BC - 1) & 56) + (sq & 7);
                prom_dist = Min(5, Dist.metric[sq][pawn_sq]);

                if (prom_dist < (Dist.metric[king_sq][pawn_sq] - tempo)) {
                    if (bb_span & b_kings) prom_dist++;
                    b_dist = Min(b_dist, prom_dist);
                }
            }
        }
    }

    if (w_dist < b_dist - 1) Add(e, WC, 0, 500);
    if (b_dist < w_dist - 1) Add(e, BC, 0, 500);
}


void cEngine::Add(eData *e, eColor sd, int mg_val, int eg_val) {

    e->mg[sd] += mg_val;
    e->eg[sd] += eg_val;
}

void cEngine::Add(eData *e, eColor sd, int val) {

    e->mg[sd] += val;
    e->eg[sd] += val;
}

void cEngine::AddPawns(eData *e, eColor sd, int mg_val, int eg_val) {

    e->mg_pawns[sd] += mg_val;
    e->eg_pawns[sd] += eg_val;
}

int cEngine::Interpolate(POS *p, eData *e) {

    int mg_tot = e->mg[WC] - e->mg[BC];
    int eg_tot = e->eg[WC] - e->eg[BC];
    int mg_phase = Min(p->mPhase, 24);
    int eg_phase = 24 - mg_phase;

    return (mg_tot * mg_phase + eg_tot * eg_phase) / 24;
}

void cEngine::EvaluateThreats(POS *p, eData *e, eColor sd) {

    int pc, sq;
    int mg = 0;
    int eg = 0;
    eColor op = ~sd;

    const U64 all_att_own = e->all_att[sd];
    const U64 all_att_opp = e->all_att[op];
    const U64 ev_att_own = e->ev_att[sd];
    const U64 opp_takes = e->p_takes[op];
    const U64 own_takes = e->p_takes[sd];

    U64 bb_undefended = p->mClBb[op];
    U64 bb_threatened = bb_undefended & own_takes;
    U64 bb_defended = bb_undefended & all_att_opp;
    U64 bb_hanging = bb_undefended & ~opp_takes;

    bb_undefended &= ~all_att_own;
    bb_undefended &= ~all_att_opp;

    bb_hanging |= bb_threatened;     // piece attacked by our pawn isn't well defended
    bb_hanging &= all_att_own;      // hanging piece has to be attacked

    bb_defended &= ev_att_own;      // N, B, R attacks (pieces attacked by pawns are scored as hanging)
    bb_defended &= ~own_takes;      // no defense against pawn attack

	const int att_on_hang_mg[7] = {  0, 15, 15, 17, 25,  0,   0 };
	const int att_on_hang_eg[7] = {  0, 23, 23, 25, 33,  0,   0 };
	const int att_on_def_mg[7]  = {  0,  8,  8, 10, 15,  0,   0 };
	const int att_on_def_eg[7]  = {  0, 12, 12, 14, 19,  0,   0 };
	const int unatt_undef_mg[7] = {  0,  5,  5,  5,  5,  0,   0 };
	const int unatt_undef_eg[7] = {  0,  9,  9,  9,  9,  0,   0 };

    // hanging pieces (attacked and undefended, based on DiscoCheck)

    while (bb_hanging) {
        sq = BB.PopFirstBit(&bb_hanging);
        pc = p->TpOnSq(sq);
        mg += att_on_hang_mg[pc];
        eg += att_on_hang_eg[pc];
    }

    // defended pieces under attack

    while (bb_defended) {
        sq = BB.PopFirstBit(&bb_defended);
        pc = p->TpOnSq(sq);
        mg += att_on_def_mg[pc];
        eg += att_on_def_eg[pc];
    }

    // unattacked and undefended

    while (bb_undefended) {
		sq = BB.PopFirstBit(&bb_undefended);
		pc = p->TpOnSq(sq);
		mg += unatt_undef_mg[pc];
		eg += unatt_undef_eg[pc];
    }

    Add(e, sd, (Par.values[W_THREATS] * mg) / 100, (Par.values[W_THREATS] * eg) / 100);
}

int cEngine::Evaluate(POS *p, eData *e) {

    // Try retrieving score from per-thread eval hashtable

    int addr = (int)(p->mHashKey & (EVAL_HASH_SIZE - 1)); // power-of-two size: & == %

    if (mEvalTT[addr].key == p->mHashKey) {
        int sc = mEvalTT[addr].score;
        return p->mSide == WC ? sc : -sc;
    }

    // Clear eval data

    e->mg[WC] = p->mMgSc[WC];
    e->mg[BC] = p->mMgSc[BC];
    e->eg[WC] = p->mEgSc[WC];
    e->eg[BC] = p->mEgSc[BC];
	e->att[WC] = e->att[BC] = 0;
	e->wood[WC] = e->wood[BC] = 0;

    // Init helper bitboards (pawn info) — cached per pawn key (pawn maps
    // depend only on pawn placement)

    const U64 w_pawns = p->Pawns(WC);
    const U64 b_pawns = p->Pawns(BC);
    const int w_king_sq = p->KingSq(WC);
    const int b_king_sq = p->KingSq(BC);

    if (!GetCachedPawnMaps(p, e)) {
        e->p_takes[WC] = BB.GetWPControl(w_pawns);
        e->p_takes[BC] = BB.GetBPControl(b_pawns);
        e->p_can_take[WC] = BB.FillNorth(e->p_takes[WC]);
        e->p_can_take[BC] = BB.FillSouth(e->p_takes[BC]);
        e->two_pawns_take[WC] = BB.GetDoubleWPControl(w_pawns);
        e->two_pawns_take[BC] = BB.GetDoubleBPControl(b_pawns);
        StorePawnMaps(p, e);
    }

    // Init or clear attack maps

    e->all_att[WC] = e->p_takes[WC] | BB.KingAttacks(w_king_sq);
    e->all_att[BC] = e->p_takes[BC] | BB.KingAttacks(b_king_sq);
    e->ev_att[WC] = 0ULL;
    e->ev_att[BC] = 0ULL;

    // Run all the evaluation subroutines

    EvaluateMaterial(p, e, WC);
    EvaluateMaterial(p, e, BC);
    EvaluatePieces(p, e, WC);
    EvaluatePieces(p, e, BC);
    EvaluatePawnStruct(p, e);
    EvaluatePassers(p, e, WC);
    EvaluatePassers(p, e, BC);
    EvaluateUnstoppable(e, p);
    EvaluateThreats(p, e, WC);
    EvaluateThreats(p, e, BC);
    Add(e, p->mSide, 14, 7); // tempo bonus

    // Evaluate patterns

    EvaluateKnightPatterns(p, e);
    EvaluateBishopPatterns(p, e);
    EvaluateKingPatterns(p, e);
    EvaluateCentralPatterns(p, e);

     EvaluateKingAttack(p, e, WC);
	EvaluateKingAttack(p, e, BC);

    // V2: one bounded initiative score. The old version stacked a dozen small
    // bonuses and could run past 1500 cp. Here a material deficit earns back at
    // most W_INITIATIVE, and only when a real king attack is present.
    {
        int cap = Par.values[W_INITIATIVE];

        if (cap > 0) {
            for (eColor sd = WC; sd < 2; ++sd) {
                eColor op = ~sd;

                int our_mat = 0, opp_mat = 0;
                for (int tp = P; tp <= Q; tp++) {
                    our_mat += p->mCnt[sd][tp] * tp_value[tp];
                    opp_mat += p->mCnt[op][tp] * tp_value[tp];
                }
                int deficit = Max(0, opp_mat - our_mat);

                // danger[] saturates at 600 (see InitTables), so dividing by
                // 6 maps attack strength to the full 0..100 range.
                int att = Max(0, Min(e->att[sd], 399));
                int initiative = Min(100, Par.danger[att] / 6);

                // No queen means no attack, same rule EvaluateKingAttack uses.
                if (p->mCnt[sd][Q] == 0) initiative = 0;

                // Pieces in the enemy king's neighbourhood turn pressure into
                // an attack. One piece near the king is pressure, not an attack.
                int near = 0;
                U64 all_our = p->mClBb[sd] & ~(sd == WC ? w_pawns : b_pawns);
                int opp_king = sd == WC ? b_king_sq : w_king_sq;
                while (all_our) {
                    int sq = BB.PopFirstBit(&all_our);
                    if (Dist.metric[sq][opp_king] < 4) near++;
                }
                if (near < 3) initiative = 0;
                else initiative = Min(100, initiative + (near - 2) * 6);

                // Compensation saturates by an exchange's worth of deficit,
                // then tapers away once we are a rook down. Past that point
                // an attack is not compensation but desperation, and a full
                // refund there funds one pointless sac after another.
                int deficit_factor = Min(100, (deficit * 100) / 350);
                if (deficit > 500) deficit_factor = Max(0, deficit_factor - (deficit - 500) / 4);
                int comp = (cap * initiative * deficit_factor) / (100 * 100);
                Add(e, sd, comp, comp / 2);
                // A sac pays off only if the attack survives the exchange:
                // few defenders left, a broken shield, our pieces still near.
                // Same deficit taper as initiative, so desperadoes starve.
                int defenders = 0;
                U64 opp_pieces = p->mClBb[op] & ~(op == WC ? w_pawns : b_pawns);
                while (opp_pieces) {
                    int dsq = BB.PopFirstBit(&opp_pieces);
                    if (Dist.metric[dsq][opp_king] < 3) defenders++;
                }
                int shield_op = BB.PopCnt((op == WC ? w_pawns : b_pawns) &
                    (Mask.ks_castle[op] | Mask.qs_castle[op]));
                int exposed = 6 - Min(6, shield_op);
                int hcap = Par.values[W_HUNT];
                if (hcap > 0 && near >= 2 && defenders <= 1 && exposed > 0) {
                    int hunt = Min(8, near + exposed - 1) * (3 - defenders);
                    int hcomp = (hcap * hunt * deficit_factor) / (24 * 100);
                    Add(e, sd, hcomp, hcomp / 2);
                }
            }
        }
    }

    // V2: the "forest" term. Tal wants mutual tension and an exposed enemy
    // king. This is the style fingerprint, not an Elo term; it is capped too.
    {
        int cap = Par.values[W_FOREST];

        if (cap > 0) {
            for (eColor sd = WC; sd < 2; ++sd) {
                eColor op = ~sd;
                int tension = BB.PopCnt(e->all_att[sd] & p->mClBb[op]);
                // Each castle mask has 6 squares; only the three rank-2/7
                // squares can hold a pawn, so the shield maxes out at 6.
                int shield = BB.PopCnt((op == WC ? w_pawns : b_pawns) & (Mask.ks_castle[op] | Mask.qs_castle[op]));
                int exposed = 6 - Min(6, shield);
                int forest = Min(16, tension + exposed);
                Add(e, sd, (cap * forest) / 16, (cap * forest) / 32);
            }
        }
    }

    // Add pawn score (which might come from hash)

    e->mg[WC] += e->mg_pawns[WC];
    e->mg[BC] += e->mg_pawns[BC];
    e->eg[WC] += e->eg_pawns[WC];
    e->eg[BC] += e->eg_pawns[BC];

    // Add asymmetric bonus for keeping certain type of pieces

    e->mg[Par.prog_side] += Par.keep_pc[Q] * p->mCnt[Par.prog_side][Q];
    e->mg[Par.prog_side] += Par.keep_pc[R] * p->mCnt[Par.prog_side][R];
    e->mg[Par.prog_side] += Par.keep_pc[B] * p->mCnt[Par.prog_side][B];
    e->mg[Par.prog_side] += Par.keep_pc[N] * p->mCnt[Par.prog_side][N];
    e->mg[Par.prog_side] += Par.keep_pc[P] * p->mCnt[Par.prog_side][P];

    // Interpolate between midgame and endgame scores

    int score = Interpolate(p, e);

    // Material imbalance evaluation (based on Crafty)

    int minor_balance = p->mCnt[WC][N] - p->mCnt[BC][N] + p->mCnt[WC][B] - p->mCnt[BC][B];
    int major_balance = p->mCnt[WC][R] - p->mCnt[BC][R] + 2 * p->mCnt[WC][Q] - 2 * p->mCnt[BC][Q];

    int x = Max(major_balance + 4, 0);
    if (x > 8) x = 8;

    int y = Max(minor_balance + 4, 0);
    if (y > 8) y = 8;

    score += Par.imbalance[x][y];

    // Weakening: add pseudo-random value to eval score

    if (Par.eval_blur) {
        int rand_mod = (Par.eval_blur / 2) - ( (p->mHashKey ^ Glob.game_key) % Par.eval_blur);
        score += rand_mod;
    }

    // Special case code for KBN vs K checkmate

    score += CheckmateHelper(p);

    // Decrease score for drawish endgames

    int draw_factor = 64;
    if (score > 0) draw_factor = GetDrawFactor(p, WC);
    if (score < 0) draw_factor = GetDrawFactor(p, BC);
    score = (score * draw_factor) / 64;

    // Ensure that returned value doesn't exceed mate score

    score = Clip(score, MAX_EVAL);

    // Save eval score in the evaluation hash table

    mEvalTT[addr].key = p->mHashKey;
    mEvalTT[addr].score = score;

    // Return score relative to the side to move

    return p->mSide == WC ? score : -score;
}
