/*
Troll personality for OpenTal - personality #8.

The design in one sentence: a sound engine with a malicious preference
ordering. The evaluation stays at the auto-tuned base (InitTrollStyle), so
the Troll is strong; everything annoying happens in root move selection,
the opening book and the taunts.

Three subsystems live here:

1. GAME TRACKING. The Firefox host sends ucinewgame and a bare FEN before
   every single move, so game boundaries cannot be trusted from commands.
   Instead the Troll watches position continuity: it remembers the position
   after the last confirmed move, diffs the incoming position against it,
   and derives the one move that was played. A jump that is not one move
   means a new game (or a takeback/FEN reset) and closes the old one.
   This also survives superseded searches: a position that un-does our last
   move is recognised as a rewind, not as an opponent move.

2. OPPONENT LEARNING + ANNOYANCE SELECTION. Habit counters (greed, blunders
   via score swing, passivity, checks) are classified from the derived moves
   and scale the annoyance weights in TrollLineChoice. Bait is real: when a
   chosen move newly exposes a piece to a lower-value enemy piece, the mark
   is kept and the opponent taking it triggers a taunt and a punishment
   focus. The eval window is the safety net - candidates are only ever
   considered within ~55cp of best, so "annoying" never means "suicidal".

3. THE BRAIN. A compact archive of finished games (~450 bytes each:
   coordinate moves + result) and a small learned state: per-book-line
   fitness (lines that lost 3+ times net are retired), three bounded bias
   knobs (-10..+10) nudged by known results, and a lifetime record. Files
   live in $OPENTAL_TROLL_DIR or ~/.local/share/opental/troll. A game killed
   mid-play by the host is lost from the archive; finished games are never
   lost twice (atomic saves, append-only archive).
*/

#include "rodent.h"
#include "book.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sys/stat.h>
#include <sys/types.h>

#if defined(_WIN32) || defined(_WIN64)
    // No POSIX mkdir/rename on the Windows build: the Troll plays, it just
    // does not persist. Everything else works identically.
    #define TROLL_PERSIST 0
#else
    #define TROLL_PERSIST 1
#endif

namespace {

const int MAX_ARCHIVE    = 2000;   // games kept in games.log
const int DROP_BATCH     = 200;    // oldest games dropped per rotation
const int MAX_FITNESS    = 4096;   // book lines the brain remembers
const int FIT_RETIRE     = -3;     // net losses before a book line is retired
const int FIT_CLAMP      = 4;
const int MAX_GAME_MOVES = 4096;   // chars of coordinate moves per archived game
const int TAUNT_COOLDOWN = 8;      // plies between taunts

bool persist_ok = false;
char troll_dir[512];

// --- brain (persistent state) ---
int brain_soundness    = 0;   // + = punished recently, play more principled
int brain_bait_bias    = 0;   // + = bait works, offer material more
int brain_deviates_bias = 0;  // + = deviating from best pays, deviate more
int stat_games = 0, stat_wins = 0, stat_losses = 0, stat_unknown = 0;
U64 fit_key[MAX_FITNESS];
int fit_val[MAX_FITNESS];
int fit_n = 0;
int archive_count = 0;

// --- current game tracking ---
bool watch_valid = false;
POS watch;  // position after the last confirmed move. A plain object, not the
            // codebase's POS x[1] idiom: that idiom dereferences element [0],
            // and watch[1] on a one-element array is an out-of-bounds write.
int my_side = -1;          // our colour this game, -1 until the first go
bool game_open = false;    // at least one move recorded
char game_moves[MAX_GAME_MOVES + 1];
int game_move_len = 0;
int game_plies = 0;
// The position the current game was tracked from. Games usually start mid-
// stream (the host reconnects into an existing board), and without this the
// archived moves cannot be replayed - they have no anchor.
char game_start_fen[128];
int game_result = 2;       // 1 win, -1 loss, 0 draw (never detected), 2 unknown
int last_from = -1, last_to = -1, last_tp = -1;  // our last move, for rewind detection
U64 book_keys[64];
int book_keys_n = 0;

// --- extension (GUI bridge) context, set by the "troll" UCI command ---
// The Firefox extension tells the engine what the page actually is: a puzzle
// (never a game - do not track), a live game, the human's colour, and the
// official result when the site says the game is over (resignation, draw,
// timeout, or the banner mate). None of that is visible from positions alone.
int  troll_context = 0;    // 0 = track games (default), 1 = puzzle (do not track)
int  human_side = -1;      // the human player's colour, -1 until the bridge says
bool extension_mode = false; // true once any troll command arrived: the GUI, not
                             // the engine, owns game results, so mate scores found
                             // mid-analysis must NOT finalise the game early.

// --- bait marks: pieces we offered, waiting to be taken ---
struct BaitMark { int sq; int pc; };
BaitMark bait[3];
int bait_n = 0;

// --- taunts ---
enum { TAUNT_BAIT, TAUNT_BUNDER, TAUNT_FLASH, TAUNT_WIN, TAUNT_LOSS, TAUNT_RETIRE, TAUNT_COUNT };

const char *taunt_bait[] = {   // opponent took the bait
    "Took the bait. That pawn was load-bearing - for my plan.",
    "Greed looks good on you. Mostly on you.",
    "Thanks for the delivery. The gift was always mine.",
    "You ate. Now comes the bill.",
    "That capture was pre-approved. By me."
};
const char *taunt_blunder[] = {   // opponent blundered (score swung 250+ cp their loss)
    "Was that the plan? It was not the plan.",
    "I'll give you a moment. Take your time with the horror.",
    "Interesting. Interesting.",
    "You had one job.",
    "The position was fine until you touched it."
};
const char *taunt_flash[] = {   // we played something flashy (check / sac / bait)
    "This is fine.",
    "You're welcome for the entertainment.",
    "I could explain this. You wouldn't like it.",
    "Every artist needs a canvas. Yours is the king.",
    "Calculating... done. You're still fine. For now."
};
const char *taunt_win[] = {   // we won
    "I told you so.",
    "Better luck at move 3.",
    "GG? I said I told you so."
};
const char *taunt_loss[] = {   // we lost
    "Lucky.",
    "Well played. Don't get used to it.",
    "Rematch. I'll bring my A game. And my B game."
};
const char *taunt_retire[] = {   // a book line got retired by the brain
    "That opening? Retired. It deserved better than us both."
};
const char **taunt_pool[TAUNT_COUNT] = {
    taunt_bait, taunt_blunder, taunt_flash, taunt_win, taunt_loss, taunt_retire
};
const int taunt_n[TAUNT_COUNT] = { 5, 5, 5, 3, 3, 1 };
int last_taunt_line[TAUNT_COUNT] = { 0, 0, 0, 0, 0, 0 };
int taunt_cooldown = 0;
int last_taunt_cat = -1;

int Clamp(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// ---------------------------------------------------------------- file I/O

void TrollPath(char *out, int n, const char *file) {
    snprintf(out, n, "%s/%s", troll_dir, file);
}

#if TROLL_PERSIST
void MkDirP(const char *path) {
    // mkdir -p, one component at a time; EEXIST is fine.
    char buf[512];
    snprintf(buf, sizeof(buf), "%s", path);
    for (char *p = buf + 1; *p; p++) {
        if (*p == '/') { *p = 0; mkdir(buf, 0700); *p = '/'; }
    }
    mkdir(buf, 0700);
}

void LoadBrain() {
    char path[600];
    TrollPath(path, sizeof(path), "brain.log");
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (!strncmp(line, "S|", 2))
            sscanf(line + 2, "%d|%d|%d|%d", &stat_games, &stat_wins, &stat_losses, &stat_unknown);
        else if (!strncmp(line, "B|", 2)) {
            char name[32]; int v;
            if (sscanf(line + 2, "%31[^|]|%d", name, &v) == 2) {
                if (!strcmp(name, "soundness"))       brain_soundness = Clamp(v, -10, 10);
                else if (!strcmp(name, "bait_bias"))  brain_bait_bias = Clamp(v, -10, 10);
                else if (!strcmp(name, "deviates_bias")) brain_deviates_bias = Clamp(v, -10, 10);
            }
        } else if (!strncmp(line, "F|", 2) && fit_n < MAX_FITNESS) {
            unsigned long long k; int v;
            if (sscanf(line + 2, "%llx|%d", &k, &v) == 2) {
                fit_key[fit_n] = (U64)k;
                fit_val[fit_n] = Clamp(v, -FIT_CLAMP, FIT_CLAMP);
                fit_n++;
            }
        }
    }
    fclose(f);
}

void SaveBrain() {
    if (!persist_ok) return;
    char path[600], tmp[620];
    TrollPath(path, sizeof(path), "brain.log");
    TrollPath(tmp, sizeof(tmp), "brain.log.tmp");
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "v1\n");
    fprintf(f, "S|%d|%d|%d|%d\n", stat_games, stat_wins, stat_losses, stat_unknown);
    fprintf(f, "B|soundness|%d\n", brain_soundness);
    fprintf(f, "B|bait_bias|%d\n", brain_bait_bias);
    fprintf(f, "B|deviates_bias|%d\n", brain_deviates_bias);
    for (int i = 0; i < fit_n; i++)
        fprintf(f, "F|%016llx|%d\n", (unsigned long long)fit_key[i], fit_val[i]);
    fclose(f);
    rename(tmp, path);
}

void RotateArchive() {
    // Keep the most recent MAX_ARCHIVE - DROP_BATCH games.
    char path[600], tmp[620];
    TrollPath(path, sizeof(path), "games.log");
    TrollPath(tmp, sizeof(tmp), "games.log.tmp");
    FILE *in = fopen(path, "r");
    if (!in) return;
    FILE *out = fopen(tmp, "w");
    if (!out) { fclose(in); return; }
    char line[8200];
    int skipped = 0;
    while (fgets(line, sizeof(line), in)) {
        if (skipped < DROP_BATCH) { skipped++; continue; }
        fputs(line, out);
    }
    fclose(in);
    fclose(out);
    rename(tmp, path);
    archive_count -= DROP_BATCH;
}

int CountArchive() {
    char path[600];
    TrollPath(path, sizeof(path), "games.log");
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int n = 0;
    char c;
    while ((c = fgetc(f)) != EOF)
        if (c == '\n') n++;
    fclose(f);
    return n;
}
#endif // TROLL_PERSIST

// ---------------------------------------------------------------- taunts

void TrollTaunt(int cat, bool force = false) {
    if (!Par.troll_talk || Par.style_id != STYLE_TROLL || Par.shut_up) return;
    if (!force && taunt_cooldown > 0) return;
    if (!force && cat == last_taunt_cat) return;  // never two of a kind in a row
    int n = taunt_n[cat];
    int pick = my_random(n);
    if (n > 1 && pick == last_taunt_line[cat]) pick = (pick + 1) % n;
    last_taunt_line[cat] = pick;
    last_taunt_cat = cat;
    taunt_cooldown = TAUNT_COOLDOWN;
    printf("info string [Troll] %s\n", taunt_pool[cat][pick]);
}

// ---------------------------------------------------------------- position diffing

struct MoveDiff {
    bool valid = false;
    int from = -1, to = -1;
    int promo_tp = -1;     // promotion piece type, -1 for none
    bool capture = false;
    int ep_victim = -1;    // square of an en-passant victim, -1 for none
    bool castle = false;
    char str[8];           // "e2e4" or "e7e8q"
};

void SqToStr(int sq, char *out) {
    out[0] = (char)('a' + (sq & 7));
    out[1] = (char)('1' + (sq >> 3));
    out[2] = 0;
}

bool PositionsEqual(const POS *a, const POS *b) {
    // Compare pieces + side only, matching OneMoveDiff's basis. Castling
    // rights and the en-passant square are NOT compared: in real play both
    // only ever change alongside a piece move, and GUIs disagree about ep
    // (the DOM board cannot reconstruct it and reports "-") while the engine
    // computes it. Comparing ep here turned "same position, different ep
    // reporting" into a false position jump, which finalized the game early
    // and shredded it into fragments.
    if (a->mSide != b->mSide)   return false;
    for (int i = 0; i < 64; i++)
        if (a->mPc[i] != b->mPc[i]) return false;
    return true;
}

void BuildDiffStr(MoveDiff *d) {
    char f[3], t[3];
    SqToStr(d->from, f);
    SqToStr(d->to, t);
    strcpy(d->str, f);
    strcat(d->str, t);
    if (d->promo_tp >= N && d->promo_tp <= Q) {
        static const char prom[5] = "nbrq";
        strncat(d->str, &prom[d->promo_tp - N], 1);
    }
}

// Derive the single move that took position a to position b.
bool OneMoveDiff(const POS *a, const POS *b, MoveDiff *d) {
    if (a->mSide == b->mSide) return false;  // a real move flips the side
    int diff[64], nd = 0;
    for (int sq = 0; sq < 64; sq++)
        if (a->mPc[sq] != b->mPc[sq]) diff[nd++] = sq;
    if (nd == 0) return false;
    eColor mover = a->mSide;

    if (nd == 2) {
        // Quiet move or capture: one square emptied, one square changed.
        int F = -1, T = -1;
        for (int i = 0; i < 2; i++) {
            int sq = diff[i];
            if (a->mPc[sq] != NO_PC && b->mPc[sq] == NO_PC) F = sq;
            else if (b->mPc[sq] != NO_PC && a->mPc[sq] != b->mPc[sq]) T = sq;
        }
        if (F < 0 || T < 0) return false;
        if (Cl(a->mPc[F]) != mover) return false;
        d->from = F;
        d->to = T;
        d->capture = (a->mPc[T] != NO_PC);
        if (Tp(b->mPc[T]) != Tp(a->mPc[F])) d->promo_tp = Tp(b->mPc[T]);
        BuildDiffStr(d);
        d->valid = true;
        return true;
    }

    if (nd == 3) {
        // En passant: mover's pawn F->T (T empty after), enemy pawn V vanishes.
        // Classify the two vacant squares by piece role, not by scan order -
        // diff[] is indexed by square, so order tells us nothing.
        int F = -1, T = -1, V = -1;
        for (int i = 0; i < 3; i++) {
            int sq = diff[i];
            if (a->mPc[sq] != NO_PC && b->mPc[sq] == NO_PC) {
                if (Cl(a->mPc[sq]) == mover && Tp(a->mPc[sq]) == P) F = sq;
                else if (Cl(a->mPc[sq]) != mover && Tp(a->mPc[sq]) == P) V = sq;
                else return false;
            } else if (b->mPc[sq] != NO_PC && a->mPc[sq] == NO_PC) T = sq;
            else return false;
        }
        if (F < 0 || T < 0 || V < 0) return false;
        if (b->mPc[T] != a->mPc[F]) return false;  // the same pawn arrived on T
        d->from = F;
        d->to = T;
        d->capture = true;
        d->ep_victim = V;
        BuildDiffStr(d);
        d->valid = true;
        return true;
    }

    if (nd == 4) {
        // Castling: king moves two files on its rank, rook joins it.
        int kf = -1, kt = -1, rf = -1, rt = -1;
        for (int i = 0; i < 4; i++) {
            int sq = diff[i];
            if (a->mPc[sq] != NO_PC && b->mPc[sq] == NO_PC) {
                if (Tp(a->mPc[sq]) == K) kf = sq; else rf = sq;
            } else if (b->mPc[sq] != NO_PC && a->mPc[sq] == NO_PC) {
                if (Tp(b->mPc[sq]) == K) kt = sq; else rt = sq;
            }
        }
        if (kf < 0 || kt < 0 || rf < 0 || rt < 0) return false;
        if (Rank(kf) != Rank(kt)) return false;
        if (Abs(File(kf) - File(kt)) != 2) return false;
        d->from = kf;
        d->to = kt;
        d->castle = true;
        BuildDiffStr(d);
        d->valid = true;
        return true;
    }

    return false;  // more than one move, or a shape no legal move produces
}

// ---------------------------------------------------------------- bait detection

// Is the piece of type tp on sq attacked by an enemy piece worth less?
// This is the bait shape: a knight hanging to a pawn, a rook to a bishop.
bool HungToLower(const POS *p, int sq, int tp, eColor enemy) {
    U64 occ = p->OccBb();
    if (tp > P && (p->PcBb(enemy, P) & BB.PawnAttacks(~enemy, sq))) return true;
    if (tp > N && (p->PcBb(enemy, N) & BB.KnightAttacks(sq)))       return true;
    if (tp > B && (p->PcBb(enemy, B) & BB.BishAttacks(occ, sq)))    return true;
    if (tp > R && (p->PcBb(enemy, R) & BB.RookAttacks(occ, sq)))    return true;
    return false;
}

bool SquareExposed(const POS *p, int sq, eColor side) {
    int pc = p->mPc[sq];
    if (pc == NO_PC || Cl(pc) != side) return false;
    int tp = Tp(pc);
    if (tp == K) return false;
    return HungToLower(p, sq, tp, ~side);
}

int ExposureCount(const POS *p, eColor side) {
    int n = 0;
    for (int sq = 0; sq < 64; sq++)
        if (SquareExposed(p, sq, side)) n++;
    return n;
}

// Remember the pieces a chosen move newly exposed, up to three marks.
void MarkBait(const POS *before, const POS *after, eColor side) {
    bait_n = 0;
    for (int sq = 0; sq < 64 && bait_n < 3; sq++) {
        if (SquareExposed(after, sq, side) && !SquareExposed(before, sq, side)) {
            bait[bait_n].sq = sq;
            bait[bait_n].pc = after->mPc[sq];
            bait_n++;
        }
    }
}

// Did the opponent's move consume a mark? Taken = taunt + punishment focus.
void CheckBait(const MoveDiff &d, const POS *after) {
    for (int i = 0; i < bait_n; ) {
        if (after->mPc[bait[i].sq] == bait[i].pc) { i++; continue; }  // still standing
        if (d.to == bait[i].sq || d.ep_victim == bait[i].sq) {
            Par.troll_offered_taken++;
            Par.troll_punish = 6;
            TrollTaunt(TAUNT_BAIT);
        }
        bait[i] = bait[bait_n - 1];  // consumed either way: taken or moved away
        bait_n--;
    }
}

// ---------------------------------------------------------------- game recording

void AppendMoveStr(const char *s, int len) {
    if (game_move_len + len + 1 > MAX_GAME_MOVES) return;  // archive truncates epic games
    if (game_move_len > 0) game_moves[game_move_len++] = ' ';
    memcpy(game_moves + game_move_len, s, len);
    game_move_len += len;
    game_moves[game_move_len] = 0;
    game_plies++;
    game_open = true;
    if (taunt_cooldown > 0) taunt_cooldown--;
}

void DiscardLastMove() {
    if (game_move_len == 0) return;
    char *sp = nullptr;
    for (int i = game_move_len - 1; i >= 0; i--)
        if (game_moves[i] == ' ') { sp = &game_moves[i]; break; }
    if (sp) { *sp = 0; game_move_len = (int)(sp - game_moves); }
    else { game_moves[0] = 0; game_move_len = 0; }
    game_plies--;
    last_from = last_to = last_tp = -1;
    if (game_plies <= 0) game_open = false;
}

// A new game (or a resumed tracking): fresh mood, fresh counters.
void ResetGameTracking() {
    game_open = false;
    game_move_len = 0;
    game_moves[0] = 0;
    game_plies = 0;
    game_result = 2;
    game_start_fen[0] = 0;
    my_side = -1;
    last_from = last_to = last_tp = -1;
    book_keys_n = 0;
    bait_n = 0;
    Par.troll_last_score = 0;
    Par.troll_score_valid = 0;
    Par.troll_opp_captures = 0;
    Par.troll_opp_blunders = 0;
    Par.troll_opp_quiet_streak = 0;
    Par.troll_opp_checks = 0;
    Par.troll_offers = 0;
    Par.troll_offered_taken = 0;
    Par.troll_deviates = 0;
    Par.troll_punish = 0;
    taunt_cooldown = 0;
    last_taunt_cat = -1;
    // Nobody knows which Troll shows up until the mood is drawn.
    Par.troll_mood = my_random(4);
    Par.troll_window = 45 + my_random(25);
    Par.draw_score = (Par.troll_mood == 2) ? -25 : -15;
}

// Whose game is this, from the archive's point of view? The human's colour
// when the bridge reported one, otherwise the side the engine tracks.
int ArchiveSide() {
    return human_side >= 0 ? human_side : my_side;
}

// Map a winner colour (WC/BC) or draw (2) to the archived W/L/D result,
// expressed from ArchiveSide()'s perspective.
int ResultFromWinner(int winner) {
    if (winner == 2) return 0;             // draw
    int as = ArchiveSide();
    if (as < 0) return 2;                  // nobody knows whose game this was
    return (winner == as) ? 1 : -1;
}

// Serialize a position to FEN so an archived game can be replayed from where
// tracking started. Halfmove/fullmove clocks are not tracked by the engine,
// so they are written as placeholders; everything a replay needs is real.
void PosToFen(const POS *p, char *out) {
    static const char pc_ch[12] = { 'P','p','N','n','B','b','R','r','Q','q','K','k' };
    int idx = 0;
    for (int rank = 7; rank >= 0; rank--) {
        int empty = 0;
        for (int file = 0; file < 8; file++) {
            int pc = p->mPc[(rank << 3) | file];
            if (pc == NO_PC) { empty++; continue; }
            if (empty) { out[idx++] = (char)('0' + empty); empty = 0; }
            out[idx++] = pc_ch[pc];
        }
        if (empty) out[idx++] = (char)('0' + empty);
        out[idx++] = (rank > 0) ? '/' : '\0';
    }
    out[idx++] = ' ';
    out[idx++] = (p->mSide == WC) ? 'w' : 'b';
    out[idx++] = ' ';
    char castle = 0;
    if (p->mCFlags & W_KS) castle |= 'K';
    if (p->mCFlags & W_QS) castle |= 'Q';
    if (p->mCFlags & B_KS) castle |= 'k';
    if (p->mCFlags & B_QS) castle |= 'q';
    if (castle) {
        // KQkq in standard order
        static const char order[4] = { 'K', 'Q', 'k', 'q' };
        for (int i = 0; i < 4; i++)
            if (castle & order[i]) out[idx++] = order[i];
    } else {
        out[idx++] = '-';
    }
    out[idx++] = ' ';
    if (p->mEpSq != NO_SQ) {
        out[idx++] = (char)('a' + File(p->mEpSq));
        out[idx++] = (char)('1' + Rank(p->mEpSq));
    } else {
        out[idx++] = '-';
    }
    out[idx++] = ' ';
    out[idx++] = '0';   // halfmove clock: not tracked
    out[idx++] = ' ';
    out[idx++] = '1';   // fullmove number: not tracked
    out[idx++] = '\0';
}

// Record a move and, if this is the first move of a game that has no anchor
// yet, pin the start FEN to the position the move came from. The init and
// boundary paths set the anchor up front, but a game that resumes after a
// mate-finalize reset has none - without this its archive line is unplayable.
// This is the single choke point every recorded move passes through (observe,
// the engine's own choice, and book moves), so the puzzle gate lives here:
// while the page is a puzzle, nothing is tracked no matter which path calls.
void AppendGameMove(const char *s, int len, const POS *before) {
    if (troll_context == 1) return;  // puzzle: never a game
    if (game_plies == 0 && game_start_fen[0] == 0 && before)
        PosToFen(before, game_start_fen);
    AppendMoveStr(s, len);
}

void AppendGameLine() {
#if TROLL_PERSIST
    if (!persist_ok) return;
    char path[600];
    TrollPath(path, sizeof(path), "games.log");
    FILE *f = fopen(path, "a");
    if (!f) return;
    char res = game_result == 1 ? 'W' : (game_result == -1 ? 'L' : (game_result == 0 ? 'D' : 'U'));
    int  as  = ArchiveSide();
    char side = as == WC ? 'w' : (as == BC ? 'b' : '?');
    // Trailing start FEN: games tracked from a mid-game board need their
    // anchor, or the moves are unplayable. Empty for games from the start.
    fprintf(f, "G|%lld|%c|%c|%d|%s|%s\n", (long long)time(nullptr), side, res,
            game_plies, game_moves, game_start_fen);
    fclose(f);
    archive_count++;
    if (archive_count >= MAX_ARCHIVE) RotateArchive();
#else
    (void)0;
#endif
}

void FitnessBump(U64 key, int delta) {
    for (int i = 0; i < fit_n; i++) {
        if (fit_key[i] == key) {
            fit_val[i] = Clamp(fit_val[i] + delta, -FIT_CLAMP, FIT_CLAMP);
            return;
        }
    }
    if (fit_n < MAX_FITNESS) {
        fit_key[fit_n] = key;
        fit_val[fit_n] = Clamp(delta, -FIT_CLAMP, FIT_CLAMP);
        fit_n++;
    }
}

int FitnessOf(U64 key) {
    for (int i = 0; i < fit_n; i++)
        if (fit_key[i] == key) return fit_val[i];
    return 0;
}

// Learn from a finished game. Only known results (mate scores) move the
// biases; unknown results still feed the archive and the game count.
void UpdateBrain() {
    for (int i = 0; i < book_keys_n; i++) {
        if (game_result == 1)       FitnessBump(book_keys[i], +1);
        else if (game_result == -1) FitnessBump(book_keys[i], -1);
    }
    if (game_result == 1) {
        stat_wins++;
        brain_soundness = Clamp(brain_soundness - 1, -10, 10);  // it worked: loosen up
        if (Par.troll_offered_taken > 0)
            brain_bait_bias = Clamp(brain_bait_bias + 1, -10, 10);
    } else if (game_result == -1) {
        stat_losses++;
        brain_soundness = Clamp(brain_soundness + 1, -10, 10);  // punished: tighten up
        if (Par.troll_offered_taken == 0 && Par.troll_offers >= 2)
            brain_bait_bias = Clamp(brain_bait_bias - 1, -10, 10);
    } else {
        stat_unknown++;
    }
    stat_games++;
}

void FinalizeGame() {
    if (!game_open || game_plies == 0) { game_open = false; return; }
    if (game_result == 1)       TrollTaunt(TAUNT_WIN, true);
    else if (game_result == -1) TrollTaunt(TAUNT_LOSS, true);
    AppendGameLine();
    UpdateBrain();
    SaveBrain();
    // Leave a clean slate. Without this the mate path (TrollSearchDone) keeps
    // the move buffer alive, so the next moves pile onto the finished game and
    // every later finalize re-archives the whole growing pile - the game gets
    // split into accumulating fragments instead of one complete record. The
    // boundary path resets again right after; that redundancy is harmless.
    ResetGameTracking();
}

void ClassifyOpponentMove(const MoveDiff &d, const POS *after) {
    // after->mSide is us: the opponent just moved.
    if (d.capture) Par.troll_opp_captures++;
    bool gave_check = after->InCheck();
    if (gave_check) Par.troll_opp_checks++;
    if (d.capture || gave_check) Par.troll_opp_quiet_streak = 0;
    else Par.troll_opp_quiet_streak++;
    CheckBait(d, after);
}

} // namespace

// ---------------------------------------------------------------- public API

// Save an in-progress game when the engine exits by any route that runs
// atexit handlers: the quit command, the goodbye path, and stdin EOF (the
// native host died, e.g. Firefox closed). Without this a game interrupted by
// shutdown was silently dropped from the archive.
static void TrollAtExit() {
    if (Par.style_id == STYLE_TROLL) TrollQuitSave();
}

void TrollBrainInit() {
    atexit(TrollAtExit);
#if TROLL_PERSIST
    const char *env = getenv("OPENTAL_TROLL_DIR");
    if (env && *env) {
        snprintf(troll_dir, sizeof(troll_dir), "%s", env);
    } else {
        const char *xdg = getenv("XDG_DATA_HOME");
        const char *home = getenv("HOME");
        if (xdg && *xdg)       snprintf(troll_dir, sizeof(troll_dir), "%s/opental/troll", xdg);
        else if (home && *home) snprintf(troll_dir, sizeof(troll_dir), "%s/.local/share/opental/troll", home);
        else return;  // no home directory: the Troll plays but does not persist
    }
    MkDirP(troll_dir);
    struct stat st;
    persist_ok = (stat(troll_dir, &st) == 0 && S_ISDIR(st.st_mode));
    if (persist_ok) {
        LoadBrain();
        archive_count = CountArchive();
    }
    for (int i = 0; i < TAUNT_COUNT; i++) last_taunt_line[i] = -1;
#endif
}

void TrollObservePosition(POS *p) {

    // Puzzles are tactics, not games: never track or archive them. The bridge
    // flips this back to 0 when a real game page appears.
    if (troll_context == 1) return;

    if (!watch_valid) {
        // First position this engine sees for the current game.
        ResetGameTracking();
        watch = *p;
        watch_valid = true;
        my_side = p->mSide;  // the side we are asked to move is ours
        PosToFen(p, game_start_fen);  // anchor for replay
        return;
    }

    if (PositionsEqual(&watch, p)) {
        if (my_side < 0) my_side = p->mSide;
        return;  // asked again: superseded search or analysis, nothing happened
    }

    MoveDiff d;
    if (!OneMoveDiff(&watch, p, &d)) {
        // Position jumped: new game, takeback or FEN reset. Close the old one.
        FinalizeGame();
        ResetGameTracking();
        watch = *p;
        watch_valid = true;
        my_side = p->mSide;
        PosToFen(p, game_start_fen);  // anchor for the new game's replay
        return;
    }

    if (my_side < 0) my_side = p->mSide;  // resumed mid-game tracking

    eColor mover = watch.mSide;

    // Rewind detection: the derived move un-does our last move, so the GUI
    // superseded our search and the board never changed. Drop our phantom
    // move instead of logging the opponent's impossible time travel.
    if (last_from >= 0 && d.from == last_to && d.to == last_from &&
        Tp(watch.mPc[d.from]) == last_tp) {
        DiscardLastMove();
        watch = *p;
        return;
    }

    AppendGameMove(d.str, (int)strlen(d.str), &watch);
    if (mover != my_side) ClassifyOpponentMove(d, p);
    watch = *p;
    watch_valid = true;
}

int TrollLineChoice(int *val, int bestPv, int bestScore, POS *p, Line *lines) {

    // Record the choice the same way on every path, so the watched position
    // and the game archive stay consistent even when no trolling happens.
    auto record = [&](int idx, bool offers) {
        int mv = lines[idx].pv[0];
        char buf[8];
        MoveToStr(mv, buf);
        AppendGameMove(buf, (int)strlen(buf), p);
        last_from = Fsq(mv);
        last_to = Tsq(mv);
        last_tp = Tp(p->mPc[Fsq(mv)]);
        watch = *p;
        watch.DoMove(mv);
        watch_valid = true;
        if (offers) {
            Par.troll_offers++;
            POS after[1];
            *after = *p;
            after->DoMove(mv);
            MarkBait(p, after, p->mSide);
        } else {
            bait_n = 0;
        }
    };

    // Gates: mates, checks and big verdicts are not trolled.
    if (bestScore > MAX_EVAL || bestScore < -MAX_EVAL) { record(bestPv, false); return bestPv; }
    if (p->InCheck())                                  { record(bestPv, false); return bestPv; }
    if (bestScore >= 250)                              { record(bestPv, false); return bestPv; }
    // Losing big is exactly when the Troll keeps playing on - no gate there.

    int window = Par.troll_window;
    int smult = 10 - brain_soundness;          // a punished Troll plays principled
    smult = Clamp(smult, 3, 20);
    window = window * smult / 10;
    if (Par.troll_opp_blunders >= 1) window += 15;  // they blunder anyway - keep complications

    // Candidate set within the window.
    int cand[MAX_PV], ndelta[MAX_PV], n = 0;
    for (int i = 1; i <= Glob.multiPv; i++) {
        int delta = bestScore - val[i];
        if (delta < 0) delta = 0;
        if (delta > window) continue;
        cand[n] = i;
        ndelta[n] = delta;
        n++;
    }
    if (n == 0) { record(bestPv, false); return bestPv; }

    // Features for the candidates only.
    bool is_check[MAX_PV], is_capture[MAX_PV], offers[MAX_PV];
    int exp_before = ExposureCount(p, p->mSide);
    for (int k = 0; k < n; k++) {
        int mv = lines[cand[k]].pv[0];
        POS tmp[1];
        *tmp = *p;
        tmp->DoMove(mv);
        is_check[k] = tmp->InCheck();
        is_capture[k] = (MoveType(mv) == EP_CAP) ||
                        (MoveType(mv) != CASTLE && p->mPc[Tsq(mv)] != NO_PC);
        offers[k] = ExposureCount(tmp, p->mSide) > exp_before;
    }

    // Annoyance weights: mood first, then habits, then the brain.
    double w_check = 30, w_capture = 22, w_offer = 45, w_quiet = 0;
    switch (Par.troll_mood) {
        case 0:  w_offer *= 2.0; w_check *= 0.6; w_capture *= 0.8; break; // baiter
        case 1:  w_check *= 2.0; w_capture *= 1.5; break;                 // showman
        case 2:  w_offer *= 0.5; w_capture *= 0.4; w_quiet = 30; break;   // grinder
        default: break;                                                    // all-round
    }
    if (Par.troll_opp_captures >= 3)     w_offer *= 1.3;    // greedy: bait more
    if (Par.troll_opp_quiet_streak >= 5) w_check *= 1.3;    // passive: poke them
    if (Par.troll_opp_blunders >= 1)     w_quiet += 10;     // blunderer: keep it messy
    if (Par.troll_punish > 0)          { w_offer *= 1.5; w_check *= 1.3; }
    w_offer *= (10 + brain_bait_bias) / 10.0;
    if (w_offer < 0) w_offer = 0;

    int weight[MAX_PV], total = 0, best_k = -1;
    for (int k = 0; k < n; k++) {
        int w = (window + 1 - ndelta[k]) * 2;   // closeness base
        if (is_check[k])   w += (int)w_check;
        if (is_capture[k]) w += (int)w_capture;
        if (offers[k])     w += (int)w_offer;
        if (w_quiet > 0 && !is_capture[k]) w += (int)w_quiet;
        if (cand[k] == bestPv) { w += 80; best_k = k; }  // best is still the favourite
        weight[k] = w;
        total += w;
    }

    int chosen_k;
    if (n >= 3 && my_random(100) < 4) {
        // Spite move: rarely, the worst acceptable candidate. Mr. Fish flavour.
        chosen_k = 0;
        for (int k = 1; k < n; k++)
            if (ndelta[k] > ndelta[chosen_k]) chosen_k = k;
    } else {
        // Deviation: sometimes demote the best move - demote, never exclude.
        if (best_k >= 0) {
            int dev_pct = 25 + brain_deviates_bias + (Par.troll_mood == 1 ? 10 : 0);
            dev_pct = Clamp(dev_pct, 5, 60);
            if (my_random(100) < dev_pct) weight[best_k] /= 4;
        }
        int r = my_random(total);
        chosen_k = n - 1;
        for (int k = 0; k < n; k++) {
            r -= weight[k];
            if (r < 0) { chosen_k = k; break; }
        }
    }

    int chosen = cand[chosen_k];
    if (chosen != bestPv) Par.troll_deviates++;
    record(chosen, offers[chosen_k]);
    if ((is_check[chosen_k] || offers[chosen_k]) && my_random(100) < 45)
        TrollTaunt(TAUNT_FLASH);
    return chosen;
}

void TrollSearchDone(int bestScore) {

    if (Par.troll_score_valid && game_open) {
        int swing = bestScore - Par.troll_last_score;
        if (swing >= 250) {
            Par.troll_opp_blunders++;
            TrollTaunt(TAUNT_BUNDER);
        }
    }
    Par.troll_last_score = bestScore;
    Par.troll_score_valid = 1;
    if (Par.troll_punish > 0) Par.troll_punish--;

    // A mate score is the only result the engine can truly know - but only
    // when the engine is the player. In extension mode it is an analyst: a
    // forced-mate score means "this side is winning forcibly", not "the game
    // is over", so finalising here would shred a live game. The site's
    // game-over event (resignation, draw, timeout, banner mate) owns the
    // result in that mode.
    if (!extension_mode) {
        eColor opp = (my_side == WC) ? BC : WC;
        if (bestScore > MAX_EVAL)       { game_result = ResultFromWinner(my_side); FinalizeGame(); }
        else if (bestScore < -MAX_EVAL) { game_result = ResultFromWinner(opp);     FinalizeGame(); }
    }
}

void TrollBookUsed(POS *p, int move) {
    U64 key = MainBook.GetPolyglotKey(p);
    if (book_keys_n < 64) book_keys[book_keys_n++] = key;
    char buf[8];
    MoveToStr(move, buf);
    AppendGameMove(buf, (int)strlen(buf), p);
    last_from = Fsq(move);
    last_to = Tsq(move);
    last_tp = Tp(p->mPc[Fsq(move)]);
    watch = *p;
    watch.DoMove(move);
    watch_valid = true;
}

bool TrollBookRetired(POS *p) {
    U64 key = MainBook.GetPolyglotKey(p);
    if (FitnessOf(key) <= FIT_RETIRE) {
        TrollTaunt(TAUNT_RETIRE, true);
        return true;
    }
    return false;
}

void TrollQuitSave() {
    FinalizeGame();
}

// Finalise the tracked game with a result the site reported (resignation,
// draw, timeout, or the banner checkmate). winner: WC, BC, or 2 for draw.
static void TrollGameOver(int winner) {
    if (troll_context == 1) return;             // a puzzle ending is not a game
    if (!game_open || game_plies == 0) return;  // nothing tracked to close
    game_result = ResultFromWinner(winner);
    FinalizeGame();
}

// Handler for the custom "troll" UCI command the native host forwards:
//   troll context puzzle|game|unknown   - what the page actually is
//   troll player w|b|none               - the human's colour
//   troll gameover w|b|draw             - the site's official result
// Any of these puts the engine in extension mode: the GUI, not the engine,
// owns game results from then on.
void TrollCommand(const char *args) {
    extension_mode = true;
    char token[80];
    const char *ptr = ParseToken(args, token, 80);
    if (!strcmp(token, "context")) {
        ParseToken(ptr, token, 80);
        if (!strcmp(token, "puzzle"))      troll_context = 1;
        else if (!strcmp(token, "game")) { troll_context = 0; watch_valid = false; }
        else                                troll_context = 0;  // unknown -> track
    } else if (!strcmp(token, "player")) {
        ParseToken(ptr, token, 80);
        if (!strcmp(token, "w"))      human_side = WC;
        else if (!strcmp(token, "b")) human_side = BC;
        else                          human_side = -1;
    } else if (!strcmp(token, "gameover")) {
        ParseToken(ptr, token, 80);
        if (!strcmp(token, "w"))         TrollGameOver(WC);
        else if (!strcmp(token, "b"))    TrollGameOver(BC);
        else if (!strcmp(token, "draw")) TrollGameOver(2);
    }
}