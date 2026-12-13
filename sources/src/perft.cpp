/*
OpenTal - perft (move generation correctness / speed test), UCI command "perft <depth>"
*/
#include "rodent.h"
#include <cstdio>
#include <cinttypes>

static U64 PerftRec(POS *p, int depth) {
    if (depth == 0) return 1;

    int list[MAX_MOVES];
    int *last = p->GenerateCaptures(list);
    last = p->GenerateQuiet(last);

    U64 nodes = 0;
    UNDO u[1];
    for (int *mp = list; mp < last; mp++) {
        int move = *mp;
        p->DoMove(move, u);
        if (p->Illegal()) { p->UndoMove(move, u); continue; }
        nodes += PerftRec(p, depth - 1);
        p->UndoMove(move, u);
    }
    return nodes;
}

U64 Perft(POS *p, int depth) {
    if (depth < 0) depth = 0;
    int64_t start = GetMS();
    U64 nodes = PerftRec(p, depth);
    int64_t elapsed = GetMS() - start;
    printf("perft %d nodes %" PRIu64 " time %" PRId64 " nps %" PRIu64 "\n",
           depth, nodes, elapsed, elapsed ? (U64)(nodes * 1000 / elapsed) : nodes);
    return nodes;
}
