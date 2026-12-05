#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nb {

// Retrograde analysis for KQK, KRK and KPK. The weaker side has a bare
// king. Pawn positions are normalized to a pawn moving towards rank 8.
// A nonzero entry is one plus the shortest forced number of plies to mate
// (queen or rook) or to mate or a winning conversion (pawn).
class ThreePieceTable {
public:
    enum class Man { Queen, Rook, Pawn };

private:
    struct Position { int king, bare, man; bool strongTurn; };
    static constexpr int states = 64 * 64 * 64 * 2;
    using Adjacent = std::array<std::vector<int>, 64>;
    Man kind;
    std::vector<uint8_t> wins;

    static const Adjacent& kingMoves() {
        static const Adjacent moves = [] {
            Adjacent result;
            for (int square = 0; square < 64; ++square)
                for (int dr = -1; dr <= 1; ++dr)
                    for (int df = -1; df <= 1; ++df) {
                        int r = square / 8 + dr, f = square % 8 + df;
                        if ((dr || df) && r >= 0 && r < 8 && f >= 0 && f < 8)
                            result[square].push_back(r * 8 + f);
                    }
            return result;
        }();
        return moves;
    }

    static bool adjacent(int a, int b) {
        int dr = a / 8 - b / 8, df = a % 8 - b % 8;
        return dr >= -1 && dr <= 1 && df >= -1 && df <= 1;
    }

    static int index(Position p) {
        return ((p.man * 64 + p.king) * 64 + p.bare) * 2 + p.strongTurn;
    }

    static Position position(int key) {
        return {(key >> 7) & 63, (key >> 1) & 63, key >> 13, bool(key & 1)};
    }

    template<typename Visit>
    void rays(int from, int king, int bare, Visit visit) const {
        static constexpr int directions[8][2] = {
            {0,1}, {0,-1}, {1,0}, {-1,0}, {1,1}, {1,-1}, {-1,1}, {-1,-1}
        };
        const int count = kind == Man::Queen ? 8 : 4;
        for (int i = 0; i < count; ++i) {
            int r = from / 8 + directions[i][0], f = from % 8 + directions[i][1];
            while (r >= 0 && r < 8 && f >= 0 && f < 8) {
                int to = r * 8 + f;
                if (to == king || to == bare) break;
                visit(to);
                r += directions[i][0];
                f += directions[i][1];
            }
        }
    }

    bool checked(Position p) const {
        int dr = p.bare / 8 - p.man / 8, df = p.bare % 8 - p.man % 8;
        if (kind == Man::Pawn) return dr == 1 && (df == 1 || df == -1);
        if (dr && df && (kind != Man::Queen || (dr != df && dr != -df))) return false;
        int step = ((dr > 0) - (dr < 0)) * 8 + ((df > 0) - (df < 0));
        if (!step) return false;
        for (int square = p.man + step; square != p.bare; square += step)
            if (square == p.king) return false;
        return true;
    }

    bool valid(Position p) const {
        return p.man != p.king && p.man != p.bare && !adjacent(p.king, p.bare)
            && (kind != Man::Pawn || (p.man >= 8 && p.man < 56))
            && (!p.strongTurn || !checked(p));
    }

    int defenses(Position p) const {
        int count = 0;
        for (int to : kingMoves()[p.bare]) {
            if (adjacent(p.king, to)) continue;
            // Capturing the unprotected piece leaves a dead position.
            if (to == p.man || !checked({p.king, to, p.man, true})) ++count;
        }
        return count;
    }

    template<typename Visit>
    void predecessors(Position p, Visit visit) const {
        if (p.strongTurn) {
            for (int from : kingMoves()[p.bare]) visit(Position{p.king, from, p.man, false});
            return;
        }
        for (int from : kingMoves()[p.king]) visit(Position{from, p.bare, p.man, true});
        if (kind == Man::Pawn) {
            int previous = p.man - 8;
            if (previous == p.king || previous == p.bare) return;
            if (previous >= 8) visit(Position{p.king, p.bare, previous, true});
            if (p.man / 8 == 3) visit(Position{p.king, p.bare, previous - 8, true});
        } else {
            rays(p.man, p.king, p.bare, [&](int from) {
                visit(Position{p.king, p.bare, from, true});
            });
        }
    }

public:
    explicit ThreePieceTable(Man kind, const ThreePieceTable* queen = nullptr,
                            const ThreePieceTable* rook = nullptr) : kind(kind), wins(states) {
        std::vector<uint8_t> replies(states);
        std::vector<int> work, promotions;
        work.reserve(states / 2);
        for (int key = 0; key < states; ++key) {
            Position p = position(key);
            if (!valid(p)) continue;
            if (!p.strongTurn) {
                replies[key] = uint8_t(defenses(p));
                if (!replies[key] && checked(p)) {
                    wins[key] = 1;
                    work.push_back(key);
                }
            } else if (kind == Man::Pawn && p.man >= 48 && p.man < 56
                       && p.man + 8 != p.king && p.man + 8 != p.bare
                       && (queen->distance(p.king, p.bare, p.man + 8, false)
                           || rook->distance(p.king, p.bare, p.man + 8, false))) {
                wins[key] = 2;
                promotions.push_back(key);
            }
        }
        work.insert(work.end(), promotions.begin(), promotions.end());

        for (std::size_t head = 0; head < work.size(); ++head) {
            const int key = work[head];
            predecessors(position(key), [&](Position prior) {
                if (!valid(prior)) return;
                int previous = index(prior);
                if (wins[previous] || (!prior.strongTurn && !replies[previous])) return;
                if (prior.strongTurn || --replies[previous] == 0) {
                    wins[previous] = uint8_t(wins[key] + 1);
                    work.push_back(previous);
                }
            });
        }
    }

    int distance(int king, int bare, int man, bool strongTurn) const {
        return wins[index({king, bare, man, strongTurn})];
    }
};

struct ThreePieceEndgames {
    ThreePieceTable queen{ThreePieceTable::Man::Queen};
    ThreePieceTable rook{ThreePieceTable::Man::Rook};
    ThreePieceTable pawn{ThreePieceTable::Man::Pawn, &queen, &rook};
};

inline const ThreePieceEndgames& threePieceTables() {
    static const ThreePieceEndgames tables;
    return tables;
}

} // namespace nb
