#pragma once

#include <algorithm>
#include <cstdint>

namespace nb::score_words {

// The words describe chess scores. The rank is a local, symmetric ordering
// used for arithmetic on search windows, including the gap around a draw.
struct Score {
    int16_t primary=0;
    int16_t secondary=0;
    constexpr bool operator<(Score other) const {
        return primary<other.primary || (primary==other.primary && secondary<other.secondary);
    }
};

constexpr int TieLimit=32767, OrdinaryBase=32768, StaticMax=28000;
constexpr int Mate=240000, MateBand=232000, Win=160000, Limit=256000;
constexpr int TheoreticalWord=28500;
constexpr int UciTheoreticalCp=20000;
constexpr int secondary(int value) { return std::clamp(value,-TieLimit,TieLimit); }
constexpr int draw(int value=0) { return secondary(value); }
constexpr int ordinary(int cp) {
    const int value=std::clamp(cp,-StaticMax,StaticMax);
    return value<0?value-OrdinaryBase:value>0?value+OrdinaryBase:0;
}
constexpr int theoretical(int side,int tie) { return side*Win+secondary(tie); }
constexpr int magnitude(int rank) { return rank<0?-rank:rank; }

constexpr Score words(int rank) {
    const int sign=rank<0?-1:1, absolute=magnitude(rank);
    if (absolute<=TieLimit) return {0,int16_t(rank)};
    if (absolute>MateBand) return {int16_t(rank/8),0};
    if (absolute>=Win-TieLimit)
        return {int16_t(sign*TheoreticalWord),int16_t(secondary(rank-sign*Win))};
    return {int16_t(sign*std::clamp(absolute-OrdinaryBase,1,StaticMax)),0};
}

constexpr int shift(int rank,int cp) {
    if (!cp || magnitude(rank)>=Win-TieLimit) return rank;
    return ordinary(words(rank).primary+cp);
}

// One integer rank step above the negated threshold complements a scout.
constexpr int childThreshold(int rank) { return 1-rank; }

constexpr bool supported(Score score) {
    if (score.secondary<-TieLimit) return false;
    const int absolute=magnitude(score.primary);
    if (!absolute || absolute==TheoreticalWord) return true;
    return !score.secondary && (absolute<=StaticMax || (absolute>29000 && absolute<=32000));
}

constexpr int rank(Score score) {
    const int absolute=magnitude(score.primary);
    if (!absolute) return draw(score.secondary);
    if (absolute==TheoreticalWord) return theoretical(score.primary<0?-1:1,score.secondary);
    if (absolute>29000) return score.primary*8;
    return ordinary(score.primary);
}

} // namespace nb::score_words
