#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <optional>
#include <vector>

namespace nb::sp {

using Tick=uint64_t; // Virtual nanoseconds.
constexpr int MatchNodes=30, MatchChips=16, ChipsPerCard=8;
enum class Policy { Off, Deterministic, Async };
enum class Split { Root, Principal, Cut, All, PrincipalEvidence, FirstCut, LateCut };
enum class Job { Search, FullOffset, ReducedOffset, MaterialThreat, MateThreat, Count };
constexpr size_t JobCount=size_t(Job::Count);
enum class Status { Done, Redistribute, Interrupted, Inconclusive };

struct Config {
    Policy policy=Policy::Off;
    uint64_t seed=1997;
    int nodes=MatchNodes, chips=MatchChips;
    int warmup=5, splitPly=4, probeWidth=2;
    uint64_t workerVisits=60000;
    uint64_t quietRate=2500000, forcingRate=2000000;
    Tick network=35000, poll=4000, bus=2000, hostVisit=8000;
    Tick control=2500, upload=500000, budget=0;
    int jitter=20;
    bool historicalSearch=true;
};

struct ChipWork {
    uint64_t positions=0, slow=0, forcing=0;
    bool tactical=false;
    Status status=Status::Done;
};

struct ChipStats {
    Tick available=0, busy=0, queue=0;
    uint64_t issued=0, completed=0, cancelled=0, aborted=0, positions=0;
};

struct NodeStats {
    Tick clock=0, host=0, wait=0, busTime=0;
    uint64_t jobs=0, returned=0, uploaded=0, onDeck=0, polls=0, aborted=0, ttEntries=0;
    uint64_t cancelled=0, discarded=0;
    int bound=0;
    std::array<Tick,4> cards{};
    std::array<ChipStats,32> chips{};
};

struct Stats {
    uint64_t events=0, digest=14695981039346656037ULL;
    uint64_t root=0, principal=0, cut=0, all=0, packets=0, boundUpdates=0;
    uint64_t taskCancelled=0, busyDiscarded=0, redistributions=0, ttEntries=0;
    uint64_t chipJobs=0, chipCompleted=0, chipCancelled=0, chipAborted=0, chipReturns=0, chipPositions=0;
    int peakChipBatch=0;
    uint64_t principalEvidence=0, firstCut=0, lateCut=0, mixedEvidence=0, boundaryWindows=0;
    std::array<uint64_t,JobCount> started{}, completed{};
};

struct TaskResult { Status status=Status::Done; size_t ttEntries=0; };
struct Decision { bool proceed=true; std::optional<int> bound; };
using Run=std::function<TaskResult(size_t task,int node,int knownBound)>;
using Deliver=std::function<Decision(size_t task,int node,TaskResult result)>;
using Poll=std::function<bool(size_t index)>;

struct ChipSlot {
    int lane=0;
    Tick begin=0, finish=0, ready=0;
};

class Machine {
    Config config;
    std::vector<NodeStats> nodes;
    Stats telemetry;
    uint64_t state;
    Tick masterWire=0;
    bool activeSplit=false;

    Tick noise(Tick duration);
    Tick packet(Tick now,bool fromMaster);
    void event(Tick at,uint64_t type,uint64_t node,uint64_t job);
    void upload(int node);
    ChipSlot submitChip(int node,const ChipWork& work,uint32_t reserved=0);
    Tick readChip(int node,const ChipSlot& slot);
    void settle(int node,const ChipSlot& slot,const ChipWork& work,Tick time,bool cancelled);
public:
    explicit Machine(Config settings);
    const Config& settings() const { return config; }
    const Stats& stats() const { return telemetry; }
    const std::vector<NodeStats>& nodeStats() const { return nodes; }
    bool canSplit() const { return nodes.size()>1 && !activeSplit; }
    Tick now() const { return nodes[0].clock; }

    void visit(int node,uint64_t count=1);
    Tick duration(const ChipWork& work) const;
    void one(int node,const ChipWork& work);
    void chips(int node,const std::vector<ChipWork>& work,const Poll& poll);
    void split(Split kind,size_t jobs,int initialBound,const Run& run,const Deliver& deliver,
               const std::vector<Job>* types=nullptr);
    void boundaryWindow() { ++telemetry.boundaryWindows; }
    void report(std::ostream& out,int iteration,bool detail) const;
};

bool selfTest();

} // namespace nb::sp
