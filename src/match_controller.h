#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace nb::match {

constexpr int InitialMs=7200000;

inline int movesRemaining(int move) {
    return move<=40 ? 41-move : move<=60 ? 61-move : 0;
}

inline int periodAward(int move) {
    return move==40 ? 3600000 : move==60 ? 1800000 : 0;
}

struct Targets { int normal=-1, hard=-1, moves=0, reserve=0; };

inline Targets allocate(int balance,int move,int moves,int overhead,bool fitted,int reservePercent=100) {
    if (balance<0) return {};
    if (moves<=0) moves=movesRemaining(move);
    const int reserveSeconds=move<=13?900:move<=20?1050:move<=40?1500:move<=60?1650:0;
    const int reserve=fitted && movesRemaining(move)
        ? std::min(balance/2,reserveSeconds*10*reservePercent) : balance/10;
    const int available=std::max(1,balance-overhead);
    const int plan=moves?moves:30;
    const int normal=std::clamp((balance-reserve)/plan-overhead,1,available);
    return {normal,std::clamp(balance/3-overhead,normal,available),moves,reserve};
}

using Moves=std::vector<std::string>;
struct Position {
    std::string initial;
    Moves moves;
    int firstMove=1, firstSide=1;
};

struct Decision {
    std::string played, guess;
    int charged=0;
    bool book=false;
};

class Controller {
    Position position;
    bool bound=false;
    std::optional<Decision> pending;
    std::array<int,2> balances{{-1,-1}};
    int games=0, branch=0, commits=0, bookCommits=0, hits=0, misses=0;

public:
    static size_t color(int side) { return side>0?0:1; }
    void newGame() {
        ++games;
        branch=commits=bookCommits=hits=misses=0;
        pending.reset();
        balances={{-1,-1}};
        bound=false;
        position={};
    }

    void acceptRoot(const Position& root,bool fromOpening) {
        if (!continues(root)) {
            ++branch;
            commits=bookCommits=hits=misses=0;
            pending.reset();
            balances={{-1,-1}};
            if (fromOpening && root.moves.size()<=1) {
                balances[1]=InitialMs;
                if (root.moves.empty()) balances[0]=InitialMs;
            }
        } else if (root.moves.size()>position.moves.size()) {
            if (pending && root.moves[position.moves.size()]==pending->played) {
                ++commits;
                if (pending->book) ++bookCommits;
            }
            balances=project(root);
            pending.reset();
        }
        position=root;
        bound=true;
    }

    void prediction(bool hit) { if (hit) ++hits; else ++misses; }
    void save(Decision choice) { pending=std::move(choice); }
    void observe(int white,int black) {
        if (white>=0) balances[0]=white;
        if (black>=0) balances[1]=black;
    }
    int observeContinuation(const Position& root,int side) const {
        return continues(root)?project(root)[color(side)]:-1;
    }
    int balance(int side) const { return balances[color(side)]; }
    int game() const { return games; }
    int epoch() const { return branch; }
    int confirmed() const { return commits; }
    int books() const { return bookCommits; }
    int ponderHits() const { return hits; }
    int ponderMisses() const { return misses; }
    size_t ply() const { return position.moves.size(); }
    std::string guess() const { return pending && !pending->guess.empty()?pending->guess:"-"; }

private:
    bool continues(const Position& root) const {
        return bound && root.initial==position.initial && root.moves.size()>=position.moves.size() &&
            std::equal(position.moves.begin(),position.moves.end(),root.moves.begin());
    }

    std::array<int,2> project(const Position& root) const {
        auto next=balances;
        for (size_t i=position.moves.size();i<root.moves.size();++i) {
            const size_t turn=i+(root.firstSide<0?1:0);
            auto& time=next[turn%2];
            if (time<0) continue;
            int charged=0;
            if (i==position.moves.size() && pending && root.moves[i]==pending->played)
                charged=pending->charged;
            const int move=root.firstMove+int(turn/2);
            const auto total=int64_t(time)-charged+periodAward(move);
            time=time<=charged?0:int(std::min<int64_t>(2147483647,total));
        }
        return next;
    }
};

} // namespace nb::match
