#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include "chess_position.h"

namespace nb::host {

constexpr int Quarter=4, Limit=2*Quarter, ChipDepth=4;
// Exact integer form of Figure 1. Equality with the threshold buys zero.
inline int cash(int& mine,int& theirs,int maximum) {
    const int plies=std::min(maximum,(std::max(0,theirs-Limit)+Quarter-1)/Quarter);
    theirs-=Quarter*plies;
    mine=std::max(0,mine-Quarter*plies);
    return plies;
}

struct Credit {
    int mine=0,theirs=0;
    Credit child(int awarded,bool absolute=false) const {
        // Reconstructed sole-reply floor, applied only to an earned award.
        // Buy two plies without counting prior fractional credit twice.
        const int balance=mine+awarded;
        return {theirs,absolute && awarded ? std::max(balance,Limit+2*Quarter) : balance};
    }
};

struct CreditSignals {
    int competitive=0, threat=0;
    bool absolute=false, influence=false, checkEvasion=false, passedPawn=false;
    int quarters(int remaining,int percent=100) const {
        if (absolute) return Limit;
        const int forced=competitive>=1 && competitive<=3 ? 5-competitive : 0;
        const int domain=int(checkEvasion)+int(passedPawn);
        const int base=forced+threat+int(influence)+domain;
        // Depth dependence is documented. This weighting curve is reconstructed.
        return (base*std::min(8,std::max(4,remaining))*percent+400)/800;
    }
};

inline bool creditEligible(int possible,int expectation,int currentBest) {
    return possible>expectation && possible>currentBest;
}

struct Envelope {
    std::unordered_map<uint64_t,int> minimums;
    uint64_t generation=0;
    int get(uint64_t key) const {
        auto match=minimums.find(key);
        return match==minimums.end()?0:match->second;
    }
    bool preserve(uint64_t key,int quarters) {
        if (quarters<=get(key)) return false;
        minimums[key]=quarters;
        ++generation;
        return true;
    }
};

inline uint64_t mix(uint64_t key) {
    key=(key^(key>>30))*0xbf58476d1ce4e5b9ULL;
    key=(key^(key>>27))*0x94d049bb133111ebULL;
    return key^(key>>31);
}

inline uint64_t context(const Board& board) {
    uint64_t key=mix(uint64_t(board.half)*256+int(board.castled[0])*4+int(board.castled[1])+1);
    // Include enough pre-reset history for the recent-forcing and influence
    // tests, even when a capture or pawn push reset the repetition clock.
    const size_t count=std::min(board.positionHistory.size(),size_t(std::max(4,std::clamp(board.half,0,100)+1)));
    for (size_t i=board.positionHistory.size()-count; i<board.positionHistory.size(); ++i)
        key=mix(key^board.positionHistory[i]);
    return key;
}

inline bool pawnPassed(const Board& board,Move move) {
    const int side=board.side, file=move.to&7;
    if (board.sq[move.from]!=side*PAWN || (side>0?move.to>>4:7-(move.to>>4))<4) return false;
    for (int rank=(move.to>>4)+side; rank>=0 && rank<8; rank+=side)
        for (int f=std::max(0,file-1); f<=std::min(7,file+1); ++f)
            if (board.sq[16*rank+f]==-side*PAWN) return false;
    return true;
}

inline std::optional<Move> reversibleShortcut(Board ancestor,const Board& now,
                                               const std::vector<Move>& earlier,Move followed) {
    const Move move=reversibleDisplacement(ancestor,now);
    if (!move) return std::nullopt;
    if (move==followed || std::find(earlier.begin(),earlier.end(),move)==earlier.end()) return std::nullopt;
    ancestor.make(move,false);
    return ancestor.castle==now.castle && ancestor.ep==now.ep && ancestor.castled==now.castled
        && ancestor.sq==now.sq ? std::optional<Move>(move) : std::nullopt;
}

template<size_t N>
struct Trace {
    // The counters are cumulative. Depth distributions describe one iteration.
    std::atomic<uint64_t> ttHits{0},ttCutoffs{0},ttStores{0},orderHits{0},envelopeHits{0};
    std::atomic<uint64_t> cashEvents{0},quartersSpent{0},quartersAwarded{0},creditRechecks{0};
    std::atomic<uint64_t> retained{0},absoluteTopups{0},topupQuarters{0};
    std::atomic<uint64_t> absSingular{0},singular{0},binary{0},trinary{0},offsetCommands{0};
    std::atomic<uint64_t> auxiliaryVisits{0}, inconclusiveOffsets{0}, threatTests{0},threatAwards{0},mateAwards{0},influence{0},domain{0};
    std::atomic<uint64_t> cutoffs{0},firstCutoffs{0},scouts{0},windowRechecks{0},noProgress{0};
    std::atomic<uint64_t> resplits{0},depthCaps{0},rootHigh{0},rootLow{0},rootNearLow{0};
    std::atomic<int> mainCombined{0};
    std::array<std::atomic<uint64_t>,N> software{}, boundary{};
    void newIteration() {
        mainCombined=0;
        for (auto& count : software) count=0;
        for (auto& count : boundary) count=0;
    }
};

} // namespace nb::host
