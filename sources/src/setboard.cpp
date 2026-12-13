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
#include <cstring>

void POS::ClearPosition() {

    *this = {0};

    mKingSq[WC] = NO_SQ;
    mKingSq[BC] = NO_SQ;

    for (int sq = 0; sq < 64; sq++)
        mPc[sq] = NO_PC;

    mSide = WC;
    mEpSq = NO_SQ;
}

bool POS::ValidateFen(const char *epd) {
    // Check basic structure: 8 ranks separated by '/'
    int rank_count = 0;
    const char *p = epd;
    while (*p && rank_count < 8) {
        if (*p == '/') rank_count++;
        else if (*p == ' ') break; // Stop at side-to-move field
        p++;
    }
    if (rank_count != 7) return false; // 7 separators = 8 ranks
    if (!*p || *p != ' ') return false; // Must have space before side to move
    p++; // skip space

    // Check side to move
    if (*p != 'w' && *p != 'b') return false;
    p++;
    if (!*p || *p != ' ') return false;
    p++; // skip space

    // Check castling (can be '-')
    if (*p != '-') {
        while (*p && *p != ' ') {
            if (*p != 'K' && *p != 'Q' && *p != 'k' && *p != 'q') return false;
            p++;
        }
    } else p++;
    if (!*p) return false;

    // Check if we have en passant field (EPD/FEN) - optional
    if (*p == ' ') {
        p++;
        // Check en passant (can be '-')
        if (*p != '-') {
            if (*p < 'a' || *p > 'h') return false;
            p++;
            if (*p != '3' && *p != '6') return false;
            p++;
        } else p++;

        // Optionally check halfmove/fullmove (FEN only)
        if (*p == ' ') {
            p++; // halfmove
            while (*p && *p != ' ') p++;
            if (*p == ' ') {
                p++; // fullmove
                while (*p && *p >= '0' && *p <= '9') p++;
            }
        }
    }

    return true;
}

void POS::SetPosition(const char *epd) {

    static const char pc_char[] = "PpNnBbRrQqKk";

    // Validate FEN structure before parsing
    if (!ValidateFen(epd)) {
        printf("info string FEN parsing error: invalid format\n");
        return; // Keep current position
    }

    // Parse into a scratch board. If anything fails we return WITHOUT touching
    // *this, so a bad FEN leaves the previous position intact. (Clearing this-> up
    // front and then returning on error would wipe the board and leave an empty,
    // kingless position behind.)
    POS scratch;
    scratch.ClearPosition();

    bool parse_error = false;

    for (int i = 56; i >= 0; i -= 8) {
        int j = 0, pc_loop;
        while (j < 8) {
            if (!*epd) { parse_error = true; break; }
            if (*epd >= '1' && *epd <= '8') {
                for (pc_loop = 0; pc_loop < *epd - '0'; pc_loop++) {
                    if (j >= 8) { parse_error = true; break; }
                    scratch.mPc[i + j] = NO_PC;
                    j++;
                }
            } else {
                for (pc_loop = 0; pc_char[pc_loop] && pc_char[pc_loop] != *epd; pc_loop++)
                    ;

                if (!pc_char[pc_loop]) { parse_error = true; break; }

                scratch.mPc[i + j] = pc_loop;
                scratch.mClBb[Cl(pc_loop)] ^= SqBb(i + j);
                scratch.mTpBb[Tp(pc_loop)] ^= SqBb(i + j);

                if (Tp(pc_loop) == K)
                    scratch.mKingSq[Cl(pc_loop)] = i + j;

                scratch.mMgSc[Cl(pc_loop)] += Par.mg_pst[Cl(pc_loop)][Tp(pc_loop)][i + j];
                scratch.mEgSc[Cl(pc_loop)] += Par.eg_pst[Cl(pc_loop)][Tp(pc_loop)][i + j];
                scratch.mPhase += ph_value[Tp(pc_loop)];
                scratch.mCnt[Cl(pc_loop)][Tp(pc_loop)]++;
                j++;
            }
            epd++;
        }
        if (j != 8) { parse_error = true; break; } // Rank must have exactly 8 squares
        if (!*epd) { parse_error = true; break; }
        if (i > 0) { // Only first 7 ranks have '/' separator
            if (*epd != '/') { parse_error = true; break; }
            epd++; // skip '/'
        } else {
            // After last rank, advance to the space before side-to-move
            while (*epd && *epd != ' ') epd++;
            if (*epd == ' ') epd++; // skip space
        }
    }

    if (parse_error) {
        printf("info string FEN parsing error: invalid piece placement\n");
        return; // Keep current position
    }

    // Side to move
    if (*epd == 'w') scratch.mSide = WC;
    else if (*epd == 'b') scratch.mSide = BC;
    else { printf("info string FEN parsing error: invalid side to move\n"); return; }
    epd++;
    if (!*epd || *epd != ' ') { printf("info string FEN parsing error\n"); return; }
    epd++;

    // Castling rights
    if (*epd == '-') {
        epd++;
    } else {
        while (*epd && *epd != ' ') {
            switch (*epd) {
                case 'K': scratch.mCFlags |= W_KS; break;
                case 'Q': scratch.mCFlags |= W_QS; break;
                case 'k': scratch.mCFlags |= B_KS; break;
                case 'q': scratch.mCFlags |= B_QS; break;
                default: printf("info string FEN parsing error: invalid castling\n"); return;
            }
            epd++;
        }
    }
    if (!*epd || *epd != ' ') { printf("info string FEN parsing error\n"); return; }
    epd++;

    // En passant
    if (*epd == '-') {
        scratch.mEpSq = NO_SQ;
        epd++;
    } else {
        int file = *epd - 'a';
        int rank = *(epd + 1) - '1';
        if (file < 0 || file > 7 || (rank != 2 && rank != 5)) {
            printf("info string FEN parsing error: invalid en passant\n");
            return;
        }
        scratch.mEpSq = Sq(file, rank);
        // Validate en passant is actually possible
        if (!(BB.PawnAttacks(~scratch.mSide, scratch.mEpSq) & scratch.Pawns(scratch.mSide))) {
            scratch.mEpSq = NO_SQ; // Silently ignore invalid ep (common in FENs)
        }
        epd += 2;
    }

    // Validate both kings exist
    if (scratch.mKingSq[WC] == NO_SQ || scratch.mKingSq[BC] == NO_SQ) {
        printf("info string FEN parsing error: missing king\n");
        return; // Keep current position
    }

    // Validate castling rights match actual positions
    if (scratch.mCFlags & W_KS) {
        if (scratch.mKingSq[WC] != E1 || !scratch.IsOnSq(WC, R, H1)) scratch.mCFlags &= ~W_KS;
    }
    if (scratch.mCFlags & W_QS) {
        if (scratch.mKingSq[WC] != E1 || !scratch.IsOnSq(WC, R, A1)) scratch.mCFlags &= ~W_QS;
    }
    if (scratch.mCFlags & B_KS) {
        if (scratch.mKingSq[BC] != E8 || !scratch.IsOnSq(BC, R, H8)) scratch.mCFlags &= ~B_KS;
    }
    if (scratch.mCFlags & B_QS) {
        if (scratch.mKingSq[BC] != E8 || !scratch.IsOnSq(BC, R, A8)) scratch.mCFlags &= ~B_QS;
    }

    // Everything validated - commit the new position
    *this = scratch;
    Glob.moves_from_start = 0;

    InitHashKey();
    InitPawnKey();
}
