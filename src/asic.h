#pragma once

#include <functional>
#include <optional>
#include "chess_position.h"

namespace nb {
class EndgameBook;
namespace chip_eval { class Image; }
namespace asic {

constexpr int DataBits=16, BusAddressBits=17, MoveBusBits=19;
constexpr int ScoreMin=-32768, ScoreMax=32767, Mate=30000, StaticMax=28000;
constexpr int RepetitionPlies=32, StackSlots=64;

enum class MoveMode { All, Captures, Checks, Evasions, Attacks };
enum class State { AtLeast, Below, NodeLimit, StackLimit, Cancelled, Invalid };
enum Extension { PawnSeventh=1, PawnSixth=2, MultipleOrPinnedHung=4, ConsecutiveHung=8, OpponentHung=16 };

struct Controls {
    std::array<int,2> matingChecks{1,1}, singularChecks{1,1};
    int fastWindow=0;
    int stackLimit=StackSlots;
    int attackPlies=0;
    int rootExtensions=7;
    int offsetDepth=1;
    int extensionMask=PawnSeventh;
    int repeatMatches=1;
    bool nearRepetition=true, rules=true, rom=true, ignoreStalemate=false;
    bool noProgress=false, drawTies=true, kpkRom=true;
    bool filterQuiet=true;
};

struct Command {
    int depth=4;
    int threshold=0;
    int plyBase=0;
    uint64_t nodeLimit=0;
    std::optional<int> offsetThreshold;
    std::optional<int> orderedThreshold;
    const EndgameBook* endgames=nullptr;
    Move previous;
    Controls controls;
};

struct Counts {
    uint64_t full=0, quiescence=0, fast=0, slow=0, fastDecisions=0, cutoffs=0;
    uint64_t mating=0, singular=0, exactRepeats=0, nearRepeats=0, captureMode=0, attackMode=0;
    uint64_t pawnExtensions=0, hungExtensions=0, offsetTests=0, rootExtensions=0, romHits=0, romWins=0;
    uint64_t noProgress=0, fortressDraws=0;
    int maximumPly=0;
    uint64_t nodes() const { return full+quiescence; }
};

struct Result {
    State state=State::Invalid;
    int threshold=0;
    Counts counts;
    std::vector<Move> witness;
    bool ordered=false;
    bool complete() const { return state==State::AtLeast || state==State::Below; }
};

// The callback can stop a command before the next visit. The chip itself has
// no dependency on a host clock, node counters, or search tables.
using PermitVisit=std::function<bool(bool quiescence, int absolutePly)>;
Result execute(Board position, const chip_eval::Image& image, const Command& command,
               const PermitVisit& permit={});
std::vector<Move> generate(Board position, MoveMode mode);
const char* name(State state);

} // namespace asic
} // namespace nb
