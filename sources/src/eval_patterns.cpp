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

// Perf: piece bitboards are hoisted into locals once per function instead of
// recomputing PcBb() (mClBb[sd] & mTpBb[tp]) on every IsOnSq() check.
// IsOnSq(sd, tp, sq) == PcBb(sd, tp) & SqBb(sq), so these are exact rewrites.

void cEngine::EvaluateBishopPatterns(POS *p, eData *e) {

    const U64 w_bish = p->Bishops(WC);
    const U64 b_bish = p->Bishops(BC);
    const U64 w_pawns = p->Pawns(WC);
    const U64 b_pawns = p->Pawns(BC);
    const U64 w_kings = p->Kings(WC);
    const U64 b_kings = p->Kings(BC);
    const U64 occ = p->OccBb();

    if (w_bish & Mask.wb_special) {

        // white bishop trapped

        if ((w_bish & SqBb(A6)) && (b_pawns & SqBb(B5))) Add(e, WC, Par.values[B_TRAP_A3]);
        if ((w_bish & SqBb(A7)) && (b_pawns & SqBb(B6))) Add(e, WC, Par.values[B_TRAP_A2]);
        if ((w_bish & SqBb(B8)) && (b_pawns & SqBb(C7))) Add(e, WC, Par.values[B_TRAP_A2]);
        if ((w_bish & SqBb(H6)) && (b_pawns & SqBb(G5))) Add(e, WC, Par.values[B_TRAP_A3]);
        if ((w_bish & SqBb(H7)) && (b_pawns & SqBb(G6))) Add(e, WC, Par.values[B_TRAP_A2]);
        if ((w_bish & SqBb(G8)) && (b_pawns & SqBb(F7))) Add(e, WC, Par.values[B_TRAP_A2]);

        // white bishop blocked on its initial square by own pawn
        // or returning to protect castled king

        if (w_bish & SqBb(C1)) {
            if ((w_pawns & SqBb(D2)) && (SqBb(D3) & occ))
                Add(e, WC, Par.values[B_BLOCK], 0);
            if (w_kings & (SqBb(B1) | SqBb(A1) | SqBb(A2)))
                Add(e, WC, Par.values[B_RETURN], 0);
        }

        if (w_bish & SqBb(F1)) {
            if ((w_pawns & SqBb(E2)) && (SqBb(E3) & occ))
            Add(e, WC, Par.values[B_BLOCK], 0);
            if (w_kings & (SqBb(G1) | SqBb(H1) | SqBb(H2)))
                Add(e, WC, Par.values[B_RETURN], 0);
        }

        // white bishop fianchettoed

        if (w_bish & SqBb(B2)) {
            if (w_pawns & SqBb(C3)) Add(e, WC, Par.values[B_BF_MG], Par.values[B_BF_EG]);
            if ((w_pawns & SqBb(B3)) && ((w_pawns & SqBb(A2)) || (w_pawns & SqBb(C2)))) Add(e, WC, Par.values[B_FIANCH]);
            if ((b_pawns & SqBb(D4)) && ((b_pawns & SqBb(E5)) || (b_pawns & SqBb(C5)))) Add(e, WC, Par.values[B_BADF]);
            if (w_kings & Mask.qs_castle[WC]) Add(e, WC, Par.values[B_KING], 0);
        }

        if (w_bish & SqBb(G2)) {
            if (w_pawns & SqBb(F3)) Add(e, WC, Par.values[B_BF_MG], Par.values[B_BF_EG]);
            if ((w_pawns & SqBb(G3)) && ((w_pawns & SqBb(H2)) || (w_pawns & SqBb(F2)))) Add(e, WC, Par.values[B_FIANCH]);
            if ((b_pawns & SqBb(E4)) && ((b_pawns & SqBb(D5)) || (b_pawns & SqBb(F5)))) Add(e, WC, Par.values[B_BADF]);
            if (w_kings & Mask.ks_castle[WC]) Add(e, WC, Par.values[B_KING], 0);
        }
    }

    if (b_bish & Mask.bb_special) {

        // black bishop trapped

        if ((b_bish & SqBb(A3)) && (w_pawns & SqBb(B4))) Add(e, BC, Par.values[B_TRAP_A3]);
        if ((b_bish & SqBb(A2)) && (w_pawns & SqBb(B3))) Add(e, BC, Par.values[B_TRAP_A2]);
        if ((b_bish & SqBb(B1)) && (w_pawns & SqBb(C2))) Add(e, BC, Par.values[B_TRAP_A2]);
        if ((b_bish & SqBb(H3)) && (w_pawns & SqBb(G4))) Add(e, BC, Par.values[B_TRAP_A3]);
        if ((b_bish & SqBb(H2)) && (w_pawns & SqBb(G3))) Add(e, BC, Par.values[B_TRAP_A2]);
        if ((b_bish & SqBb(G1)) && (w_pawns & SqBb(F2))) Add(e, BC, Par.values[B_TRAP_A2]);

        // black bishop blocked on its initial square by own pawn
        // or returning to protect castled king

        if (b_bish & SqBb(C8)) {
            if ((b_pawns & SqBb(D7)) && (SqBb(D6) & occ))
                Add(e, BC, Par.values[B_BLOCK], 0);
            if (b_kings & (SqBb(B8) | SqBb(A8) | SqBb(A7)))
                Add(e, BC, Par.values[B_RETURN], 0);
        }

        if (b_bish & SqBb(F8)) {
            if ((b_pawns & SqBb(E7)) && (SqBb(E6) & occ))
            Add(e, BC, Par.values[B_BLOCK], 0);
            if (b_kings & (SqBb(G8) | SqBb(H8) | SqBb(H7)))
                Add(e, BC, Par.values[B_RETURN], 0);
        }

        // black bishop fianchettoed

        if (b_bish & SqBb(B7)) {
            if (b_pawns & SqBb(C6)) Add(e, BC, Par.values[B_BF_MG], Par.values[B_BF_EG]);
            if ((b_pawns & SqBb(B6)) && ((b_pawns & SqBb(A7)) || (b_pawns & SqBb(C7)))) Add(e, BC, Par.values[B_FIANCH]);
            if ((w_pawns & SqBb(D5)) && ((w_pawns & SqBb(E4)) || (w_pawns & SqBb(C4)))) Add(e, BC, Par.values[B_BADF]);
            if (b_kings & Mask.qs_castle[BC]) Add(e, BC, Par.values[B_KING], 0);
        }

        if (b_bish & SqBb(G7)) {
            if (b_pawns & SqBb(F6)) Add(e, BC, Par.values[B_BF_MG], Par.values[B_BF_EG]);
            if ((b_pawns & SqBb(G6)) && ((b_pawns & SqBb(H7)) || (b_pawns & SqBb(F7)))) Add(e, BC, Par.values[B_FIANCH]);
            if ((w_pawns & SqBb(E5)) && ((w_pawns & SqBb(D4)) || (w_pawns & SqBb(F4)))) Add(e, BC, Par.values[B_BADF]);
            if (b_kings & Mask.ks_castle[BC]) Add(e, BC, Par.values[B_KING], 0);
        }
    }

}

void cEngine::EvaluateKnightPatterns(POS *p, eData *e) {

    const U64 w_kn = p->Knights(WC);
    const U64 b_kn = p->Knights(BC);
    const U64 w_pawns = p->Pawns(WC);
    const U64 b_pawns = p->Pawns(BC);

    // trapped knight

    if ((w_kn & SqBb(A7)) && (b_pawns & SqBb(A6)) && (b_pawns & SqBb(B7))) Add(e, WC, Par.values[N_TRAP]);
    if ((w_kn & SqBb(H7)) && (b_pawns & SqBb(H6)) && (b_pawns & SqBb(G7))) Add(e, WC, Par.values[N_TRAP]);
    if ((b_kn & SqBb(A2)) && (w_pawns & SqBb(A3)) && (w_pawns & SqBb(B2))) Add(e, BC, Par.values[N_TRAP]);
    if ((b_kn & SqBb(H2)) && (w_pawns & SqBb(H3)) && (w_pawns & SqBb(G2))) Add(e, BC, Par.values[N_TRAP]);
}

void cEngine::EvaluateKingPatterns(POS *p, eData *e) {

    U64 king_mask, rook_mask;

    const U64 w_kings = p->Kings(WC);
    const U64 b_kings = p->Kings(BC);
    const U64 w_rooks = p->Rooks(WC);
    const U64 b_rooks = p->Rooks(BC);
    const U64 w_pawns = p->Pawns(WC);
    const U64 b_pawns = p->Pawns(BC);

    if (w_kings & RANK_1_BB) {

        // White castled king that cannot escape upwards

        if ((w_kings & SqBb(H1)) && (w_pawns & SqBb(H2)) && (w_pawns & SqBb(G2)))
            Add(e, WC, Par.values[K_NO_LUFT]);

        if ((w_kings & SqBb(G1)) && (w_pawns & SqBb(H2)) && (w_pawns & SqBb(G2)) && (w_pawns & SqBb(F2)))
            Add(e, WC, Par.values[K_NO_LUFT]);

        if ((w_kings & SqBb(A1)) && (w_pawns & SqBb(A2)) && (w_pawns & SqBb(B2)))
            Add(e, WC, Par.values[K_NO_LUFT]);

        if ((w_kings & SqBb(B1)) && (w_pawns & SqBb(A2)) && (w_pawns & SqBb(B2)) && (w_pawns & SqBb(C2)))
            Add(e, WC, Par.values[K_NO_LUFT]);

        // White rook blocked by uncastled king

        king_mask = SqBb(F1) | SqBb(G1);
        rook_mask = SqBb(G1) | SqBb(H1) | SqBb(H2);

        if ((w_kings & king_mask)
        && (w_rooks & rook_mask)) Add(e, WC, Par.values[R_BLOCK_MG], Par.values[R_BLOCK_EG]);

        king_mask = SqBb(B1) | SqBb(C1);
        rook_mask = SqBb(A1) | SqBb(B1) | SqBb(A2);

        if ((w_kings & king_mask)
        && (w_rooks & rook_mask)) Add(e, WC, Par.values[R_BLOCK_MG], Par.values[R_BLOCK_EG]);

        // White castling rights

        if (w_kings & SqBb(E1)) {
            if ((p->mCFlags & W_KS)) Add(e, WC, Par.values[K_CASTLE], 0);
			else if ((p->mCFlags & W_QS)) Add(e, WC, (Par.values[K_CASTLE]*2)/3, 0);
        }
    }

    if (b_kings & RANK_8_BB) {

        // Black castled king that cannot escape upwards

        if ((b_kings & SqBb(H8)) && (b_pawns & SqBb(H7)) && (b_pawns & SqBb(G7)))
            Add(e, BC, Par.values[K_NO_LUFT]);

        if ((b_kings & SqBb(G8)) && (b_pawns & SqBb(H7)) && (b_pawns & SqBb(G7)) && (b_pawns & SqBb(F7)))
            Add(e, BC, Par.values[K_NO_LUFT]);

        if ((b_kings & SqBb(A8)) && (b_pawns & SqBb(A7)) && (b_pawns & SqBb(B7)))
            Add(e, BC, Par.values[K_NO_LUFT]);

        if ((b_kings & SqBb(B8)) && (b_pawns & SqBb(A7)) && (b_pawns & SqBb(B7)) && (b_pawns & SqBb(C7)))
            Add(e, BC, Par.values[K_NO_LUFT]);

        // Black rook blocked by uncastled king

        king_mask = SqBb(F8) | SqBb(G8);
        rook_mask = SqBb(G8) | SqBb(H8) | SqBb(H7);

        if ((b_kings & king_mask)
        && (b_rooks & rook_mask)) Add(e, BC, Par.values[R_BLOCK_MG], Par.values[R_BLOCK_EG]);

        king_mask = SqBb(B8) | SqBb(C8);
        rook_mask = SqBb(B8) | SqBb(A8) | SqBb(A7);

        if ((b_kings & king_mask)
        && (b_rooks & rook_mask)) Add(e, BC, Par.values[R_BLOCK_MG], Par.values[R_BLOCK_EG]);

        // Black castling rights

        if (b_kings & SqBb(E8)) {
            if ((p->mCFlags & B_KS)) Add(e, BC, Par.values[K_CASTLE], 0);
			else if ((p->mCFlags & B_QS)) Add(e, BC, (Par.values[K_CASTLE]*2)/3, 0);
        }
    }
}

void cEngine::EvaluateCentralPatterns(POS *p, eData *e) {

    const U64 w_bish = p->Bishops(WC);
    const U64 b_bish = p->Bishops(BC);
    const U64 w_pawns = p->Pawns(WC);
    const U64 b_pawns = p->Pawns(BC);
    const U64 w_kn = p->Knights(WC);
    const U64 b_kn = p->Knights(BC);

    // Bishop and central pawn

    if (w_pawns & SqBb(D4)) {
        if (w_bish & (SqBb(H2) | SqBb(G3) | SqBb(F4) | SqBb(G5) | SqBb(H4))) Add(e, WC, Par.values[B_WING], 0);
    }

    if (w_pawns & SqBb(E4)) {
        if (w_bish & (SqBb(A2) | SqBb(B3) | SqBb(C4) | SqBb(B5) | SqBb(A4))) Add(e, WC, Par.values[B_WING], 0);
    }

    if (b_pawns & SqBb(D5)) {
        if (b_bish & (SqBb(H7) | SqBb(G6) | SqBb(F5) | SqBb(G4) | SqBb(H5))) Add(e, BC, Par.values[B_WING], 0);
    }

    if (b_pawns & SqBb(E5)) {
        if (b_bish & (SqBb(A7) | SqBb(B6) | SqBb(C5) | SqBb(B4) | SqBb(A5))) Add(e, BC, Par.values[B_WING], 0);
    }

    // Knight blocking c pawn

    if ((w_pawns & SqBb(C2)) && (w_pawns & SqBb(D4)) && (w_kn & SqBb(C3))) {
        if ((w_pawns & SqBb(E4)) == 0) Add(e, WC, Par.values[N_BLOCK], 0);
    }

    if ((b_pawns & SqBb(C7)) && (b_pawns & SqBb(D5)) && (b_kn & SqBb(C6))) {
        if ((b_pawns & SqBb(E5)) == 0) Add(e, BC, Par.values[N_BLOCK], 0);
    }
}
