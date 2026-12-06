#pragma once

#include <algorithm>
#include <iostream>
#include <utility>
#include "chess_position.h"
#include "score_words.h"

namespace nb {

struct EvalParams {
    int pawn=100, knight=320, bishop=335, rook=500, queen=975;
    int bishopPair=28, doubledPawn=14, isolatedPawn=12, passedPawn=18, rookOpen=16, rookSeventh=18;
    int kingShelter=9, kingAttack=5, centralControl=3, tempo=8, outpost=10, mobility=2;
    int pawnAdvance=3, passedAdvance=3, backwardPawn=8, pawnMajority=4, pinnedPiece=10, semiOpenRook=8;
    bool deepBlueRookFiles=true, historicalInteractions=false;
    int drawPreference=0;
};

inline int pieceValue(int t,const EvalParams& p){switch(t){case PAWN:return p.pawn;case KNIGHT:return p.knight;case BISHOP:return p.bishop;case ROOK:return p.rook;case QUEEN:return p.queen;default:return 0;}}

class RookFileTable {
    struct Entry {
        int base = 0;
        int sameWing = 0;     // King-safety multipliers in half units.
        int oppositeWing = 0;
    };
    bool enabled;
    std::array<Entry, 192> table{};

    static int index(bool unopposed, int blockage, bool semiOpen, int rooks, int centrality) {
        return ((((int(unopposed) * 4 + blockage) * 2 + int(semiOpen)) * 3 + rooks) * 4) + centrality;
    }

    static bool minorAttacks(const Board& b, int square, int side) {
        for (int step : {33, 31, 18, 14, -14, -18, -31, -33}) {
            int from = square + step;
            if (!(from & 0x88) && b.sq[from] == side * KNIGHT) return true;
        }
        for (int step : {15, 17, -15, -17}) {
            int from = square + step;
            while (!(from & 0x88) && !b.sq[from]) from += step;
            if (!(from & 0x88) && b.sq[from] == side * BISHOP) return true;
        }
        return false;
    }

    static bool levering(const Board& b, int square, int side) {
        for (int offset : {-1, 1}) {
            int target = square + side * 16 + offset;
            if (!(target & 0x88) && b.sq[target] == -side * PAWN) return true;
        }
        return false;
    }

    static bool shieldedMinor(const Board& b, int square, int side) {
        int piece = b.sq[square];
        return (piece == side * KNIGHT || piece == side * BISHOP) && b.pawnAttacks(square, side);
    }

    static int blockage(const Board& b, int rook, int enemyPawn, int side,
                        bool clearFriendlyLevers, bool clearEnemyLevers) {
        const int step = side * 16;
        if (enemyPawn >= 0) {
            if (b.pawnAttacks(enemyPawn, -side)) return 3;
            if (minorAttacks(b, enemyPawn, -side)) return 2;
            for (int square = rook + step; (enemyPawn - square) * side > 0; square += step) {
                if (shieldedMinor(b, square, -side)) return 1;
            }
            return 0;
        }

        const int seventh = (side > 0 ? 96 : 16) + (rook & 7);
        const int eighth = seventh + step;
        if ((rook - seventh) * side >= 0) return 0;
        bool minorGuard = false;
        for (int square = rook + step; !(square & 0x88); square += step) {
            int piece = b.sq[square];
            if ((clearFriendlyLevers && piece == side * PAWN && levering(b, square, side))
                || (clearEnemyLevers && piece == -side * PAWN && levering(b, square, -side)))
                piece = EMPTY;
            if (shieldedMinor(b, square, -side)) return 1;
            if ((square == seventh || square == eighth) && sideOf(piece) != side) {
                if (!b.attacked(square, -side)) return 0;
                minorGuard |= minorAttacks(b, square, -side);
            }
            if (piece) break;
        }
        return minorGuard ? 2 : 3;
    }

public:
    explicit RookFileTable(const EvalParams& p) : enabled(p.deepBlueRookFiles) {
        // IBM publishes the table indices and output fields. Generate the
        // unpublished entries from NeoBlue's existing UCI weights.
        static constexpr int blockageScale[2][4] = {{8, 5, 4, 2}, {8, 3, 5, 6}};
        for (int unopposed = 0; unopposed <= 1; ++unopposed)
            for (int block = 0; block < 4; ++block)
                for (int semiOpen = 0; semiOpen <= 1; ++semiOpen)
                    for (int rooks = 1; rooks <= 2; ++rooks)
                        for (int centrality = 0; centrality < 4; ++centrality) {
                            int weight = unopposed ? p.rookOpen : p.semiOpenRook;
                            int points = weight * blockageScale[unopposed][block]
                                * (8 + centrality) * (semiOpen ? 4 : 3) * (rooks == 2 ? 3 : 2);
                            table[index(unopposed, block, semiOpen, rooks, centrality)] = {
                                (points + 320) / 640, block == 0 ? 2 : 1, block == 0 ? 3 : 2
                            };
                        }
    }

    uint32_t packed(int address) const {
        const Entry& entry=table[address];
        return uint32_t(std::clamp(entry.base,0,63)) | (uint32_t(4-entry.sameWing)<<6 & 0xc0u)
            | (uint32_t(4-entry.oppositeWing)<<8 & 0x300u);
    }

    int score(const Board& b, const EvalParams& p, int phase, int sideIndex, int file,
              bool semiOpen, bool unopposed, const uint32_t* words = nullptr,
              int prospectiveKing=-1, CastledWing prospectiveWing=NeitherWing) const {
        if (!enabled) return semiOpen && prospectiveKing<0 ? (unopposed ? p.rookOpen : p.semiOpenRook) : 0;

        const int side = sideIndex == 0 ? 1 : -1;
        int exposed = 0;
        int latent = 0;
        int frontRook = -1;
        int enemyPawn = -1;
        bool allEnemyPawnsLever = !unopposed;
        bool friendlyPawnAhead = false;
        bool fixedPawnAhead = false;
        for (int rank = side > 0 ? 7 : 0; rank >= 0 && rank < 8; rank -= side) {
            int square = rank * 16 + file;
            int piece = b.sq[square];
            if (piece == side * ROOK && !fixedPawnAhead) {
                if (frontRook < 0) frontRook = square;
                if (friendlyPawnAhead) ++latent;
                else ++exposed;
            } else if (piece == side * PAWN) {
                friendlyPawnAhead = true;
                fixedPawnAhead |= !levering(b, square, side);
            } else if (piece == -side * PAWN) {
                // The last pawn seen before the front rook is closest to it.
                if (frontRook < 0 || enemyPawn < 0) enemyPawn = square;
                allEnemyPawnsLever &= levering(b, square, -side);
            }
        }
        if (frontRook < 0) return 0;

        const int centrality = std::min(file, 7 - file);
        const int enemyKingFile = (prospectiveKing<0?b.king[1-sideIndex]:prospectiveKing)&7;
        const bool nearKing = std::abs(file - enemyKingFile) <= 1
            || (file == 0 && enemyKingFile == 2) || (file == 7 && enemyKingFile == 5);
        const auto enemyWing=prospectiveKing<0?b.castled[1-sideIndex]:prospectiveWing;
        const bool bothCastled=b.castled[sideIndex]!=NeitherWing && enemyWing!=NeitherWing;
        auto read = [&](bool open, int block, bool semi, int rooks) {
            // A promoted third rook shares the two-rook hardware bucket.
            const int address=index(open, block, semi, std::min(2, rooks), centrality);
            const uint32_t raw=words?words[address]:0;
            const Entry entry=words?Entry{int(raw&63),4-int((raw>>6)&3),4-int(raw>>8)}:table[address];
            if (!bothCastled || !nearKing) return prospectiveKing<0?entry.base:0;
            const int multiplier=b.castled[sideIndex]==enemyWing?entry.sameWing:entry.oppositeWing;
            if (prospectiveKing>=0) return entry.base*multiplier; // Unscaled half-centipawns.
            return entry.base+entry.base*multiplier*phase/48;
        };

        auto value = [&](bool open, bool clearEnemyLevers) {
            const int pawn = open ? -1 : enemyPawn;
            int obstruction = blockage(b, frontRook, pawn, side, false, clearEnemyLevers);
            int current = read(open, obstruction, semiOpen, exposed);
            // Apply the half-value rule only to rooks behind a lever.
            if (latent) {
                int cleared = blockage(b, frontRook, pawn, side, true, clearEnemyLevers);
                current += (read(open, cleared, true, exposed + latent)
                            - read(open, cleared, true, exposed)) / 2;
            }
            return current;
        };
        const int current = value(unopposed, false);
        if (!allEnemyPawnsLever) return current;
        return (current + value(true, true)) / 2;
    }
};

inline int materialPhase(const Board& b) {
    int phase = 0;
    for (int square = 0; square < 128; ++square) {
        if (square & 0x88) { square += 7; continue; }
        switch (typeOf(b.sq[square])) {
        case KNIGHT: case BISHOP: ++phase; break;
        case ROOK: phase += 2; break;
        case QUEEN: phase += 4; break;
        }
    }
    return std::min(phase, 24);
}

#include "chip_evaluation.h"

} // namespace nb
