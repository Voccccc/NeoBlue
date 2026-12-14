#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <vector>
#include "three_piece.h"
#include "chip_model.h"
#include "asic.h"
#include "endgame_book.h"
#include "host_search.h"
#include "sp_sim.h"
#include "match_controller.h"

#ifndef NEOBLUE_VERSION
#define NEOBLUE_VERSION "2.2.0"
#endif

namespace nb {
using Clock = std::chrono::steady_clock;
// Preserve a secondary draw score inside one centipawn of the main score.
constexpr int SCORE_UNIT = 8;
constexpr int DRAW_TIE_LIMIT = 3;
constexpr int scoreCp(int cp) { return cp * SCORE_UNIT; }
constexpr int INF = scoreCp(32000);
constexpr int MATE = scoreCp(30000);
constexpr int MATE_BAND = MATE - scoreCp(1000);
constexpr int ENDGAME_WIN = scoreCp(20000);
static int displayCp(int value) {
    return (value + (value < 0 ? -SCORE_UNIT / 2 : SCORE_UNIT / 2)) / SCORE_UNIT;
}

constexpr int MAX_PLY = 128;

struct ChipOptions {
    bool squareArbitration = true;
    bool repetitionLookahead = true;
    int matingChecks = 1;
    int singularChecks = 1;
    int rootAlternatives = 3;
    int jobNodes = 8000;
    bool extendOpponentHung = false;
    bool extendPawnSixth = false;
    bool extendMultipleOrPinnedHung = false;
    bool extendConsecutiveHung = false;
};

struct Options {
    enum class Memory { Off, Hints, Resume };
    Memory memory=Memory::Off;
    std::string mode="1997", bookFile="data/period-repertoire.book"; bool ownBook=true, diagnostics=false;
    int threads=1, hashMB=64, moveOverhead=30, maxDepth=20;
    uint64_t detNodes=300000, throughput=0;
    std::string extendedBookFile, bookOverrideFile;
    std::string endgameFile="data/period-endgames.nbe";
    const EndgameBook* endgames=nullptr;
    EvalParams eval;
    ChipOptions chip;
    bool historicalExtensions = true;
    bool historicalDraws = true, twoPartScores=false;
    bool threePieceEndgames = true;
    bool historicalEndgames=false, hostEndgameProbes=true;
    bool rootEvaluation = true;
    bool chipEvaluation = false;
    bool asicEmulator = false;
    sp::Config cluster;
    bool clusterDetail=false;
    bool matchController=false, offerPonder=true;
    uint64_t matchClockRate=0;
    bool reconstructedHost = false;
    bool hostNoProgress = true, chipNoProgress=false, hostExtensionProbes=false;
    bool absoluteReplies=false, retainForced=false, filterQuiet=true;
    int hostCompetitiveness=32, hostCreditPercent=100, clockReservePercent=100;
    bool reverseQuietOrder=false;
    int asicAttackPlies = 0;
    int chipFastWindow = 0;
    bool logClockReserve = true;
};
// A shared position index combines the repertoire, the extended-book
// search offsets and an optional last-minute override file.
struct BookEntry {
    int repertoireWeight = 0, overrideWeight = 0, bonus = 0;
    bool mayPlayDirectly = false;
};

struct BookData {
    enum class Role { Repertoire, Extended, Override };
    struct Decision {
        std::string move;
        const char* source = "";
    };
    std::unordered_map<uint64_t, std::map<uint32_t, BookEntry>> positions;
    size_t directCount = 0, extendedCount = 0;

    static const std::string& startFen() {
        static const std::string fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
        return fen;
    }

    void addDirect(const Board& board, Move move, int weight, Role role) {
        auto& entry = positions[board.hash()][pack(move)];
        auto& value = role == Role::Override ? entry.overrideWeight : entry.repertoireWeight;
        value = std::min(100000000, value + std::clamp(weight, 1, 100000));
        ++directCount;
    }

    void load(const std::string& path, Role role) {
        std::ifstream file(path);
        for (std::string line; std::getline(file, line);) {
            if (line.empty() || line[0] == '#') continue;
            std::vector<std::string> fields;
            size_t from = 0;
            for (size_t to; (to = line.find(" || ", from)) != std::string::npos; from = to + 4)
                fields.push_back(line.substr(from, to - from));
            fields.push_back(line.substr(from));
            if (fields.size() < 2) continue;

            Board board;
            if (fields[0] == "EXT") {
                if (role == Role::Override || fields.size() < 4 || !board.setFen(fields[1])) continue;
                Move move;
                if (!parseMove(board, fields[2], move)) continue;
                std::istringstream value(fields[3]);
                int bonus;
                if (!(value >> bonus)) continue;
                auto& entry = positions[board.hash()][pack(move)];
                entry.bonus = std::clamp(bonus, -50, 50);
                // Older and hand-written EXT records retain their existing
                // eligibility. New generated records declare their evidence.
                std::string action;
                if (fields.size() > 4) std::istringstream(fields[4]) >> action;
                entry.mayPlayDirectly = fields.size() == 4 || action == "auto";
                ++extendedCount;
            } else if (role != Role::Extended && fields[0] == "LINE") {
                if (fields.size() != 3 || !board.setFen(startFen())) continue;
                std::istringstream weightText(fields[1]), lineMoves(fields[2]);
                int weight;
                if (!(weightText >> weight) || weight <= 0) continue;
                for (std::string token; lineMoves >> token;) {
                    Move move;
                    if (!parseMove(board, token, move)) break;
                    addDirect(board, move, weight, role);
                    board.make(move);
                }
            } else if (role != Role::Extended && board.setFen(fields[0])) {
                std::istringstream moveAndWeight(fields[1]);
                std::string token;
                Move move;
                if (!(moveAndWeight >> token) || !parseMove(board, token, move)) continue;
                int weight = 1;
                if ((moveAndWeight >> weight) && weight <= 0) continue;
                addDirect(board, move, weight, role);
            }
        }
    }

    Decision directMove(const Board& board) const {
        auto found = positions.find(board.hash());
        if (found == positions.end()) return {};
        std::pair<int, int> best{};
        uint32_t move = 0;
        for (const auto& [key, entry] : found->second) {
            auto priority = std::make_pair(entry.overrideWeight, entry.repertoireWeight);
            if (priority > best) {
                best = priority;
                move = key;
            }
        }
        if (!move) return {};
        return {moveUci(unpack(move)), best.first ? "override" : "repertoire"};
    }

    int bonus(const Board& board, Move move) const {
        auto found = positions.find(board.hash());
        if (found == positions.end()) return 0;
        auto entry = found->second.find(pack(move));
        return entry == found->second.end() ? 0 : entry->second.bonus;
    }

    std::string decisiveExtendedMove(Board& board, bool forecast=false) const {
        auto found = positions.find(board.hash());
        if (found == positions.end()) return {};
        std::vector<Move> legal;
        board.legal(legal);
        int best = -INF, second = -INF;
        bool eligible = false;
        Move choice;
        for (Move move : legal) {
            auto entry = found->second.find(pack(move));
            int offset = entry == found->second.end() ? 0 : entry->second.bonus;
            if (offset > best) {
                second = best;
                best = offset;
                eligible = entry != found->second.end() && entry->second.mayPlayDirectly;
                choice = move;
            } else if (offset > second) {
                second = offset;
            }
        }
        // A unique positive leader can guide speculative work. A move
        // played on the clock must still pass both automatic-play tests.
        if (forecast) return best>0 && best>second ? moveUci(choice) : std::string{};
        return eligible && best >= 45 && best - second >= 20 ? moveUci(choice) : std::string{};
    }
};

struct EvaluationImage {
    std::array<std::array<int, 128>, KING + 1> placement{};
    int rootPhase;
    uint64_t checksum = 14695981039346656037ULL;

    EvaluationImage(const Board& root, const EvalParams& p) : rootPhase(materialPhase(root)) {
        // The original table values are unpublished. Keep the existing
        // placement terms, with a modest reduction of centrality in sparse roots.
        for (int square = 0; square < 128; ++square) {
            if (square & 0x88) { square += 7; continue; }
            const int file = square & 7, rank = square >> 4;
            const int center = 7 - (std::abs(2*file - 7) + std::abs(2*rank - 7)) / 2;
            for (int type = PAWN; type <= KING; ++type) {
                int value = pieceValue(type, p);
                if (type == PAWN) value += rank * p.pawnAdvance;
                if (type == KNIGHT || type == BISHOP)
                    value += center * p.centralControl * (72 + rootPhase) / 96;
                placement[type][square] = value;
                checksum = (checksum ^ uint64_t(value)) * 1099511628211ULL;
            }
        }
    }
};

static int evaluate(const Board& b, const EvalParams& p, const RookFileTable& rookFiles,
                    const EvaluationImage* image = nullptr) {
    int score=0,mat[2]={},bishops[2]={},pawns[2][8]={},phase=0;
    unsigned rookFileMask[2]={};
    static const int knightDirs[8]={33,31,18,14,-14,-18,-31,-33};
    static const int rays[8]={16,-16,1,-1,15,17,-15,-17};
    phase=materialPhase(b);
    for(int s=0;s<128;++s){if(s&0x88){s+=7;continue;}int pc=b.sq[s];if(!pc)continue;int side=pc>0?0:1,sign=side==0?1:-1,t=typeOf(pc),f=s&7,r=s>>4,rel=side==0?r:7-r;mat[side]+=pieceValue(t,p);if(t==BISHOP)++bishops[side];if(t==PAWN)++pawns[side][f];
        int center=7-(std::abs(2*f-7)+std::abs(2*r-7))/2;
        if (image) score += sign * (image->placement[t][side == 0 ? s : (s ^ 112)] - pieceValue(t, p));
        else {
            if(t==PAWN)score+=sign*rel*p.pawnAdvance;
            if(t==KNIGHT||t==BISHOP)score+=sign*center*p.centralControl;
        }
        if(t==KNIGHT||t==BISHOP||t==ROOK||t==QUEEN){int moves=0;if(t==KNIGHT){for(int d:knightDirs){int q=s+d;if(!(q&0x88)&&sideOf(b.sq[q])!=sign)++moves;}}else{int lo=t==BISHOP?4:0,hi=t==ROOK?4:8;for(int i=lo;i<hi;++i){int q=s+rays[i];while(!(q&0x88)){if(sideOf(b.sq[q])==sign)break;++moves;if(b.sq[q])break;q+=rays[i];}}}score+=sign*std::min(moves,24)*p.mobility;}
        if(t==ROOK){rookFileMask[side]|=1u<<f;if(rel==6)score+=sign*p.rookSeventh;}
        if (t == KNIGHT && rel >= 3 && rel <= 5 && !b.pawnAttacks(s, -sign))
            score += sign * p.outpost;
    }
    score+=mat[0]-mat[1];if(bishops[0]>=2)score+=p.bishopPair;if(bishops[1]>=2)score-=p.bishopPair;
    for(int side=0;side<2;++side){int sign=side==0?1:-1;for(int f=0;f<8;++f)if(pawns[side][f]){if(pawns[side][f]>1)score-=sign*(pawns[side][f]-1)*p.doubledPawn;if((f==0||!pawns[side][f-1])&&(f==7||!pawns[side][f+1]))score-=sign*p.isolatedPawn;}
    }
    // Score the presence of a majority independently on each wing. A sum of
    // raw pawn differences would duplicate the material term.
    for (int firstFile : {0, 4}) {
        int difference = 0;
        for (int file = firstFile; file < firstFile + 4; ++file)
            difference += pawns[0][file] - pawns[1][file];
        score += ((difference > 0) - (difference < 0)) * p.pawnMajority;
    }
    // Passed and backward pawns, with advancement-dependent endgame emphasis.
    for(int s=0;s<128;++s){if(s&0x88){s+=7;continue;}int pc=b.sq[s];if(typeOf(pc)!=PAWN)continue;int side=pc>0?0:1,sign=side==0?1:-1,f=s&7,r=s>>4,rel=side==0?r:7-r;bool passed=true;
        for(int ff=std::max(0,f-1);ff<=std::min(7,f+1);++ff)for(int rr=0;rr<8;++rr){int q=rr*16+ff;if(b.sq[q]==(side==0?-PAWN:PAWN)&&((side==0&&rr>r)||(side==1&&rr<r)))passed=false;}
        if(passed)score+=sign*(p.passedPawn+rel*p.passedAdvance*(24-phase)/24);
        else {int advance=s+(side==0?16:-16);bool supported=false;for(int df:{-1,1}){int ff=f+df;if(ff>=0&&ff<8&&b.sq[r*16+ff]==sign*PAWN)supported=true;}if(!(advance&0x88)&&!supported&&b.attacked(advance,-sign))score-=sign*p.backwardPawn;}
    }
    // Rook-file entries include a phase-scaled component near the king.
    for(int side=0;side<2;++side){int sign=side==0?1:-1;int ks=b.king[side];if(ks>=0){int shelter=0,pressure=0;for(int df=-1;df<=1;++df){int ff=(ks&7)+df,rr=(ks>>4)+(side==0?1:-1);if(ff>=0&&ff<8&&rr>=0&&rr<8&&b.sq[rr*16+ff]==sign*PAWN)++shelter;}for(int df=-1;df<=1;++df)for(int dr=-1;dr<=1;++dr){int ff=(ks&7)+df,rr=(ks>>4)+dr;if(ff>=0&&ff<8&&rr>=0&&rr<8&&b.attacked(rr*16+ff,-sign))++pressure;}score+=sign*(shelter*p.kingShelter-pressure*p.kingAttack)*phase/24;}
        for(int f=0;f<8;++f)if(rookFileMask[side]&(1u<<f))
            score+=sign*rookFiles.score(b,p,phase,side,f,!pawns[side][f],!pawns[1-side][f]);
    }
    // Penalize pieces absolutely pinned to their king by an opposing slider.
    for(int side=0;side<2;++side){int sign=side==0?1:-1,ks=b.king[side];for(int i=0;i<8;++i){int q=ks+rays[i],blocker=-1;while(!(q&0x88)){if(b.sq[q]){if(blocker<0){if(sideOf(b.sq[q])!=sign)break;blocker=q;}else{int t=typeOf(b.sq[q]);bool slider=sideOf(b.sq[q])==-sign&&(t==QUEEN||(i<4&&t==ROOK)||(i>=4&&t==BISHOP));if(slider)score-=sign*p.pinnedPiece*std::max(1,pieceValue(typeOf(b.sq[blocker]),p)/p.pawn/2);break;}}q+=rays[i];}}
    }
    return scoreCp((score+(b.side==1?p.tempo:-p.tempo))*b.side);
}

struct TTEntry {uint64_t key=0;int32_t score=0;int8_t depth=-1;uint8_t bound=0;uint32_t best=0;uint16_t age=0;};
enum { EXACT=1, LOWER=2, UPPER=3 };

constexpr int PANIC_SCORE_DROP = scoreCp(15);
enum class ClockDecision { Continue, Panic, Stop };
static ClockDecision matchClockDecision(Clock::time_point now, Clock::time_point normal,
                                        Clock::time_point hard, bool unresolved, bool dropped) {
    if (now >= hard) return ClockDecision::Stop;
    if (now < normal) return ClockDecision::Continue;
    return unresolved || dropped ? ClockDecision::Panic : ClockDecision::Stop;
}

static int matchMovesRemaining(int fullMove) {
    if (fullMove <= 40) return 41 - fullMove;
    if (fullMove <= 60) return 61 - fullMove;
    return 30; // Planning horizon for the final sudden-death period.
}

static int matchReserveMs(int remaining, int fullMove) {
    // Rounded median reserves fitted to the logged on-clock normal alarms
    // in games 1–4. For short GUI clocks cap the reservation at half the balance.
    const int reserveSeconds = fullMove <= 13 ? 900 : fullMove <= 20 ? 1050
                             : fullMove <= 40 ? 1500 : fullMove <= 60 ? 1650 : 0;
    return std::min(remaining / 2, reserveSeconds * 1000);
}

// Deep Blue Figure 1 uses a two-ply threshold and quarter-ply credits.
static int cashExtensionCredit(int& mine, int& theirs) {
    return host::cash(mine,theirs,MAX_PLY);
}

struct Shared {
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> nodes{0}, hostNodes{0}, chipNodes{0}, chipQnodes{0}, chipProbes{0}, cutoffs{0};
    std::atomic<uint64_t> fastEvaluations{0}, slowEvaluations{0};
    std::atomic<uint64_t> asicCommands{0}, asicFastDecisions{0}, asicExactRepeats{0}, asicAttackModes{0}, asicNoProgress{0};
    std::atomic<uint64_t> chipMatingChecks{0}, chipSingularChecks{0};
    std::atomic<uint64_t> chipAborts{0}, chipOffsetProbes{0}, chipRootExtensions{0}, chipPawnExtensions{0};
    std::atomic<uint64_t> chipCaptureMode{0}, chipHungExtensions{0};
    std::atomic<uint64_t> threatProbes{0}, envelopeHits{0};
    std::atomic<uint64_t> creditExtensionPlies{0}, creditResearches{0};
    host::Trace<MAX_PLY> hostTrace;
    std::atomic<uint64_t> workerTtImports{0};
    std::atomic<uint64_t> dispatchJobs{0}, dispatchBoundRaises{0};
    std::atomic<uint64_t> nearDraws{0}, endgameHits{0}, hostEndgameHits{0}, fortressDraws{0};
    std::atomic<int> maxPly{0}, maxHostPly{0}, iterationMaxPly{0};
    std::atomic<int> rootResearches{0};
    std::atomic<bool> rootDropped{false}, timedOut{false}, panicUsed{false};
    Clock::time_point normalDeadline=Clock::time_point::max(), hardDeadline=Clock::time_point::max();
    bool matchClock=false, pondering=false, matchSession=false, hitConfirmed=false, modelClock=false;
    uint64_t clockRate=0;
    std::atomic<uint64_t> clusterMilliseconds{0};
    Clock::time_point chargedFrom=Clock::time_point::max();
    const char* clockStop="none";
    int normalBudgetMs=-1, hardBudgetMs=-1;
    int ponderCreditMs=0;
    int whiteClock=-1, blackClock=-1, movesToGo=0;
    bool explicitMoveTime=false;
    std::mutex deadlineMutex;
    std::condition_variable ponderChanged;
    uint64_t nodeLimit=0,rateLimit=0;Clock::time_point started=Clock::now();

    Clock::time_point clockNow() const {
        if (clockRate) {
            const auto visits=nodes.load(std::memory_order_relaxed);
            return started+std::chrono::milliseconds(visits/clockRate*1000+visits%clockRate*1000/clockRate);
        }
        if (modelClock) return started+std::chrono::milliseconds(clusterMilliseconds.load());
        return Clock::now();
    }

    int chargedMs() const {
        if (chargedFrom==Clock::time_point::max()) return 0;
        return int(std::clamp<int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            clockNow()-chargedFrom).count(),0,2147483647));
    }

    void startClock(Clock::time_point now, int priorSearchMs=0) {
        chargedFrom=now;
        ponderCreditMs = std::clamp(priorSearchMs, 0, normalBudgetMs);
        normalDeadline = now + std::chrono::milliseconds(normalBudgetMs - ponderCreditMs);
        hardDeadline = now + std::chrono::milliseconds(hardBudgetMs);
    }

    void waitForPonderRelease() {
        std::unique_lock<std::mutex> lock(deadlineMutex);
        ponderChanged.wait(lock, [&] { return !pondering; });
    }

    bool checkClock(bool iterationComplete = false) {
        std::lock_guard<std::mutex> lock(deadlineMutex);
        if (stop.load(std::memory_order_relaxed)) return true;
        const auto now=clockNow();
        auto decision = matchClockDecision(now, normalDeadline, hardDeadline,
                                           !iterationComplete && rootResearches.load() > 0,
                                           !iterationComplete && rootDropped.load());
        if (decision == ClockDecision::Panic) panicUsed.store(true);
        if (decision == ClockDecision::Stop) {
            clockStop=now>=hardDeadline?"panic_limit":iterationComplete?"iteration_complete":"normal_limit";
            timedOut.store(true);
            stop.store(true);
        }
        return stop.load(std::memory_order_relaxed);
    }
};

struct ChipCheckBudget {
    std::array<int, 2> mating{};
    std::array<int, 2> singular{};
};

struct ChipJob {
    int remaining;
    bool aborted = false;
    bool ignoreRepetition = false;
    const std::vector<Move>* extensions = nullptr;
    int slowEstimateWhite = 0;

    bool visit() {
        if (remaining < 0) return true;
        if (remaining == 0) {
            aborted = true;
            return false;
        }
        --remaining;
        return true;
    }
};

struct CreditEntry { uint64_t key=0; int credit=0; };

class Searcher {
public:
    Options opt; Shared* shared;std::vector<TTEntry> tt; uint16_t age=0;
    RookFileTable rookFiles;
    std::array<std::array<uint32_t,2>,MAX_PLY> killers{};
    std::array<std::array<int,128>,128> history{};
    std::array<uint64_t,MAX_PLY> path{};
    std::array<bool,MAX_PLY> forcingPath{};
    std::array<std::vector<Move>,MAX_PLY> legalPath;
    std::vector<CreditEntry> creditTable = std::vector<CreditEntry>(16384);
    std::vector<TTEntry> workerResults;
    bool exportWorkerResults = false;
    uint64_t localNodes = 0;
    std::vector<Move> pv[MAX_PLY];
    unsigned clockPoll = 0;
    const EvaluationImage* image;
    const chip_eval::Image* chipImage;
    host::Envelope hostEnvelope;
    struct HostOrder { uint64_t key=0; Move move; };
    std::vector<HostOrder> hostOrder;
    struct HostFrame { Board board; Move followed; bool valid=false; };
    std::array<HostFrame,MAX_PLY> hostPath;
    std::array<bool,MAX_PLY> chipOnly{};
    int hostIteration=0;
    sp::Machine* machine=nullptr;
    int logicalNode=0;
    enum class Expected { Principal, Cut, All };
    bool auxiliarySearch=false;

    bool parallelEvidence(int ply) const {
        return remote && !auxiliarySearch && machine->settings().historicalSearch
            && hostIteration>machine->settings().warmup && ply<=machine->settings().splitPly
            && machine->canSplit();
    }

    Searcher& prepareWorker(int node,int ply) {
        auto& worker=remote(node);
        worker.beginRemote(*this);
        std::copy_n(path.begin(),ply+1,worker.path.begin());
        std::copy_n(forcingPath.begin(),ply+1,worker.forcingPath.begin());
        std::copy_n(legalPath.begin(),ply+1,worker.legalPath.begin());
        std::copy_n(hostPath.begin(),ply+1,worker.hostPath.begin());
        return worker;
    }
    std::function<Searcher&(int)> remote;
    uint64_t jobStart=0, remoteGeneration=0;

    bool remoteStopped() const {
        return logicalNode && machine->settings().workerVisits &&
            localNodes-jobStart>=machine->settings().workerVisits;
    }

    void beginRemote(const Searcher& master) {
        jobStart=localNodes;
        ++remoteGeneration;
        age=master.age;
        hostIteration=master.hostIteration;
        hostEnvelope=master.hostEnvelope;
        workerResults.clear();
    }

    sp::Status remoteStatus() const {
        if (shared->stop.load(std::memory_order_relaxed)) return sp::Status::Interrupted;
        return remoteStopped()?sp::Status::Redistribute:sp::Status::Done;
    }
    explicit Searcher(const Options& o,Shared* sh,const EvaluationImage* evalImage=nullptr,
                      const chip_eval::Image* config=nullptr):opt(o),shared(sh),rookFiles(o.eval),image(evalImage),chipImage(config){size_t n=std::max<size_t>(1024,size_t(std::max(1,o.hashMB))*1024*1024/sizeof(TTEntry));tt.resize(n);if(o.reconstructedHost)hostOrder.resize(4096);}

    int staticEvaluation(const Board& b) const {
        if (opt.chipEvaluation && chipImage) {
            const int cp=chip_eval::score(b,*chipImage);
            return opt.twoPartScores?score_words::ordinary(cp):scoreCp(cp);
        }
        return evaluate(b,opt.eval,rookFiles,image);
    }

    int shiftEvaluation(int value,int cp) const {
        return opt.twoPartScores?score_words::shift(value,cp):value+scoreCp(cp);
    }

    int commandThreshold(int value) const {
        return opt.twoPartScores?value:asicThreshold(value);
    }

    bool chipStaticAtLeast(const Board& b, int threshold, ChipJob* job) {
        if (!chipImage) return staticEvaluation(b)>=threshold;
        const chip_eval::Pieces pieces(b);
        auto fast=chip_eval::fast(b,*chipImage,pieces);
        shared->fastEvaluations.fetch_add(1,std::memory_order_relaxed);
        if (opt.chipFastWindow && job) {
            const int estimate=scoreCp((fast.fast+job->slowEstimateWhite)*b.side);
            if (std::abs(estimate-threshold)>scoreCp(opt.chipFastWindow)) return estimate>=threshold;
        }
        const auto full=chip_eval::full(b,*chipImage,pieces,fast);
        shared->slowEvaluations.fetch_add(1,std::memory_order_relaxed);
        if (job) job->slowEstimateWhite=(3*job->slowEstimateWhite+full.total-fast.fast)/4;
        return scoreCp(full.total*b.side)>=threshold;
    }
    bool shouldStop() {
        const bool tick=machine && !logicalNode && shared->modelClock &&
            shared->clusterMilliseconds.exchange(machine->now()/1000000,std::memory_order_relaxed)
                !=machine->now()/1000000;
        if (shared->stop.load(std::memory_order_relaxed) || remoteStopped()) return true;
        if (machine && !logicalNode && machine->settings().budget &&
            machine->now()>=machine->settings().budget) {
            shared->timedOut.store(true,std::memory_order_relaxed);
            shared->stop.store(true,std::memory_order_relaxed);
            return true;
        }
        uint64_t nodes = shared->nodes.load(std::memory_order_relaxed);
        if (shared->nodeLimit && nodes >= shared->nodeLimit) {
            shared->stop.store(true);
            return true;
        }
        if (shared->rateLimit && nodes && (nodes & 255) == 0) {
            uint64_t whole = nodes / shared->rateLimit, part = nodes % shared->rateLimit;
            auto target = shared->started + std::chrono::seconds(whole)
                + std::chrono::milliseconds(part * 1000 / shared->rateLimit);
            while (Clock::now() < target && !shared->checkClock())
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if ((clockPoll++ & 127)==0 || tick) return shared->checkClock();
        return shared->stop.load(std::memory_order_relaxed);
    }
    static void raiseMax(std::atomic<int>& maximum, int ply) {
        int seen = maximum.load(std::memory_order_relaxed);
        while (ply > seen && !maximum.compare_exchange_weak(seen, ply, std::memory_order_relaxed)) {}
    }

    void countNode(std::atomic<uint64_t>& counter, int ply) {
        ++localNodes;
        if (&counter==&shared->hostNodes) {
            if (machine) machine->visit(logicalNode);
            if (auxiliarySearch) ++shared->hostTrace.auxiliaryVisits;
        }
        counter.fetch_add(1, std::memory_order_relaxed);
        shared->nodes.fetch_add(1, std::memory_order_relaxed);
        raiseMax(shared->maxPly, ply);
        raiseMax(shared->iterationMaxPly, ply);
    }

    void importWorkerResults(const Searcher& worker) { importWorkerEntries(worker.workerResults); }

    void importWorkerEntries(const std::vector<TTEntry>& entries) {
        for (const auto& result : entries) {
            auto& entry = tt[result.key % tt.size()];
            if (entry.age != age || result.depth > entry.depth
                || (result.depth == entry.depth && result.bound == EXACT && entry.bound != EXACT)) {
                entry = result;
                entry.age = age;
                shared->workerTtImports.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }

    int repetitionDistance(const Board& b, uint64_t key, int ply) {
        path[ply] = key;
        for (int back = ply - 2; back >= std::max(0, ply - std::min(b.half, 32)); back -= 2) {
            if (path[back] == key) return ply - back;
        }
        const int last = int(b.positionHistory.size()) - 1;
        int prior = 0;
        for (int i = last - 2; i >= std::max(0, last - b.half); i -= 2) {
            if (b.positionHistory[i] == key) {
                if (prior) return prior;
                prior = last - i;
            }
        }
        return 0;
    }

    int drawValue(const Board& b, int distance = 0) const {
        if (!opt.historicalDraws) return 0;
        if (opt.twoPartScores && chipImage) return chip_eval::drawRank(b,*chipImage,distance);
        const int positional = displayCp(staticEvaluation(b))
            - (opt.chipEvaluation && chipImage ? chipImage->tempo(b.side<0) : opt.eval.tempo);
        if (!distance) return std::clamp(positional / 32, -DRAW_TIE_LIMIT, DRAW_TIE_LIMIT);
        const int urgency = std::clamp(5 - distance / 2, 1, DRAW_TIE_LIMIT);
        return positional < 0 ? urgency : positional > 0 ? -urgency : 0;
    }

    struct DrawClaim { Move move; int value = -INF; };

    DrawClaim imminentRepetition(Board& b, const std::vector<Move>& moves, int threshold) {
        if (!opt.historicalDraws || threshold > DRAW_TIE_LIMIT || b.half < 7) return {};
        const int last = int(b.positionHistory.size()) - 1;
        const int first = std::max(0, last - std::min(b.half, 31));
        std::array<int, 16> repeatedPositions{};
        int count = 0;
        for (int i = last - 1; i >= first; i -= 2) {
            for (int j = i - 2; j >= first; j -= 2) {
                if (b.positionHistory[i] == b.positionHistory[j]) {
                    repeatedPositions[count++] = i;
                    break;
                }
            }
        }
        if (!count) return {};

        DrawClaim best;
        for (Move move : moves) {
            if (typeOf(b.sq[move.from]) == PAWN || b.sq[move.to]) continue;
            auto undo = b.make(move, false);
            uint64_t key = b.repetitionHash();
            b.unmake(move, undo);
            for (int j = 0; j < count; ++j) {
                int i = repeatedPositions[j];
                if (b.positionHistory[i] != key) continue;
                int value = drawValue(b, last + 1 - i);
                if (value >= threshold && value > best.value) best = {move, value};
                break;
            }
        }
        return best;
    }

    bool endgameEligible(const Board& b) const {
        return opt.threePieceEndgames && b.nonKingCount == 1 && !b.castle;
    }

    std::optional<int> endgameValue(const Board& b,int ply,bool countHit=true) {
        if (!endgameEligible(b)) return std::nullopt;
        for (int square = 0; square < 128; ++square) {
            if (square & 0x88) { square += 7; continue; }
            int piece = b.sq[square];
            int kind = typeOf(piece);
            if (!piece || kind == KING) continue;
            if (kind != PAWN && kind != ROOK && kind != QUEEN) return std::nullopt;
            const int strong = sideOf(piece);
            auto normalized = [&](int sq) {
                int compact = (sq >> 4) * 8 + (sq & 7);
                return strong > 0 ? compact : compact ^ 56;
            };
            const auto& tables = threePieceTables();
            const auto& table = kind == PAWN ? tables.pawn : kind == ROOK ? tables.rook : tables.queen;
            const int distance = table.distance(normalized(b.king[strong > 0 ? 0 : 1]),
                                                normalized(b.king[strong > 0 ? 1 : 0]),
                                                normalized(square), b.side == strong);
            // Near the 50-move limit, leave uncertain pawn-reset lines to search.
            if (distance && b.half + distance - 1 > 100) return std::nullopt;
            if (countHit) ++shared->endgameHits;
            if (!distance) return drawValue(b);
            if (opt.twoPartScores && chipImage)
                return score_words::theoretical(b.side==strong?1:-1,chip_eval::positionalScore(b,*chipImage));
            const int score = kind == PAWN ? ENDGAME_WIN - scoreCp(distance - 1)
                                          : MATE - ply - (distance - 1);
            return b.side == strong ? score : -score;
        }
        return std::nullopt;
    }

    static int capturedPiece(const Board& b, Move move) {
        return captureKind(b,move);
    }

    int capturePriority(const Board& b, Move move, int victim) const {
        return 100000 + pieceValue(victim, opt.eval) * 16
            - pieceValue(typeOf(b.sq[move.from]), opt.eval);
    }

    static auto chipPriority(const Board& b, Move move) {
        return chipOrderKey(b,move);
    }

    enum CheckKind { MatingCheck = 1, SingularCheck = 2 };

    static bool hasSimplyHungPiece(const Board& b, int side) {
        for (int square = 0; square < 128; ++square) {
            if (square & 0x88) { square += 7; continue; }
            int piece = b.sq[square];
            if (sideOf(piece) == side && typeOf(piece) != KING
                && b.attacked(square, -side) && !b.attacked(square, side))
                return true;
        }
        return false;
    }

    // Run on the position after a checking move. The defender's other legal
    // replies are searched normally even when the king has no escape square.
    static int chipCheckKind(Board& b, Move move, bool allowMating, bool allowSingular) {
        const int defendingSide = b.side;
        const int king = b.king[defendingSide > 0 ? 0 : 1];
        const int fileDistance = std::abs((king & 7) - (move.to & 7));
        const int rankDistance = std::abs((king >> 4) - (move.to >> 4));
        const bool adjacent = std::max(fileDistance, rankDistance) == 1;
        const int movedPiece = typeOf(b.sq[move.to]);
        const bool queenContact = adjacent && movedPiece == QUEEN;
        if (queenContact && allowMating) return MatingCheck;

        int escapes = 0;
        for (int direction : {16, -16, 1, -1, 15, 17, -15, -17}) {
            const int target = king + direction;
            if ((target & 0x88) || sideOf(b.sq[target]) == defendingSide
                || typeOf(b.sq[target]) == KING) continue;
            Move escape{uint8_t(king), uint8_t(target)};
            auto undo = b.make(escape, false);
            const bool legal = !b.inCheck(defendingSide);
            b.unmake(escape, undo);
            if (legal && ++escapes == 2) break;
        }
        if (allowMating && escapes == 0) return MatingCheck;
        if (!allowSingular) return 0;

        const bool rookContact = adjacent && movedPiece == ROOK && fileDistance + rankDistance == 1;
        if (escapes == 1 || queenContact || rookContact) return SingularCheck;
        // An attacked, undefended piece is a conservative approximation of
        // the chip's apparent-safe-capture (hung piece) signal.
        return hasSimplyHungPiece(b, defendingSide) ? SingularCheck : 0;
    }

    static int recaptureExtension(Move move, Move previous, int victim, bool check, int budget) {
        return budget > 0 && !check && victim && previous && move.to == previous.to;
    }

    void setPv(int ply, Move move) {
        auto& line = pv[ply];
        line.clear();
        line.push_back(move);
        line.insert(line.end(), pv[ply + 1].begin(), pv[ply + 1].end());
    }

    // One integer threshold models the chip's pass/fail response. A child's
    // score negates the parent's, so it must fail at the complementary test.
    bool chipAtLeast(Board& b, int depth, int threshold, int ply, int extBudget,
                     Move previous, ChipCheckBudget checks, int qdepth = 0, ChipJob* job = nullptr) {
        pv[ply].clear();
        if (job && !job->visit()) return false;
        const auto* rootExtensions = job ? job->extensions : nullptr;
        if (job) job->extensions = nullptr;
        if (opt.historicalExtensions && depth == 0 && qdepth == 0 && extBudget > 0 && previous
            && b.sq[previous.to] == -b.side * PAWN && (previous.to >> 4) == (b.side > 0 ? 1 : 6)) {
            ++depth;
            --extBudget;
            shared->chipPawnExtensions.fetch_add(1, std::memory_order_relaxed);
        }
        if (opt.chip.extendOpponentHung && depth == 0 && qdepth == 0 && extBudget > 0
            && hasSimplyHungPiece(b, -b.side)) {
            ++depth;
            --extBudget;
            shared->chipHungExtensions.fetch_add(1, std::memory_order_relaxed);
        }
        countNode(depth > 0 ? shared->chipNodes : shared->chipQnodes, ply);
        if (shouldStop()) return false;

        const bool check = b.inCheck(b.side);
        const int repetition = job && job->ignoreRepetition ? 0 : repetitionDistance(b, b.repetitionHash(), ply);
        const bool draw = b.half >= 100 || b.insufficientMaterial() || repetition;
        const bool standPat = !draw && !endgameEligible(b) && depth <= 0 && !check
            && chipStaticAtLeast(b,threshold,job);
        const int sideIndex = b.side > 0 ? 0 : 1;
        const bool allowMating = checks.mating[sideIndex] > 0;
        const bool allowSingular = checks.singular[sideIndex] > 0;
        const bool repetitionLookahead = opt.historicalDraws && opt.chip.repetitionLookahead
            && (!job || !job->ignoreRepetition) && b.half >= 7 && threshold <= DRAW_TIE_LIMIT;
        const bool capturesOnly = depth <= 0 && !check && !draw && !standPat
            && !allowMating && !allowSingular && !repetitionLookahead;
        std::vector<Move> moves;
        b.legal(moves, draw || standPat,
                capturesOnly ? Board::MoveMode::CapturesAndPromotions : Board::MoveMode::All);
        if (capturesOnly) {
            shared->chipCaptureMode.fetch_add(1, std::memory_order_relaxed);
            if (moves.empty()) {
                std::vector<Move> first;
                b.legal(first, true);
                if (first.empty()) return drawValue(b) >= threshold;
            }
        }
        if (!capturesOnly && moves.empty()) return (check ? -MATE + ply : drawValue(b)) >= threshold;
        if (draw) return drawValue(b, repetition) >= threshold;
        auto known = endgameValue(b, ply);
        if (known && *known >= threshold) return true;
        if (standPat || (!known && endgameEligible(b) && depth <= 0 && !check
                         && chipStaticAtLeast(b,threshold,job))) return true;

        if (ply == MAX_PLY - 1 || (depth <= 0 && qdepth >= 16))
            return staticEvaluation(b) >= threshold;

        if (depth > 0 && check && extBudget > 0) {
            ++depth;
            --extBudget;
        }
        const bool quiescence = depth <= 0;
        if (opt.chip.repetitionLookahead && (quiescence || known) && (!job || !job->ignoreRepetition)) {
            auto claim = imminentRepetition(b, moves, threshold);
            if (claim.move) {
                pv[ply].push_back(claim.move);
                shared->nearDraws.fetch_add(1, std::memory_order_relaxed);
                return true;
            }
        }
        if (known) return false;
        if (opt.chip.squareArbitration) {
            std::stable_sort(moves.begin(), moves.end(), [&](Move a, Move c) {
                return chipPriority(b, a) > chipPriority(b, c);
            });
        } else {
            auto priority = [&](Move move) {
                int victim = capturedPiece(b, move);
                if (victim) return capturePriority(b, move, victim);
                if (quiescence) return 0;
                return 100 - std::abs(2 * (move.to & 7) - 7) - std::abs(2 * (move.to >> 4) - 7);
            };
            std::stable_sort(moves.begin(), moves.end(), [&](Move a, Move c) {
                return priority(a) > priority(c);
            });
        }

        for (Move move : moves) {
            int victim = capturedPiece(b, move);
            bool quietQmove = quiescence && !check && !victim && !move.promo;
            if (quietQmove && !allowMating && !allowSingular) continue;
            int extension = quiescence ? 0 : recaptureExtension(move, previous, victim, check, extBudget);
            if (!quiescence && extBudget > 0 && rootExtensions
                && std::find(rootExtensions->begin(), rootExtensions->end(), move) != rootExtensions->end())
                extension = 1;
            auto undo = b.make(move, !quietQmove);
            auto childChecks = checks;
            if (quietQmove) {
                int kind = b.inCheck(b.side) ? chipCheckKind(b, move, allowMating, allowSingular) : 0;
                if (!kind) {
                    b.unmake(move, undo);
                    continue;
                }
                b.recordPosition();
                if (kind == MatingCheck) {
                    --childChecks.mating[sideIndex];
                    shared->chipMatingChecks.fetch_add(1, std::memory_order_relaxed);
                } else {
                    --childChecks.singular[sideIndex];
                    shared->chipSingularChecks.fetch_add(1, std::memory_order_relaxed);
                }
            }
            bool replyPasses = chipAtLeast(b, depth - 1 + extension, 1 - threshold,
                                          ply + 1, extBudget - extension, move, childChecks,
                                          quiescence ? qdepth + 1 : 0, job);
            b.unmake(move, undo);
            if ((job && job->aborted) || shared->stop.load(std::memory_order_relaxed)) return false;
            if (!replyPasses) {
                setPv(ply, move);
                shared->cutoffs.fetch_add(1, std::memory_order_relaxed);
                return true;
            }
        }
        return false;
    }

    ChipCheckBudget chipChecks() const {
        return {{opt.chip.matingChecks, opt.chip.matingChecks},
                {opt.chip.singularChecks, opt.chip.singularChecks}};
    }

    static int asicThreshold(int threshold) {
        // Normal weights are integer centipawns on the chip. Preserve the
        // host's finer mate-distance ordering without rounding it to cp.
        if (threshold >= MATE-MAX_PLY)
            return std::min(asic::ScoreMax,asic::Mate+threshold-MATE);
        if (threshold <= -MATE+MAX_PLY)
            return std::max(asic::ScoreMin,-asic::Mate+threshold+MATE);
        if (threshold>MATE_BAND) return asic::Mate-512;
        if (threshold< -MATE_BAND) return -asic::Mate+512;
        return (threshold + (threshold>0?SCORE_UNIT-1:0))/SCORE_UNIT;
    }

    bool dispatchChip(Board& board, int depth, int threshold, int ply, int extensionBudget,
                      Move previous, ChipJob& job, bool primary=false, bool auxiliary=false,
                      sp::ChipWork* measured=nullptr) {
        if (!opt.asicEmulator || !chipImage)
            return chipAtLeast(board,depth,threshold,ply,extensionBudget,previous,chipChecks(),0,&job);
        if (job.remaining==0) { job.aborted=true; return false; }
        asic::Command request;
        request.depth=std::max(0,depth);
        if (opt.twoPartScores) request.orderedThreshold=threshold;
        else request.threshold=asicThreshold(threshold);
        request.plyBase=ply;
        request.previous=previous;
        request.endgames=opt.endgames;
        if (job.remaining>0) request.nodeLimit=uint64_t(job.remaining);
        auto& c=request.controls;
        c.matingChecks=chipChecks().mating;
        c.singularChecks=chipChecks().singular;
        c.rom=opt.threePieceEndgames || opt.endgames;
        c.kpkRom=opt.threePieceEndgames;
        c.drawTies=opt.historicalDraws;
        c.repeatMatches=job.ignoreRepetition?0:1;
        c.nearRepetition=opt.historicalDraws && opt.chip.repetitionLookahead;
        c.fastWindow=opt.chipFastWindow;
        c.filterQuiet=opt.filterQuiet;
        c.attackPlies=opt.asicAttackPlies;
        c.noProgress=opt.chipNoProgress && !auxiliary && !job.ignoreRepetition;
        if (opt.reconstructedHost) c.stackLimit=std::clamp(MAX_PLY-ply,1,asic::StackSlots);
        c.rootExtensions=opt.historicalExtensions && depth>=4 && !auxiliary ? (1<<opt.chip.rootAlternatives)-1 : 0;
        c.extensionMask=opt.historicalExtensions ? asic::PawnSeventh : 0;
        if (opt.chip.extendPawnSixth) c.extensionMask|=asic::PawnSixth;
        if (opt.chip.extendMultipleOrPinnedHung) c.extensionMask|=asic::MultipleOrPinnedHung;
        if (opt.chip.extendConsecutiveHung) c.extensionMask|=asic::ConsecutiveHung;
        if (opt.chip.extendOpponentHung) c.extensionMask|=asic::OpponentHung;
        const auto answer=asic::execute(board,*chipImage,request,[&](bool quiet,int absolutePly) {
            if (shouldStop()) return false;
            countNode(quiet?shared->chipQnodes:shared->chipNodes,absolutePly);
            if (primary) raiseMax(shared->hostTrace.mainCombined,absolutePly);
            return true;
        });
        if (job.remaining>0) job.remaining-=int(answer.counts.nodes());
        job.aborted=!answer.complete();
        ++shared->asicCommands;
        shared->fastEvaluations+=answer.counts.fast;
        shared->slowEvaluations+=answer.counts.slow;
        shared->asicFastDecisions+=answer.counts.fastDecisions;
        shared->asicExactRepeats+=answer.counts.exactRepeats;
        shared->asicAttackModes+=answer.counts.attackMode;
        shared->asicNoProgress+=answer.counts.noProgress;
        if (auxiliary) shared->hostTrace.auxiliaryVisits+=answer.counts.nodes();
        shared->cutoffs+=answer.counts.cutoffs;
        shared->chipMatingChecks+=answer.counts.mating;
        shared->chipSingularChecks+=answer.counts.singular;
        shared->chipPawnExtensions+=answer.counts.pawnExtensions;
        shared->chipHungExtensions+=answer.counts.hungExtensions;
        shared->chipOffsetProbes+=answer.counts.offsetTests;
        shared->chipRootExtensions+=answer.counts.rootExtensions;
        shared->chipCaptureMode+=answer.counts.captureMode;
        shared->nearDraws+=answer.counts.nearRepeats;
        shared->endgameHits+=answer.counts.romHits;
        shared->fortressDraws+=answer.counts.fortressDraws;
        if (machine) {
            const auto status=answer.complete()?sp::Status::Done:answer.state==asic::State::Cancelled
                ?sp::Status::Interrupted:sp::Status::Redistribute;
            const sp::ChipWork work{answer.counts.nodes(),answer.counts.slow,
                answer.counts.mating+answer.counts.singular+answer.counts.pawnExtensions+answer.counts.hungExtensions,
                board.inCheck(board.side),status};
            if (measured) *measured=work;
            else machine->one(logicalNode,work);
        }
        pv[ply]=answer.witness;
        return answer.state==asic::State::AtLeast;
    }

    std::vector<Move> chipRootMoves(Board& b, int depth, int ply, int extensionBudget) {
        if (opt.asicEmulator || !opt.historicalExtensions || !opt.chip.rootAlternatives || depth < 4 || !extensionBudget)
            return {};
        std::vector<Move> moves, competitive;
        b.legal(moves);
        if (moves.size() <= 1) return moves;

        // The published design describes reduced-depth offset searches. The
        // reference threshold, reduced depth and margin are model choices.
        const int threshold = staticEvaluation(b) - scoreCp(32);
        path[ply] = b.repetitionHash();
        for (Move move : moves) {
            auto undo = b.make(move);
            ChipJob job{opt.chip.jobNodes > 0 ? opt.chip.jobNodes : -1};
            shared->chipOffsetProbes.fetch_add(1, std::memory_order_relaxed);
            bool beats = !chipAtLeast(b, 1, 1 - threshold, ply + 1, 0, move, chipChecks(), 0, &job);
            b.unmake(move, undo);
            if (job.aborted || shouldStop()) return {};
            if (beats) competitive.push_back(move);
            if (int(competitive.size()) > opt.chip.rootAlternatives) return {};
        }
        return competitive;
    }

    int nullThreatCredit(const Board& b, int ply,bool auxiliary=false) {
        Board passed = b;
        passed.side = -passed.side;
        passed.ep = -1;
        ChipJob job{opt.chip.jobNodes > 0 ? opt.chip.jobNodes : -1, false, true};
        const int threat = shiftEvaluation(-staticEvaluation(b),160);
        shared->threatProbes.fetch_add(1, std::memory_order_relaxed);
        if (auxiliary) {
            // The pass is a host-side question. The chip receives a fresh
            // position and runs an ordinary, isolated minimum-window job.
            passed.half=0;
            passed.positionHistory.clear();
            passed.recordPosition();
        }
        const auto saved=auxiliary?pv[ply]:std::vector<Move>{};
        const bool hasThreat=dispatchChip(passed,1,threat,ply,0,{},job,false,auxiliary);
        if (auxiliary) pv[ply]=saved;
        if (!hasThreat || job.aborted || shouldStop()) return 0;
        if (auxiliary && job.remaining>=0) job.remaining=opt.chip.jobNodes;
        shared->threatProbes.fetch_add(1,std::memory_order_relaxed);
        bool mate=dispatchChip(passed,1,MATE-MAX_PLY,ply,0,{},job,false,auxiliary);
        if (auxiliary) pv[ply]=saved;
        return !job.aborted && mate ? 4 : 2;
    }

    // Resolve a host window using IBM's documented binary search. This
    // model issues probes serially. Preserve the PV of the best successful
    // threshold because a later failed test can overwrite it.
    std::optional<int> searchChip(Board& b, int depth, int alpha, int beta, int ply, int extBudget,
                                  Move previous, const std::vector<Move>& extensions = {}) {
        int lower = alpha;
        int upper = beta;
        std::vector<Move> line;
        do {
            int threshold = lower + (upper - lower + 1) / 2;
            shared->chipProbes.fetch_add(1, std::memory_order_relaxed);
            // Once the full-width work has moved into the host, the base
            // quiescence call must be allowed to finish without resplitting.
            ChipJob job{depth > 0 && opt.chip.jobNodes > 0 ? opt.chip.jobNodes : -1,
                        false, false, extensions.empty() ? nullptr : &extensions};
            bool passed = dispatchChip(b, depth, threshold, ply, extBudget, previous, job);
            if (shared->stop.load(std::memory_order_relaxed)) return 0;
            if (job.aborted) {
                shared->chipAborts.fetch_add(1, std::memory_order_relaxed);
                pv[ply].clear();
                return std::nullopt;
            }
            if (passed) {
                lower = threshold;
                line = std::move(pv[ply]);
            } else {
                upper = threshold - 1;
            }
        } while (lower < upper);
        pv[ply] = std::move(line);
        return lower;
    }


    std::optional<int> hostChipWindow(Board& board,int depth,int alpha,int beta,int ply,Move previous) {
        auto& trace=shared->hostTrace;
        if (!auxiliarySearch) ++trace.boundary[ply];
        std::vector<Move> line;
        auto probe=[&](int threshold)->std::optional<bool> {
            ++shared->chipProbes;
            ChipJob job{(depth>0 || machine) && opt.chip.jobNodes>0?opt.chip.jobNodes:-1};
            const bool passes=dispatchChip(board,depth,threshold,ply,0,previous,job,
                                           !auxiliarySearch,auxiliarySearch);
            if (job.aborted || shared->stop.load(std::memory_order_relaxed)) {
                if (job.aborted && !shared->stop.load(std::memory_order_relaxed)) ++shared->chipAborts;
                pv[ply].clear();
                return std::nullopt;
            }
            if (passes) line=std::move(pv[ply]);
            return passes;
        };
        auto finish=[&](int value) {
            pv[ply]=std::move(line);
            return std::optional<int>(value);
        };

        if (beta==alpha+1) {
            auto passed=probe(beta);
            return passed?finish(*passed?beta:alpha):std::nullopt;
        }
        int lower=std::max(alpha,-MATE), upper=std::min(beta,MATE);
        if (alpha>=MATE) return finish(alpha);
        if (beta<=-MATE) return finish(beta);
        // Both edges are independent null-window commands.
        std::optional<bool> farEdge;
        if (!auxiliarySearch && machine && machine->settings().probeWidth>1 && alpha> -MATE && beta<=MATE) {
            machine->boundaryWindow();
            const int edges[]{alpha+1,beta};
            std::vector<sp::ChipWork> work(2);
            std::array<bool,2> passes{}, valid{};
            std::array<std::vector<Move>,2> lines;
            for (size_t i=0;i<work.size();++i) {
                ++shared->chipProbes;
                ChipJob job{(depth>0 || machine) && opt.chip.jobNodes>0?opt.chip.jobNodes:-1};
                passes[i]=dispatchChip(board,depth,edges[i],ply,0,previous,job,true,false,&work[i]);
                valid[i]=!job.aborted;
                lines[i]=std::move(pv[ply]);
            }
            std::optional<int> edgeValue;
            std::optional<bool> nearEdge;
            machine->chips(logicalNode,work,[&](size_t i) {
                if (!valid[i]) { ++shared->chipAborts; return true; }
                if (!i) {
                    nearEdge=passes[i];
                    if (passes[i]) line=std::move(lines[i]);
                    else edgeValue=alpha;
                } else {
                    farEdge=passes[i];
                    if (passes[i]) { line=std::move(lines[i]); edgeValue=beta; }
                }
                return !edgeValue;
            });
            if (shouldStop()) return std::nullopt;
            if (edgeValue) return finish(*edgeValue);
            if (!nearEdge || !farEdge) return std::nullopt;
            lower=alpha+1;
            if (!opt.twoPartScores && std::abs(lower)<=scoreCp(asic::StaticMax)) lower=scoreCp(asicThreshold(lower));
            if (lower>=beta) return finish(beta);
        }
        // Test observable window bounds before reconstructing an exact score.
        if (alpha> -MATE && !farEdge) {
            auto over=probe(alpha+1);
            if (!over) return std::nullopt;
            if (!*over) return finish(alpha);
            lower=alpha+1;
            if (!opt.twoPartScores && std::abs(lower)<=scoreCp(asic::StaticMax)) lower=scoreCp(asicThreshold(lower));
            if (lower>=beta) return finish(beta);
        }
        if (beta<=MATE) {
            auto over=farEdge?farEdge:probe(beta);
            if (!over) return std::nullopt;
            if (*over) return finish(beta);
            upper=beta-1;
            if (!opt.twoPartScores && std::abs(beta)<=scoreCp(asic::StaticMax))
                upper=scoreCp(asicThreshold(beta)-1);
        }
        // The hardware's ordinary score ladder is coarser than the host's
        // draw and mate encodings. Skip tests that encode the same chip word.
        while (lower<upper) {
            const auto lowerBound=[&](int threshold) {
                return !opt.twoPartScores && std::abs(threshold)<=scoreCp(asic::StaticMax)
                    ? scoreCp(asicThreshold(threshold)) : threshold;
            };
            const auto upperBound=[&](int threshold) {
                return !opt.twoPartScores && std::abs(threshold)<=scoreCp(asic::StaticMax)
                    ? scoreCp(asicThreshold(threshold)-1) : threshold-1;
            };
            const int span=upper-lower;
            const int thresholds[]{lower+(span+2)/3,lower+(2*span+2)/3};
            if (!auxiliarySearch && machine && machine->settings().historicalSearch
                && machine->settings().probeWidth>1 && span>=scoreCp(8)
                && commandThreshold(thresholds[0])<commandThreshold(thresholds[1])) {
                machine->boundaryWindow();
                std::vector<sp::ChipWork> work(2);
                std::array<std::optional<bool>,2> results;
                std::array<std::vector<Move>,2> lines;
                for (size_t i=0;i<work.size();++i) {
                    ++shared->chipProbes;
                    ChipJob job{opt.chip.jobNodes>0?opt.chip.jobNodes:-1};
                    const bool passed=dispatchChip(board,depth,thresholds[i],ply,0,previous,job,true,false,&work[i]);
                    if (!job.aborted) results[i]=passed;
                    else if (!shared->stop.load()) ++shared->chipAborts;
                    if (passed) lines[i]=std::move(pv[ply]);
                }
                machine->chips(logicalNode,work,[](size_t){return true;});
                if (shouldStop() || (!results[0] && !results[1])) return std::nullopt;
                for (size_t i=0;i<results.size();++i) {
                    if (!results[i]) continue;
                    if (*results[i]) {
                        lower=std::max(lower,lowerBound(thresholds[i]));
                        line=std::move(lines[i]);
                    } else upper=std::min(upper,upperBound(thresholds[i]));
                }
                if (lower>upper) return std::nullopt;
                continue;
            }
            const int threshold=lower+(span+1)/2;
            auto over=probe(threshold);
            if (!over) return std::nullopt;
            if (*over) lower=lowerBound(threshold);
            else upper=upperBound(threshold);
        }
        return finish(std::clamp(lower,alpha,beta));
    }

    std::optional<int> hostTableLookup(uint64_t key,int depth,int alpha,int beta,int ply) {
        const auto& entry=tt[key%tt.size()];
        if (entry.key!=key || entry.depth<0) return std::nullopt;
        ++shared->hostTrace.ttHits;
        if (entry.depth<depth) return std::nullopt;
        int value=entry.score;
        if (std::abs(value)>MATE_BAND) value+=value>0?-ply:ply;
        if (entry.bound!=EXACT && !(entry.bound==LOWER && value>=beta)
                               && !(entry.bound==UPPER && value<=alpha)) return std::nullopt;
        ++shared->hostTrace.ttCutoffs;
        if (entry.best && entry.bound!=UPPER) pv[ply].push_back(unpack(entry.best));
        return value;
    }

    void storeHostBound(uint64_t key,int depth,int value,int alpha,int beta,int ply,Move best) {
        auto& slot=tt[key%tt.size()];
        const int bound=value<=alpha?UPPER:value>=beta?LOWER:EXACT;
        if (slot.depth>=0 && slot.age==age && slot.depth>depth) return;
        if (slot.key==key && (slot.depth>depth || (slot.depth==depth && slot.bound==EXACT && bound!=EXACT))) return;
        int normalized=value;
        if (std::abs(value)>MATE_BAND) normalized+=value>0?ply:-ply;
        slot={key,normalized,int8_t(std::clamp(depth,0,127)),uint8_t(bound),best?pack(best):0,age};
        ++shared->hostTrace.ttStores;
    }

    int hostCompetitive(Board& board,const std::vector<Move>& moves,Move candidate,
                        int depth,int reference,int ply) {
        if (depth<(opt.hostExtensionProbes?5:6) || std::abs(reference)>MATE_BAND) return 0;
        const int offset=shiftEvaluation(reference,-opt.hostCompetitiveness);
        const int reduced=std::min(2,depth-host::ChipDepth);
        int members=0;
        auto qualifies=[&](Move move)->std::optional<bool> {
            const auto undo=board.make(move);
            ChipJob job{opt.chip.jobNodes>0?opt.chip.jobNodes:-1};
            ++shared->hostTrace.offsetCommands;
            const bool refuted=dispatchChip(board,reduced,1-offset,ply+1,0,move,job,false,true);
            board.unmake(move,undo);
            if (job.aborted || shared->stop.load(std::memory_order_relaxed)) {
                ++shared->hostTrace.inconclusiveOffsets;
                return std::nullopt;
            }
            return !refuted;
        };
        auto supported=qualifies(candidate);
        if (!supported || !*supported) return 0;
        members=1;
        for (Move move : moves) {
            if (move==candidate) continue;
            auto accepted=qualifies(move);
            if (!accepted) return 0;
            if (*accepted && ++members>3) return 0;
        }
        return members;
    }

    struct ParallelCredit { int competitive=0; std::optional<int> threat; };

    ParallelCredit parallelCredit(const Board& board,const std::vector<Move>& moves,Move candidate,
                                  int depth,int reference,int ply,sp::Split phase,bool testThreat) {
        ParallelCredit evidence;
        const bool full=phase==sp::Split::PrincipalEvidence;
        const bool testOffsets=depth>host::ChipDepth && std::abs(reference)<=MATE_BAND;
        if (!testOffsets && !testThreat) return evidence;

        // Offset and pass results use fixed thresholds independent of live alpha.
        const int offset=shiftEvaluation(reference,-opt.hostCompetitiveness);
        const int threat=shiftEvaluation(-staticEvaluation(board),160);
        const int reduced=std::clamp(depth-host::ChipDepth,1,2);
        std::vector<sp::Job> types;
        std::vector<Move> alternatives;
        if (testThreat) {
            types={sp::Job::MaterialThreat,sp::Job::MateThreat};
            ++shared->hostTrace.threatTests;
        }
        if (testOffsets) {
            for (Move move : moves) if (move!=candidate) alternatives.push_back(move);
            types.insert(types.end(),alternatives.size(),full?sp::Job::FullOffset:sp::Job::ReducedOffset);
        }
        const size_t firstOffset=testThreat?2:0;
        std::vector<bool> answers(types.size());
        const auto probe=[&](Searcher& worker,size_t i)->std::optional<bool> {
            Board child=board;
            ChipJob chipJob{opt.chip.jobNodes>0?opt.chip.jobNodes:-1};
            if (i<firstOffset) {
                child.side=-child.side;
                child.ep=-1;
                child.half=0;
                child.positionHistory.clear();
                child.recordPosition();
                chipJob.ignoreRepetition=true;
                ++shared->threatProbes;
                const int threshold=i==0?threat:MATE-MAX_PLY;
                const bool passes=worker.dispatchChip(child,1,threshold,ply,0,{},chipJob,false,true);
                return chipJob.aborted?std::nullopt:std::optional<bool>(passes);
            }
            const Move move=alternatives[i-firstOffset];
            child.make(move);
            ++shared->hostTrace.offsetCommands;
            if (full) {
                // Keep auxiliary software and chip work separate from the
                // principal search, including its TT and credit envelope.
                worker.auxiliarySearch=true;
                const int score=worker.historicalHostSearch(child,depth-1,-offset,1-offset,ply+1,move);
                worker.auxiliarySearch=false;
                if (worker.remoteStatus()!=sp::Status::Done) return std::nullopt;
                return score<=-offset;
            }
            const bool refuted=worker.dispatchChip(child,reduced,1-offset,ply+1,0,move,chipJob,false,true);
            return chipJob.aborted?std::nullopt:std::optional<bool>(!refuted);
        };

        int competitive=1;
        bool complete=true;
        machine->split(phase,types.size(),offset,[&](size_t i,int node,int) {
            auto& worker=prepareWorker(node,ply);
            const auto result=probe(worker,i);
            const auto status=worker.remoteStatus();
            if (status!=sp::Status::Done) return sp::TaskResult{status,0};
            if (!result) return sp::TaskResult{sp::Status::Inconclusive,0};
            answers[i]=*result;
            return sp::TaskResult{};
        },[&](size_t i,int,sp::TaskResult result) {
            if (result.status==sp::Status::Interrupted || shouldStop()) {
                complete=false;
                return sp::Decision{false,{}};
            }
            std::optional<bool> answer;
            if (result.status==sp::Status::Done) answer=answers[i];
            if (result.status==sp::Status::Redistribute) {
                // The worker's cap is separate from the command cap. Retry
                // locally with the same question and no worker visit limit.
                const auto saved=std::move(pv[ply]);
                answer=probe(*this,i);
                pv[ply]=saved;
            }
            if (i<firstOffset) {
                if (answer && *answer) evidence.threat=std::max(evidence.threat.value_or(0),i?4:2);
            } else {
                if (!answer) { ++shared->hostTrace.inconclusiveOffsets; complete=false; }
                else if (*answer) ++competitive;
            }
            // Pending evidence is only useful until the class is known. A
            // mixed batch must still deliver the independent threat results.
            return sp::Decision{testThreat || (complete && competitive<=3),{}};
        },&types);
        if (testOffsets && complete && competitive<=3) evidence.competitive=competitive;
        if (testThreat && !evidence.threat) evidence.threat=0;
        return evidence;
    }

    bool hostShortcut(const Board& b,int ply) {
        for (int i=ply-3;i>=std::max(0,ply-7) && ply-i<=b.half;i-=2) {
            const auto& row=hostPath[i];
            if (!row.valid || !row.followed) continue;
            Board before=row.board;
            std::vector<Move> moves;
            before.legal(moves);
            if (host::reversibleShortcut(before,b,moves,row.followed)) return true;
        }
        return false;
    }

    void recordHostAward(uint64_t key,const host::CreditSignals& signals,int previous,int generated) {
        if (!hostEnvelope.preserve(key,generated)) return;
        auto& trace=shared->hostTrace;
        trace.quartersAwarded+=uint64_t(generated-previous);
        if (signals.absolute) ++trace.absSingular;
        if (signals.competitive==1) ++trace.singular;
        if (signals.competitive==2) ++trace.binary;
        if (signals.competitive==3) ++trace.trinary;
        if (signals.threat) ++trace.threatAwards;
        if (signals.threat==4) ++trace.mateAwards;
        if (signals.influence) ++trace.influence;
        if (signals.checkEvasion || signals.passedPawn) ++trace.domain;
    }

    host::Credit childCredit(host::Credit credit,int award,bool absolute) {
        const auto next=credit.child(award,absolute && opt.absoluteReplies);
        const int added=next.theirs-credit.mine-award;
        if (added>0) {
            ++shared->hostTrace.absoluteTopups;
            shared->hostTrace.topupQuarters+=uint64_t(added);
        }
        return next;
    }

    int historicalHostSearch(Board& board,int depth,int alpha,int beta,int ply,Move previous,
                             host::Credit credit={},bool incomingForcing=false,bool resplit=false,
                             Expected expected=Expected::Principal) {
        auto& trace=shared->hostTrace;
        pv[ply].clear();
        chipOnly[ply]=false;
        if (shouldStop()) return 0;
        if (ply>=MAX_PLY-1) {
            countNode(shared->hostNodes,ply);
            if (!auxiliarySearch) {
                ++trace.software[ply];
                raiseMax(trace.mainCombined,ply);
            }
            return staticEvaluation(board);
        }
        const int alphaStart=alpha, cap=std::max(1,4*(hostIteration-host::ChipDepth));
        forcingPath[ply]=incomingForcing;
        hostPath[ply].valid=false;
        if (!resplit && !auxiliarySearch && opt.historicalExtensions && credit.theirs>host::Limit) {
            const int remaining=std::max(0,cap-ply-std::max(0,depth-host::ChipDepth));
            const auto before=credit;
            const int added=host::cash(credit.mine,credit.theirs,remaining);
            if (added) {
                ++trace.cashEvents;
                trace.quartersSpent+=uint64_t(before.mine-credit.mine+before.theirs-credit.theirs);
                shared->creditExtensionPlies+=uint64_t(added);
                depth+=added;
            } else ++trace.depthCaps;
        }
        const uint64_t position=board.hash();
        const uint64_t context=host::context(board);
        if (!auxiliarySearch && opt.endgames && opt.hostEndgameProbes) {
            const auto outcome=opt.endgames->probe(board);
            const auto threePiece=endgameValue(board,ply,false);
            if (threePiece || outcome!=EndgameBook::Outcome::Unknown) {
                const int repeated=repetitionDistance(board,board.repetitionHash(),ply);
                std::vector<Move> legal;
                board.legal(legal,true);
                int score;
                const bool terminal=legal.empty() || board.half>=100 || repeated;
                if (legal.empty() && board.inCheck(board.side)) score=-MATE+ply;
                else if (terminal) score=drawValue(board,repeated);
                else if (threePiece) score=*threePiece;
                else if (outcome==EndgameBook::Outcome::Draw) score=drawValue(board);
                else {
                    const int side=outcome==EndgameBook::Outcome::Win?1:-1;
                    score=score_words::theoretical(side,chip_eval::positionalScore(board,*chipImage));
                }
                if (terminal || depth<=0 || score<=alpha || score>=beta) {
                    countNode(shared->hostNodes,ply);
                    ++trace.software[ply];
                    raiseMax(shared->maxHostPly,ply);
                    raiseMax(trace.mainCombined,ply);
                    if (!terminal) {
                        ++shared->hostEndgameHits;
                        ++shared->endgameHits;
                    }
                    return score;
                }
            }
        }
        std::vector<Move> moves;
        if (opt.retainForced && opt.historicalExtensions && !resplit && !auxiliarySearch
            && depth==host::ChipDepth && ply+1<cap && hostIteration>host::ChipDepth) {
            board.legal(moves);
            if (moves.size()==1) ++trace.retained;
        }
        if (!resplit && moves.size()!=1 && (depth<=host::ChipDepth || ply>=cap)) {
            if (!auxiliarySearch) raiseMax(shared->maxHostPly,ply);
            if (!auxiliarySearch && depth>host::ChipDepth) ++trace.depthCaps;
            const int requested=std::clamp(depth,0,host::ChipDepth);
            // Only physically identical chip commands share a bound. Once
            // credit has cashed in, leftover credit has no effect on a chip job.
            const uint64_t command=host::mix((uint64_t(pack(previous))<<3)|uint64_t(requested));
            const uint64_t key=host::mix(position^context^command^0x8a2cbf8c39f50375ULL);
            if (!auxiliarySearch) if (auto cached=hostTableLookup(key,requested,alpha,beta,ply)) {
                chipOnly[ply]=true;
                return *cached;
            }
            const uint64_t before=localNodes;
            auto value=hostChipWindow(board,requested,alpha,beta,ply,previous);
            if (value) {
                chipOnly[ply]=true;
                if (auxiliarySearch) return *value;
                storeHostBound(key,requested,*value,alpha,beta,ply,pv[ply].empty()?Move{}:pv[ply][0]);
                const auto& stored=tt[key%tt.size()];
                if (logicalNode && localNodes-before>=1000 && workerResults.size()<32 && stored.key==key)
                    workerResults.push_back(stored);
                return *value;
            }
            if (shouldStop()) return 0;
            ++trace.resplits;
            // A stopped chip command provides no usable score.
            return historicalHostSearch(board,requested,alpha,beta,ply,previous,credit,incomingForcing,true,expected);
        }

        if (!auxiliarySearch) {
            ++trace.software[ply];
            raiseMax(trace.mainCombined,ply);
            raiseMax(shared->maxHostPly,ply);
        }
        countNode(shared->hostNodes,ply);
        if (shouldStop()) return 0;
        const bool check=board.inCheck(board.side);
        const int repetition=repetitionDistance(board,board.ep<0?position:board.repetitionHash(),ply);
        if (moves.empty()) board.legal(moves);
        if (moves.empty()) return check?-MATE+ply:drawValue(board);
        if (repetition || board.half>=100 || board.insufficientMaterial()) return drawValue(board,repetition);
        if (auto known=endgameValue(board,ply)) return *known;

        const bool recent=incomingForcing || (ply>1 && forcingPath[ply-1]);
        if (!auxiliarySearch && opt.hostNoProgress && !check && board.half<96 && beta==alpha+1
            && std::abs(alpha)<MATE_BAND && hostShortcut(board,ply)) {
            ++trace.noProgress;
            return alpha;
        }
        const uint64_t historyKey=host::mix(position^context^host::mix(uint64_t(incomingForcing)+2*uint64_t(recent)+1));
        const uint64_t coverage=hostEnvelope.generation;
        const uint64_t key=host::mix(historyKey^host::mix(uint64_t(credit.mine)+uint64_t(credit.theirs)*4096)
            ^host::mix(coverage)^(remoteGeneration?host::mix(remoteGeneration^0xe1a677c783421856ULL):0)^host::mix(uint64_t(cap-ply)*2+uint64_t(resplit)+0x7800));
        if (!auxiliarySearch) if (auto hit=hostTableLookup(key,depth,alpha,beta,ply)) return *hit;

        auto& order=hostOrder[position%hostOrder.size()];
        const Move hint=!auxiliarySearch && order.key==position?order.move:Move{};
        if (hint) ++trace.orderHits;
        auto priority=[&](Move move) {
            if (hint && hint==move) return 1000000;
            const int victim=capturedPiece(board,move);
            if (victim) return capturePriority(board,move,victim);
            return move.promo?90000+pieceValue(move.promo,opt.eval):0;
        };
        std::stable_sort(moves.begin(),moves.end(),[&](Move a,Move b) {
            const int left=priority(a), right=priority(b);
            if (left!=right) return left>right;
            return opt.reverseQuietOrder && !left && pack(a)>pack(b);
        });
        hostPath[ply]={board,{},true};
        legalPath[ply]=moves;
        int best=-INF;
        Move bestMove;
        std::optional<int> threat;
        std::vector<bool> refuted;
        const bool parallel=remote && !auxiliarySearch && machine->canSplit() && !resplit && moves.size()>2
            && hostIteration>machine->settings().warmup
            && ply<=machine->settings().splitPly;
        const bool historical=parallel && machine->settings().historicalSearch;
        const bool allFirst=historical && beta==alpha+1 && expected==Expected::All;
        const auto splitMoves=[&](size_t first,sp::Split kind,int expectation) {
            struct Scout { int score=0; std::vector<TTEntry> entries; };
            std::vector<Scout> scouts(moves.size()-first);
            refuted.resize(moves.size());
            machine->split(kind,scouts.size(),expectation,[&](size_t task,int node,int bound) {
                auto& worker=prepareWorker(node,ply);
                const Move candidate=moves[task+first];
                worker.hostPath[ply].followed=candidate;
                Board child=board;
                const bool passed=opt.historicalExtensions && host::pawnPassed(child,candidate);
                bool forcing=capturedPiece(child,candidate)||candidate.promo||passed;
                child.make(candidate);
                forcing|=child.inCheck(child.side);
                const uint64_t edge=host::mix(historyKey^host::mix(pack(candidate)+0xb70e));
                const int award=opt.historicalExtensions?hostEnvelope.get(edge):0;
                ++shared->dispatchJobs;
                scouts[task].score=-worker.historicalHostSearch(child,depth-1,-bound-1,-bound,
                    ply+1,candidate,credit.child(award),forcing,false,Expected::Cut);
                const auto status=worker.remoteStatus();
                if (status==sp::Status::Done) scouts[task].entries=std::move(worker.workerResults);
                return sp::TaskResult{status,scouts[task].entries.size()};
            },[&](size_t task,int,sp::TaskResult result) {
                if (result.status==sp::Status::Interrupted || shouldStop()) return sp::Decision{false,{}};
                if (result.status!=sp::Status::Done) return sp::Decision{};
                importWorkerEntries(scouts[task].entries);
                refuted[task+first]=scouts[task].score<=expectation;
                // The master verifies a challenger and applies extension credit.
                return sp::Decision{refuted[task+first],{}};
            });
        };
        if (allFirst) {
            splitMoves(0,sp::Split::All,alpha);
            if (std::all_of(refuted.begin(),refuted.end(),[](bool proved){return proved;})) return alpha;
        }
        for (size_t index=0;index<moves.size();++index) {
            const Move move=moves[index];
            if (shouldStop()) return 0;
            if (index==1 && parallel && !allFirst &&
                (historical || ply==std::min(machine->settings().splitPly,hostIteration-host::ChipDepth-1))) {
                const auto kind=beta>alphaStart+1?sp::Split::Principal:
                    historical || best>=alphaStart?sp::Split::Cut:sp::Split::All;
                splitMoves(1,kind,std::min(alpha,best));
            }
            if (!refuted.empty() && refuted[index]) continue;
            if (shouldStop()) return 0;
            const int victim=capturedPiece(board,move);
            const bool passed=opt.historicalExtensions && host::pawnPassed(board,move);
            bool influenced=false;
            if (opt.historicalExtensions && !resplit && incomingForcing && ply>=2 && hostPath[ply-2].valid) {
                const auto& before=hostPath[ply-2].board;
                const auto& former=legalPath[ply-2];
                influenced=before.sq[move.from]==board.sq[move.from] && !former.empty()
                    && std::find(former.begin(),former.end(),move)==former.end();
            }
            const uint64_t edge=host::mix(historyKey^host::mix(pack(move)+0xb70e));
            const int oldCredit=opt.historicalExtensions && !resplit?hostEnvelope.get(edge):0;
            if (oldCredit) { ++trace.envelopeHits; ++shared->envelopeHits; }
            hostPath[ply].followed=move;
            auto undo=board.make(move);
            const bool forcing=board.inCheck(board.side)||victim||move.promo||passed;
            const auto child=[&](int ceiling,int award) {
                const auto childType=ceiling>alpha+1?Expected::Principal:
                    !index && expected==Expected::Cut?Expected::All:Expected::Cut;
                return -historicalHostSearch(board,depth-1,-ceiling,-alpha,ply+1,move,
                                             childCredit(credit,award,moves.size()==1),forcing,false,childType);
            };
            if (bestMove) ++trace.scouts;
            int value=child(bestMove?alpha+1:beta,oldCredit);
            if (bestMove && value>alpha && value<beta) {
                ++trace.windowRechecks;
                value=child(beta,oldCredit);
            }
            const bool legalResult=!shared->stop.load(std::memory_order_relaxed) && !remoteStopped();
            if (legalResult && !resplit && !auxiliarySearch && opt.historicalExtensions && host::creditEligible(value,alpha,best)) {
                // Test alternative continuations at the parent and a pass
                // only as evidence for credit. Neither can cut this node off.
                auto candidateLine=pv[ply+1];
                auto incumbentLine=pv[ply];
                board.unmake(move,undo);
                host::CreditSignals signals;
                signals.absolute=moves.size()==1;
                if (!signals.absolute) {
                    const bool testThreat=!threat && recent && !check;
                    if (parallelEvidence(ply) && (beta>alphaStart+1 || value>=beta)) {
                        const auto phase=beta>alphaStart+1?sp::Split::PrincipalEvidence:
                            index?sp::Split::LateCut:sp::Split::FirstCut;
                        const auto evidence=parallelCredit(board,moves,move,depth,std::min(value,beta),
                                                           ply,phase,testThreat);
                        signals.competitive=evidence.competitive;
                        if (evidence.threat) threat=evidence.threat;
                    } else {
                        signals.competitive=hostCompetitive(board,moves,move,depth,std::min(value,beta),ply);
                        if (testThreat) {
                            ++trace.threatTests;
                            threat=nullThreatCredit(board,ply,opt.hostExtensionProbes);
                        }
                    }
                    signals.threat=threat.value_or(0);
                    signals.influence=influenced;
                    signals.checkEvasion=check;
                    signals.passedPawn=passed;
                }
                pv[ply]=std::move(incumbentLine);
                pv[ply+1]=std::move(candidateLine);
                undo=board.make(move);
                const int generated=signals.quarters(depth,opt.hostCreditPercent);
                if (!shared->stop.load(std::memory_order_relaxed) && !remoteStopped() && generated>oldCredit) {
                    recordHostAward(edge,signals,oldCredit,generated);
                    // Residual quarters cannot change a completed chip-only
                    // child until they buy another software ply.
                    auto with=credit.child(generated,signals.absolute && opt.absoluteReplies);
                    auto without=credit.child(oldCredit,signals.absolute && opt.absoluteReplies);
                    const int extra=std::max(0,cap-ply-1-std::max(0,depth-1-host::ChipDepth));
                    if (!chipOnly[ply+1] || host::cash(with.mine,with.theirs,extra)!=host::cash(without.mine,without.theirs,extra)) {
                        ++trace.creditRechecks;
                        ++shared->creditResearches;
                        value=child(beta,generated);
                    }
                }
            }
            board.unmake(move,undo);
            if (shared->stop.load(std::memory_order_relaxed) || remoteStopped()) return 0;
            if (value>best) {
                best=value;
                bestMove=move;
                setPv(ply,move);
            }
            alpha=std::max(alpha,value);
            if (alpha>=beta) {
                ++trace.cutoffs;
                if (move==moves.front()) ++trace.firstCutoffs;
                ++shared->cutoffs;
                break;
            }
        }
        if (!auxiliarySearch && bestMove) {
            order={position,bestMove};
            // A changed descendant envelope can invalidate the depth of an
            // earlier sibling. Retain its move hint, and recheck its bounds.
            if (coverage==hostEnvelope.generation) storeHostBound(key,depth,best,alphaStart,beta,ply,bestMove);
        }
        return best;
    }

    int historicalRootMove(const Board& root,Board& child,const std::vector<Move>& rootMoves,
                           Move move,int depth,int alpha,int beta,bool forcing,bool unrestricted) {
        hostPath[0]={root,move,true};
        const uint64_t edge=host::mix(host::context(root)^root.hash()^host::mix(pack(move)+0xb47202));
        const bool creditAllowed=unrestricted && opt.historicalExtensions && depth>host::ChipDepth;
        const int prior=creditAllowed?hostEnvelope.get(edge):0;
        if (prior) { ++shared->hostTrace.envelopeHits; ++shared->envelopeHits; }
        const auto searchChild=[&](int award) {
            return historicalHostSearch(child,depth-1,alpha,beta,1,move,childCredit({},award,rootMoves.size()==1),forcing,false,
                                        beta==alpha+1?Expected::Cut:Expected::Principal);
        };
        int value=searchChild(prior);
        if (!creditAllowed || shared->stop.load() || !host::creditEligible(-value,-beta,-beta)) return value;
        auto candidateLine=pv[1];
        Board position=root;
        host::CreditSignals signals;
        signals.absolute=rootMoves.size()==1;
        if (!signals.absolute) {
            if (parallelEvidence(0)) {
                const auto evidence=parallelCredit(position,rootMoves,move,depth,std::min(-value,-alpha),0,
                                                   sp::Split::PrincipalEvidence,false);
                signals.competitive=evidence.competitive;
            } else signals.competitive=hostCompetitive(position,rootMoves,move,depth,std::min(-value,-alpha),0);
            signals.checkEvasion=root.inCheck(root.side);
            signals.passedPawn=host::pawnPassed(root,move);
        }
        pv[1]=std::move(candidateLine);
        const int generated=signals.quarters(depth,opt.hostCreditPercent);
        if (shared->stop.load() || generated<=prior) return value;
        recordHostAward(edge,signals,prior,generated);
        // A root award can affect every later software node on the line.
        if (!chipOnly[1] || generated>host::Limit || (signals.absolute && opt.absoluteReplies)) {
            ++shared->hostTrace.creditRechecks;
            ++shared->creditResearches;
            value=searchChild(generated);
        }
        return value;
    }

    int search(Board& b, int depth, int alpha, int beta, int ply, int extBudget, Move previous,
               uint32_t excluded = 0, int myCredit = 0, int hisCredit = 0, bool incomingForcing = false) {
        raiseMax(shared->maxHostPly, ply);
        forcingPath[ply] = incomingForcing;
        if (ply >= MAX_PLY - 1) {
            pv[ply].clear();
            return staticEvaluation(b);
        }

        // Delayed extension credits are in quarter plies.
        if (opt.historicalExtensions) {
            const int add = cashExtensionCredit(myCredit, hisCredit);
            if (add) shared->creditExtensionPlies.fetch_add(add, std::memory_order_relaxed);
            depth += add;
        } else if (hisCredit >= 8) {
            const int add = std::min(2, (hisCredit - 8 + 3) / 4);
            depth += add;
            hisCredit -= add * 4;
            myCredit = std::max(0, myCredit - add * 4);
        }
        std::vector<Move> chipExtensions;
        bool chipSplit = false;
        if (depth <= 4 && !excluded) {
            chipExtensions = chipRootMoves(b, depth, ply, extBudget);
            if (shouldStop()) return 0;
            shared->chipRootExtensions.fetch_add(chipExtensions.size(), std::memory_order_relaxed);
            if (auto result = searchChip(b, depth, alpha, beta, ply, extBudget, previous, chipExtensions))
                return *result;
            // An aborted probe has no usable bound. Search another ply on the
            // host and dispatch the shallower child jobs through the usual path.
            chipSplit = true;
        }

        const uint64_t jobStart = localNodes;
        countNode(shared->hostNodes, ply);
        pv[ply].clear();
        if (shouldStop()) return 0;
        bool check = b.inCheck(b.side);
        if (chipSplit && check && extBudget > 0) {
            ++depth;
            --extBudget;
        }
        uint64_t positionKey = b.hash();
        const int repetition = repetitionDistance(b, b.ep < 0 ? positionKey : b.repetitionHash(), ply);
        if (b.half >= 100 || b.insufficientMaterial() || repetition || endgameEligible(b)) {
            std::vector<Move> legal;
            b.legal(legal, true);
            if (legal.empty()) return check ? -MATE + ply : drawValue(b);
            if (b.half >= 100 || b.insufficientMaterial() || repetition) return drawValue(b, repetition);
            if (auto known = endgameValue(b, ply)) {
                if (*known < 0 && b.half >= 7 && opt.historicalDraws) {
                    b.legal(legal);
                    auto claim = imminentRepetition(b, legal, *known + 1);
                    if (claim.move) {
                        pv[ply].push_back(claim.move);
                        shared->nearDraws.fetch_add(1, std::memory_order_relaxed);
                        return claim.value;
                    }
                }
                return *known;
            }
        }

        uint64_t key = positionKey ^ (uint64_t(myCredit & 31) << 48) ^ (uint64_t(hisCredit & 31) << 53);
        if (opt.eval.deepBlueRookFiles)
            key ^= (uint64_t(b.castled[0]) << 58) ^ (uint64_t(b.castled[1]) << 60);
        if (chipSplit) key ^= uint64_t(1) << 62;
        int origAlpha = alpha;
        TTEntry& entry = tt[key % tt.size()];
        uint32_t hashMove = 0;
        int ttValue = 0;
        bool haveTtValue = false;
        if (entry.key == key) {
            hashMove = entry.best;
            ttValue = entry.score;
            if (std::abs(ttValue) > MATE_BAND) ttValue += ttValue > 0 ? -ply : ply;
            haveTtValue = entry.depth >= depth && entry.bound != UPPER;
            if (!excluded && entry.depth >= depth) {
                if (entry.bound == EXACT) return ttValue;
                if (entry.bound == LOWER && ttValue >= beta) return ttValue;
                if (entry.bound == UPPER && ttValue <= alpha) return ttValue;
            }
        }

        std::vector<Move> moves;
        b.legal(moves);
        if (moves.empty()) return check ? -MATE + ply : drawValue(b);
        if (opt.historicalExtensions) legalPath[ply] = moves;
        auto scoreMove = [&](Move move) {
            int victim = capturedPiece(b, move);
            if (pack(move) == hashMove) return 10000000;
            if (victim) return capturePriority(b, move, victim);
            if (move.promo) return 90000 + pieceValue(move.promo, opt.eval);
            if (killers[ply][0] == pack(move)) return 80000;
            if (killers[ply][1] == pack(move)) return 79000;
            return history[move.from][move.to];
        };
        std::stable_sort(moves.begin(), moves.end(), [&](Move a, Move c) {
            return scoreMove(a) > scoreMove(c);
        });

        bool singular = false;
        if (!excluded && depth >= 6 && hashMove && haveTtValue && ttValue >= alpha - scoreCp(80)) {
            int threshold = ttValue - scoreCp(24 + depth * 2);
            int alternatives = search(b, depth / 2, threshold - 1, threshold, ply, 0,
                                      previous, hashMove, myCredit, hisCredit, incomingForcing);
            pv[ply].clear();
            if (shared->stop.load(std::memory_order_relaxed)) return 0;
            singular = alternatives < threshold;
        }

        const bool recentForcing = incomingForcing || (ply > 1 && forcingPath[ply - 1]);
        const int threatCredit = opt.historicalExtensions && !excluded && !chipSplit && depth >= 6 && !check && recentForcing
            ? nullThreatCredit(b, ply) : 0;
        pv[ply].clear();
        int best = -INF;
        Move bestMove{};
        for (Move move : moves) {
            if (pack(move) == excluded) continue;
            if (shouldStop()) return 0;
            int victim = capturedPiece(b, move);
            // Resplitting a chip job still models the chip's local rule.
            // Normal host extensions are decided by the delayed credit path.
            int extension = chipSplit || !opt.historicalExtensions
                ? recaptureExtension(move, previous, victim, check, extBudget) : 0;
            if (extBudget > 0 && std::find(chipExtensions.begin(), chipExtensions.end(), move) != chipExtensions.end())
                extension = 1;
            int childDepth = depth - 1 + extension;
            uint64_t creditKey = (key ^ (uint64_t(myCredit & 31) << 48) ^ (uint64_t(hisCredit & 31) << 53))
                ^ (uint64_t(pack(move)) * 0x9e3779b97f4a7c15ULL);
            auto& saved = creditTable[creditKey % creditTable.size()];
            int known = opt.historicalExtensions && !excluded && !chipSplit && saved.key == creditKey ? saved.credit : 0;
            if (known) shared->envelopeHits.fetch_add(1, std::memory_order_relaxed);
            auto undo = b.make(move);
            bool givesCheck = b.inCheck(b.side);
            auto searchChild = [&](int childBeta, int credit) {
                return -search(b, childDepth, -childBeta, -alpha, ply + 1,
                               extBudget - extension, move, 0, hisCredit, std::min(31, myCredit + credit),
                               givesCheck || victim || move.promo);
            };
            int value = searchChild(bestMove ? alpha + 1 : beta, known);
            if (bestMove && value > alpha && value < beta && !shared->stop.load(std::memory_order_relaxed))
                value = searchChild(beta, known);

            if (!excluded && !chipSplit && value > best && value > alpha && childDepth > 4
                && !shared->stop.load(std::memory_order_relaxed)) {
                int credit = threatCredit;
                if (moves.size() == 1) credit += opt.historicalExtensions ? 8 : 4;
                if (singular && pack(move) == hashMove) credit += 4;
                if (givesCheck) credit += 3;
                if (victim) credit += 2;
                if (move.promo) credit += 2;
                if (opt.historicalExtensions && incomingForcing && ply > 2 && !victim && !givesCheck) {
                    const auto& earlier = legalPath[ply - 2];
                    if (!earlier.empty() && std::find(earlier.begin(), earlier.end(), move) == earlier.end())
                        ++credit;
                }
                credit = std::min(8, (credit * std::min(depth, 8) + 4) / 8);
                if (credit > known) {
                    shared->creditResearches.fetch_add(1, std::memory_order_relaxed);
                    auto originalLine = pv[ply + 1];
                    if (opt.historicalExtensions) saved = {creditKey, credit};
                    int credited = searchChild(beta, credit);
                    if (opt.historicalExtensions || credited > value) value = credited;
                    else pv[ply + 1] = std::move(originalLine);
                }
            }

            b.unmake(move, undo);
            if (shared->stop.load(std::memory_order_relaxed)) return 0;
            if (value > best) {
                best = value;
                bestMove = move;
                setPv(ply, move);
            }
            if (value > alpha) alpha = value;
            if (alpha >= beta) {
                shared->cutoffs.fetch_add(1, std::memory_order_relaxed);
                if (!excluded && !victim) {
                    killers[ply][1] = killers[ply][0];
                    killers[ply][0] = pack(move);
                    history[move.from][move.to] = std::min(200000, history[move.from][move.to] + depth * depth * 4);
                }
                break;
            }
        }

        if (!excluded && bestMove) {
            int score = best;
            if (std::abs(score) > MATE_BAND) score += score > 0 ? ply : -ply;
            entry.key = key;
            entry.score = score;
            entry.depth = int8_t(std::min(depth, 127));
            entry.best = pack(bestMove);
            entry.age = age;
            entry.bound = best <= origAlpha ? UPPER : best >= beta ? LOWER : EXACT;
            if (exportWorkerResults && depth >= 5 && !chipSplit
                && localNodes - jobStart >= 1000 && workerResults.size() < 128)
                workerResults.push_back(entry);
        }
        return best;
    }
};


struct Engine {
    // A single confirmed continuation, never a store of historical positions.
    // Scores, TT bounds and credits belong to the old root evaluation image.
    struct Continuation {
        match::Position expected;
        int depth=0;
        std::vector<Move> line;
        std::vector<Searcher::HostOrder> order;

        bool matches(const match::Position& root) const {
            return expected.initial==root.initial && expected.moves==root.moves;
        }
        Move restore(Board board,Searcher& host,const std::vector<Move>& legal) const {
            host.hostOrder=order;
            const auto key=board.hash();
            const auto& hint=order[key%order.size()];
            Move first=line.empty() ? (hint.key==key?hint.move:Move{}) : line.front();
            if (!first || std::find(legal.begin(),legal.end(),first)==legal.end()) return {};
            // Replay the PV on a copy. The searcher checks all other hints
            // against the current legal list before ordering moves.
            for (Move move : line) {
                Move checked;
                if (!parseMove(board,moveUci(move),checked)) break;
                const auto hash=board.hash();
                host.hostOrder[hash%order.size()]={hash,checked};
                board.make(checked);
            }
            return first;
        }
    };
    std::optional<Continuation> memory;
    Options opt; Board pos; BookData book;bool bookLoaded=false;std::thread worker; Shared* active=nullptr; std::mutex stateMutex;
    Options customOptions;
    std::string profile="custom";
    EndgameBook endgameBook;
    bool endgameLoaded=false;
    std::mutex outputMutex;
    static constexpr const char* StartFen="rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
    match::Controller matchState;
    match::Position staged{StartFen,{}};
    std::optional<match::Position> abandoned;
    struct Observation { int white=-1, black=-1, normal=-1, hard=-1, credit=0; };
    Observation observation;
    struct BookSelection { bool enabled; std::string repertoire, extended, overrideFile; };
    std::optional<BookSelection> matchBooks;
    Engine(){pos.setFen(StartFen);}
    bool historicalMatch() const { return opt.matchController && opt.mode=="1997"; }
    bool openingHistory(const match::Position& root) const { return root.initial==StartFen; }
    void newGame(bool resetBoard=false) {
        stop();
        memory.reset();
        matchState.newGame();
        if (matchBooks) bookLoaded=false;
        matchBooks.reset();
        abandoned.reset();
        observation={};
        if (resetBoard) {
            pos.setFen(StartFen);
            staged={StartFen,{}};
        }
    }

    void resetMatchSettings() {
        stop();
        memory.reset();
        matchState={};
        if (matchBooks) bookLoaded=false;
        matchBooks.reset();
        abandoned.reset();
        observation={};
    }

    std::filesystem::path executableDir;
    std::string bundledFile(const std::string& filename) const {
        std::error_code ec;
        const auto file=executableDir/filename;
        return std::filesystem::is_regular_file(file,ec) ? file.string() : filename;
    }
    void selectProfile(const std::string& name) {
        // The dropdown offers Custom, Closest Parity and Most Faithful.
        // Pre-rename names stay accepted as aliases so saved GUI settings,
        // scripts and the research profiles keep working; "reconstructed
        // analysis" likewise remains selectable by name even though it is
        // no longer listed in the dropdown.
        std::string canonical = name;
        if (name=="compatibility") canonical="closest parity";
        if (name=="historical match") canonical="most faithful";
        if (canonical==profile) return;
        Options next;
        if (canonical=="custom") {
            next=customOptions;
        } else if (canonical=="most faithful" || canonical=="reconstructed analysis") {
            next.reconstructedHost=next.chipEvaluation=next.asicEmulator=true;
            next.diagnostics=true;
            if (canonical=="most faithful") {
                next.memory=Options::Memory::Resume;
                next.chip.extendPawnSixth=true;
                next.chip.extendMultipleOrPinnedHung=true;
                next.chip.extendConsecutiveHung=true;
                next.matchController=true;
                next.cluster.policy=sp::Policy::Deterministic;
                next.eval.historicalInteractions=next.twoPartScores=next.historicalEndgames=true;
            } else {
                next.mode="Deterministic";
                next.hashMB=4;
                next.ownBook=false;
            }
        } else if (canonical!="closest parity") {
            return;
        }
        if (canonical=="most faithful" || canonical=="closest parity") {
            next.bookFile=bundledFile("data/period-reviewed-repertoire.book");
            next.extendedBookFile=bundledFile("data/period-gm-extended.book");
            next.endgameFile=bundledFile(next.endgameFile);
        }
        resetMatchSettings();
        if (profile=="custom") customOptions=opt;
        next.offerPonder=opt.offerPonder;
        opt=std::move(next);
        profile=canonical;
        bookLoaded=endgameLoaded=false;
    }

    void commitPosition() {
        if (!historicalMatch()) return;
        stop();
        matchState.acceptRoot(staged,openingHistory(staged));
    }
    void matchStatus() {
        std::lock_guard<std::mutex> lock(stateMutex);
        const auto repeat=pos.positionHistory.empty()?0:
            std::count(pos.positionHistory.begin(),pos.positionHistory.end(),pos.positionHistory.back());
        std::lock_guard<std::mutex> output(outputMutex);
        std::cout<<"info string match_state game="<<matchState.game()<<" epoch="<<matchState.epoch()
                 <<" ply="<<matchState.ply()<<" staged_ply="<<staged.moves.size()
                 <<" confirmed="<<matchState.confirmed()<<" book="<<matchState.books()
                 <<" hits="<<matchState.ponderHits()<<" misses="<<matchState.ponderMisses()
                 <<" white_ms="<<matchState.balance(1)<<" black_ms="<<matchState.balance(-1)
                 <<" moves_to_control="<<match::movesRemaining(pos.full)
                 <<" repetitions="<<repeat<<" claim="<<(repeat>=3?"threefold":pos.half>=100?"fifty_move":"none")
                 <<" repertoire_locked="<<bool(matchBooks)<<" guess="<<matchState.guess()<<std::endl;
    }
    void matchClockInput(std::istream& in) {
        if (!historicalMatch()) return;
        Observation next;
        if (!(in>>next.white>>next.black) || next.white < -1 || next.black < -1) return;
        // Optional timing evidence is supplied for the upcoming search only.
        std::string rest;
        if (in>>rest) {
            std::istringstream value(rest);
            if (!(value>>next.normal) || !value.eof() || !(in>>next.hard>>next.credit)
                || next.normal<0 || next.hard<next.normal || next.credit<0) return;
        }
        observation=next;
    }
    ~Engine(){stop();}
    void evaluationDiagnostic(const std::string& command, std::istream& input) {
        stop();
        const Board root=pos;
        if (command=="evalconfig") {
            chip_eval::Image(root,opt.eval,opt.rootEvaluation).dump(std::cout);
            return;
        }
        Board leaf=root;
        std::string token;
        if (input>>token) {
            if (token!="moves") {
                std::cout << "info string eval_error expected moves" << std::endl;
                return;
            }
            while (input>>token) {
                Move move;
                if (!parseMove(leaf,token,move)) {
                    std::cout << "info string eval_error illegal move " << token << std::endl;
                    return;
                }
                leaf.make(move);
            }
        }
        if (command=="evallegacy") {
            const EvaluationImage image(root,opt.eval);
            const int score=displayCp(evaluate(leaf,opt.eval,RookFileTable(opt.eval),opt.rootEvaluation?&image:nullptr));
            std::cout << "info string eval_legacy total=" << score*leaf.side << " side_to_move=" << score << std::endl;
            return;
        }
        const chip_eval::Image image(root,opt.eval,opt.rootEvaluation);
        const chip_eval::Pieces pieces(leaf);
        chip_eval::full(leaf,image,pieces,chip_eval::fast(leaf,image,pieces)).dump(std::cout,leaf,image,pieces);
    }
    void stop() {
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            if (active) {
                std::lock_guard<std::mutex> clockLock(active->deadlineMutex);
                if (active->matchSession && active->pondering) abandoned=staged;
                active->stop.store(true);
                active->pondering = false;
                active->ponderChanged.notify_all();
            }
        }
        if (worker.joinable()) worker.join();
    }
    void invalidateBook(){if (!matchBooks) bookLoaded=false;}
    void ponderHit() {
        std::lock_guard<std::mutex> lock(stateMutex);
        if (!active) return;
        std::lock_guard<std::mutex> clockLock(active->deadlineMutex);
        if (!active->pondering) return;
        active->pondering = false;
        active->hitConfirmed=true;
        if (active->matchSession) {
            matchState.acceptRoot(staged,openingHistory(staged));
            matchState.prediction(true);
            if (observation.white>=0) active->whiteClock=observation.white;
            if (observation.black>=0) active->blackClock=observation.black;
            matchState.observe(active->whiteClock,active->blackClock);
            if (!active->explicitMoveTime && (observation.white>=0 || observation.black>=0)) {
                const auto target=match::allocate(matchState.balance(pos.side),pos.full,active->movesToGo,
                                                  opt.moveOverhead,opt.logClockReserve,opt.clockReservePercent);
                active->normalBudgetMs=target.normal;
                active->hardBudgetMs=target.hard;
                active->matchClock=target.normal>=0;
            }
            if (observation.normal>=0) {
                active->normalBudgetMs=observation.normal;
                active->hardBudgetMs=observation.hard;
                active->matchClock=true;
            }
            abandoned.reset();
        }
        if (active->normalBudgetMs >= 0) {
            const auto now=active->clockNow();
            const auto searched=std::chrono::duration_cast<std::chrono::milliseconds>(now-active->started).count();
            const int credit=active->matchClock
                ? int(std::min<int64_t>(active->matchSession && observation.normal>=0?observation.credit:searched,
                                        active->normalBudgetMs)) : 0;
            active->startClock(now,credit);
        }
        if (active->matchSession) observation={};
        active->ponderChanged.notify_all();
    }
    const BookData* bookData() {
        if (!(matchBooks?matchBooks->enabled:opt.ownBook)) return nullptr;
        if (!bookLoaded) {
            book = BookData{};
            book.load(matchBooks?matchBooks->repertoire:opt.bookFile, BookData::Role::Repertoire);
            book.load(matchBooks?matchBooks->extended:opt.extendedBookFile, BookData::Role::Extended);
            book.load(matchBooks?matchBooks->overrideFile:opt.bookOverrideFile, BookData::Role::Override);
            bookLoaded = true;
        }
        return &book;
    }
    const EndgameBook* endgameData() {
        if (!opt.historicalEndgames) return nullptr;
        if (!endgameLoaded) {
            endgameBook=EndgameBook{};
            endgameLoaded=true;
            endgameBook.load(opt.endgameFile);
        }
        if (opt.diagnostics)
            std::cout<<"info string endgame_pack records="<<endgameBook.size()<<std::endl;
        return endgameBook.size()?&endgameBook:nullptr;
    }
    BookData::Decision bookMove(Board& board) {
        const auto* db = bookData();
        if (!db) return {};
        auto direct = db->directMove(board);
        if (!direct.move.empty()) return direct;
        return {db->decisiveExtendedMove(board), "extended_auto"};
    }
    void setPosition(const std::string& line) {
        std::istringstream in(line);
        std::string token;
        in>>token;
        match::Position next;
        if (token=="startpos") next.initial=StartFen;
        else if (token=="fen") {
            for (int i=0;i<6;++i) {
                if (!(in>>token)) return;
                if (i) next.initial+=' ';
                next.initial+=token;
            }
        } else return;
        Board board;
        if (!board.setFen(next.initial)) return;
        next.firstMove=board.full;
        next.firstSide=board.side;
        if (in>>token) {
            if (token!="moves") return;
            while (in>>token) {
                Move move;
                if (!parseMove(board,token,move)) return;
                board.make(move);
                next.moves.push_back(moveUci(move));
            }
        }
        stop();
        std::lock_guard<std::mutex> lock(stateMutex);
        if (next.initial!=staged.initial || next.moves!=staged.moves) observation={};
        staged=std::move(next);
        pos=std::move(board);
    }

    std::string forecastReply(Board& reply) {
        const auto* db=bookData();
        if (!db) return {};
        const auto direct=db->directMove(reply);
        if (!direct.move.empty()) return direct.move;
        return db->decisiveExtendedMove(reply,true);
    }
    std::string bookGuess(Board root,Move move) {
        root.make(move);
        return forecastReply(root);
    }

    void go(const std::string& line) {
        stop();
        const Board root=pos;
        const auto rootPosition=staged;
        auto sh=std::make_shared<Shared>();
        Shared* s=sh.get();
        std::istringstream in(line);std::vector<std::string> args;std::string tok;while(in>>tok)args.push_back(tok);
        int movetime=-1,wtime=-1,btime=-1,winc=0,binc=0,movestogo=0,depth=0,mate=0;uint64_t nodes=0;bool ponder=false,infinite=false;std::vector<std::string> searchmoves;
        auto isGoWord=[](const std::string& x){return x=="movetime"||x=="wtime"||x=="btime"||x=="winc"||x=="binc"||x=="movestogo"||x=="depth"||x=="mate"||x=="nodes"||x=="infinite"||x=="ponder"||x=="searchmoves";};
        for(size_t i=0;i<args.size();++i){const auto& x=args[i];if(x=="movetime"&&i+1<args.size())movetime=std::stoi(args[++i]);else if(x=="wtime"&&i+1<args.size())wtime=std::stoi(args[++i]);else if(x=="btime"&&i+1<args.size())btime=std::stoi(args[++i]);else if(x=="winc"&&i+1<args.size())winc=std::stoi(args[++i]);else if(x=="binc"&&i+1<args.size())binc=std::stoi(args[++i]);else if(x=="movestogo"&&i+1<args.size())movestogo=std::stoi(args[++i]);else if(x=="depth"&&i+1<args.size())depth=std::stoi(args[++i]);else if(x=="mate"&&i+1<args.size())mate=std::stoi(args[++i]);else if(x=="nodes"&&i+1<args.size())nodes=std::stoull(args[++i]);else if(x=="infinite")infinite=true;else if(x=="ponder")ponder=true;else if(x=="searchmoves"){for(++i;i<args.size()&&!isGoWord(args[i]);++i)searchmoves.push_back(args[i]);if(i<args.size())--i;}}
        const bool playing=!infinite && searchmoves.empty();
        // A live GUI supplies its clock in real milliseconds. Those budgets
        // must be enforced on the wall clock: the cluster model clock
        // advances in simulated time, which runs far slower than real time
        // and would leave a GUI waiting minutes for a seconds-long budget.
        // Simulated time is reserved for searches whose budgets arrive
        // through the match-replay protocol (matchclock), never with a
        // wtime/btime/movetime field on the go command itself.
        const bool guiClock=movetime>=0 || wtime>=0 || btime>=0;
        const bool remember=playing && !mate && opt.memory!=Options::Memory::Off
            && (opt.reconstructedHost || opt.twoPartScores || opt.cluster.policy!=sp::Policy::Off
                || opt.historicalEndgames);
        // Only the UCI thread between joined searches or the active search
        // thread accesses memory. Speculative searches never consume it.
        if (remember && !ponder && memory && !memory->matches(rootPosition)) memory.reset();
        s->matchSession=historicalMatch() && playing && !mate;
        s->clockRate=s->matchSession?opt.matchClockRate:0;
        s->modelClock=s->matchSession && !s->clockRate && !guiClock && opt.cluster.policy!=sp::Policy::Off;
        Observation input;
        if (s->matchSession) {
            if (!matchBooks) matchBooks=BookSelection{opt.ownBook,opt.bookFile,opt.extendedBookFile,opt.bookOverrideFile};
            input=std::exchange(observation,{});
            if (wtime<0) wtime=input.white;
            if (btime<0) btime=input.black;
            if (!ponder) {
                matchState.acceptRoot(rootPosition,openingHistory(rootPosition));
                if (abandoned && abandoned->initial==rootPosition.initial &&
                    abandoned->moves.size()==rootPosition.moves.size() && !rootPosition.moves.empty() &&
                    std::equal(abandoned->moves.begin(),abandoned->moves.end()-1,rootPosition.moves.begin()) &&
                    abandoned->moves.back()!=rootPosition.moves.back()) matchState.prediction(false);
                abandoned.reset();
                matchState.observe(wtime,btime);
            }
        }
        int remain=root.side==1?wtime:btime;
        if (remain<0 && s->matchSession)
            remain=ponder?matchState.observeContinuation(rootPosition,root.side):matchState.balance(root.side);
        const int increment=root.side==1?winc:binc;
        s->pondering=ponder;
        s->whiteClock=wtime;
        s->blackClock=btime;
        s->movesToGo=movestogo;
        s->explicitMoveTime=movetime>=0;
        Board bookRoot=root;
        const auto decision=(playing && (!ponder || s->matchSession))?bookMove(bookRoot):BookData::Decision{};
        if (!decision.move.empty() && !ponder) {
            if (remember) memory.reset();
            Move move;
            std::string guess;
            if (s->matchSession && parseMove(bookRoot,decision.move,move)) {
                guess=opt.offerPonder?bookGuess(bookRoot,move):std::string{};
                matchState.save({decision.move,guess,0,true});
            }
            std::cout<<"info string opening book\n";
            if (opt.diagnostics)
                std::cout<<"info string book_decision source="<<decision.source<<" move="<<decision.move<<'\n';
            std::cout<<"bestmove "<<decision.move;
            if (!guess.empty()) std::cout<<" ponder "<<guess;
            std::cout<<std::endl;
            return;
        }
        s->nodeLimit = nodes;
        if (opt.mode == "Deterministic") {
            s->nodeLimit = nodes ? nodes : opt.detNodes;
        } else if (!infinite && (movetime>=0 || remain>=0 || (s->matchSession && input.normal>=0))) {
            s->matchClock = opt.mode == "1997" && movetime < 0;
            if (movetime >= 0) {
                s->normalBudgetMs = s->hardBudgetMs = std::max(1, movetime - opt.moveOverhead);
            } else if (s->matchSession) {
                const auto target=match::allocate(remain,root.full,movestogo,opt.moveOverhead,opt.logClockReserve,opt.clockReservePercent);
                s->normalBudgetMs=input.normal>=0?input.normal:target.normal;
                s->hardBudgetMs=input.hard>=0?input.hard:target.hard;
            } else {
                if (movestogo <= 0) movestogo = s->matchClock ? matchMovesRemaining(root.full) : 30;
                const int available = std::max(1, remain - opt.moveOverhead);
                const int reserve = s->matchClock
                    ? (opt.logClockReserve && root.full <= 60 ? matchReserveMs(remain, root.full) : remain / 10)
                    : 0;
                const int normal = (remain - reserve) / std::max(1, movestogo)
                    + increment * 3 / 4 - opt.moveOverhead;
                s->normalBudgetMs = std::clamp(normal, 1, available);
                s->hardBudgetMs = s->matchClock
                    ? std::clamp(remain / 3 - opt.moveOverhead, s->normalBudgetMs, available)
                    : s->normalBudgetMs;
            }
            if (!ponder && s->normalBudgetMs>=0) s->startClock(s->clockNow(),input.credit);
        }
        if (opt.throughput && opt.mode != "Deterministic") s->rateLimit = opt.throughput;
        int maxd = depth ? std::min(depth, MAX_PLY - 2) : opt.maxDepth;
        if (mate > 0) maxd = std::min(MAX_PLY - 2, mate * 2);
        if (!depth && !mate) {
            if (infinite || ponder || s->matchClock || opt.mode == "Deterministic") maxd = MAX_PLY - 2;
            else if (opt.mode == "1997") maxd = 10;
        }
        const BookData* searchBook=bookData();
        const EndgameBook* searchEndgames=endgameData();
        {std::lock_guard<std::mutex> lock(stateMutex); active=s;}
        worker=std::thread([this,root,rootPosition,s,maxd,sh,searchmoves,searchBook,searchEndgames,decision,ponder,remember](){
            if (!decision.move.empty()) {
                s->waitForPonderRelease();
                Board board=root;
                Move move;
                std::string guess;
                {
                    std::lock_guard<std::mutex> lock(stateMutex);
                    if (s->hitConfirmed && parseMove(board,decision.move,move)) {
                        if (remember) memory.reset();
                        guess=opt.offerPonder?bookGuess(board,move):std::string{};
                        matchState.save({decision.move,guess,0,true});
                    }
                    if (active==s) active=nullptr;
                }
                std::lock_guard<std::mutex> output(outputMutex);
                if (s->hitConfirmed) {
                    std::cout<<"info string opening book\n";
                    if (opt.diagnostics)
                        std::cout<<"info string book_decision source="<<decision.source<<" move="<<decision.move<<'\n';
                }
                std::cout<<"bestmove "<<decision.move;
                if (!guess.empty()) std::cout<<" ponder "<<guess;
                std::cout<<std::endl;
                return;
            }
            Board b=root;
            Options workerOpt=opt;
            workerOpt.endgames=searchEndgames;
            workerOpt.twoPartScores|=bool(searchEndgames);
            std::optional<sp::Machine> cluster;
            if (opt.cluster.policy!=sp::Policy::Off) cluster.emplace(opt.cluster);
            const int threadCount=cluster || opt.mode=="Deterministic"?1:std::max(1,opt.threads);
            workerOpt.hashMB=std::max(1,opt.hashMB/(cluster?sp::MatchNodes:threadCount));
            workerOpt.reconstructedHost|=bool(cluster) || workerOpt.twoPartScores;
            workerOpt.chipEvaluation|=workerOpt.twoPartScores || workerOpt.eval.historicalInteractions;
            workerOpt.asicEmulator|=workerOpt.reconstructedHost;
            std::optional<EvaluationImage> image;
            std::optional<chip_eval::Image> config;
            if (workerOpt.chipEvaluation || workerOpt.asicEmulator) config.emplace(root,workerOpt.eval,workerOpt.rootEvaluation);
            if (!workerOpt.chipEvaluation && workerOpt.rootEvaluation) image.emplace(root, workerOpt.eval);
            const auto* legacyImage=image?&*image:nullptr;
            const auto* chipImage=config?&*config:nullptr;
            Searcher se(workerOpt,s,legacyImage,chipImage);std::vector<std::unique_ptr<Searcher>> extra;for(int i=1;i<threadCount;++i)extra.emplace_back(new Searcher(workerOpt,s,legacyImage,chipImage));
            std::vector<std::unique_ptr<Searcher>> logical(cluster?cluster->nodeStats().size():0);
            if (cluster) {
                se.machine=&*cluster;
                se.remote=[&](int node)->Searcher& {
                    auto& worker=logical[node];
                    if (!worker) {
                        worker=std::make_unique<Searcher>(workerOpt,s,legacyImage,chipImage);
                        worker->machine=&*cluster;
                        worker->logicalNode=node;
                    }
                    return *worker;
                };
            }
            if ((image || config) && workerOpt.diagnostics) {
                std::lock_guard<std::mutex> output(outputMutex);
                std::cout << "info string eval_image phase=" << (config?config->rootPhase:image->rootPhase)
                          << " checksum=" << (config?config->checksum:image->checksum) << std::endl;
            }
            Move best{};std::vector<Move> bestPv;auto start=Clock::now();
            std::vector<Move> rootMoves;b.legal(rootMoves);if(!searchmoves.empty())rootMoves.erase(std::remove_if(rootMoves.begin(),rootMoves.end(),[&](Move m){return std::find(searchmoves.begin(),searchmoves.end(),moveUci(m))==searchmoves.end();}),rootMoves.end());
            if (rootMoves.empty()) {
                s->waitForPonderRelease();
                if (remember && (!ponder || s->hitConfirmed)) memory.reset();
                { std::lock_guard<std::mutex> output(outputMutex); std::cout<<"bestmove 0000"<<std::endl; }
                std::lock_guard<std::mutex> state(stateMutex);
                if (active==s) active=nullptr;
                return;
            }
            const uint64_t rootKey = root.hash();
            const uint64_t rootRepetition = b.repetitionHash();
            if (opt.diagnostics && searchBook) {
                std::lock_guard<std::mutex> output(outputMutex);
                for (Move move : rootMoves) {
                    const int bonus = searchBook->bonus(root, move);
                    if (bonus) std::cout << "info string book_offset move=" << moveUci(move)
                                         << " cp=" << bonus << std::endl;
                }
            }
            int previousScore = -INF;
            int firstIteration=workerOpt.reconstructedHost && maxd>=3?3:1;
            const bool useMemory=remember && workerOpt.reconstructedHost;
            std::optional<Continuation> completed;
            if (useMemory) {
                const bool hit=memory && memory->matches(rootPosition);
                const Move hint=hit?memory->restore(root,se,rootMoves):Move{};
                if (hint) {
                    // A legal fallback for an interrupted first iteration.
                    // Do not set best or previousScore before a fresh search.
                    const auto lead=std::find(rootMoves.begin(),rootMoves.end(),hint);
                    std::rotate(rootMoves.begin(),lead,lead+1);
                    if (workerOpt.memory==Options::Memory::Resume && maxd>=3)
                        firstIteration=std::clamp(memory->depth-3,3,maxd);
                    for (auto& other : extra) other->hostOrder=se.hostOrder;
                }
                if (workerOpt.diagnostics) {
                    std::lock_guard<std::mutex> output(outputMutex);
                    std::cout<<"info string search_memory hit="<<hit<<" prior_depth="<<(hit?memory->depth:0)
                             <<" first="<<firstIteration<<" hint="<<(hint?moveUci(hint):"-")
                             <<" ponder="<<ponder<<std::endl;
                }
            }
            for (int d = firstIteration; d <= maxd && !se.shouldStop(); ++d) {
                ++se.age;
                s->maxHostPly.store(0);
                s->iterationMaxPly.store(0);
                s->rootDropped.store(false);
                if (workerOpt.reconstructedHost) {
                    s->hostTrace.newIteration();
                    se.hostIteration=d;
                    for (auto& worker : extra) worker->hostIteration=d;
                    if (d>host::ChipDepth) {
                        ++s->hostTrace.software[0];
                        se.countNode(s->hostNodes,0);
                    }
                }
                int leaderChanges=0;
                std::stable_sort(rootMoves.begin(), rootMoves.end(), [&](Move a, Move c) {
                    return (a == best) > (c == best);
                });

                struct RootResult {
                    int score = -INF;
                    std::vector<Move> pv;
                };
                auto evaluateRoot = [&](Searcher& searcher, Move move, int rootAlpha, int rootBeta) {
                    Board child = root;
                    int bonus = searchBook ? scoreCp(searchBook->bonus(root, move)) : 0;
                    bool forcing = Searcher::capturedPiece(child, move) || move.promo;
                    child.make(move);
                    forcing |= child.inCheck(child.side);
                    searcher.path[0] = rootRepetition;
                    searcher.forcingPath[0] = false;
                    searcher.legalPath[0] = rootMoves;
                    // Keep mate distances and infinite search bounds in their own score ranges.
                    const auto shift = [&](int score,int offset) {
                        if (std::abs(score)>MATE_BAND) return score;
                        if (workerOpt.twoPartScores) return score_words::shift(score,displayCp(offset));
                        return std::clamp(score+offset,-MATE_BAND,MATE_BAND);
                    };
                    const int childAlpha = shift(-rootBeta, bonus);
                    const int childBeta = shift(-rootAlpha, bonus);
                    const int lo=childAlpha<childBeta?childAlpha:-INF, hi=childAlpha<childBeta?childBeta:INF;
                    const int value=workerOpt.reconstructedHost
                        ? -searcher.historicalRootMove(root,child,rootMoves,move,d,lo,hi,forcing,searchmoves.empty())
                        : -searcher.search(child,d-1,lo,hi,1,8,move,0,0,0,forcing);
                    RootResult result;
                    if (!s->stop.load() && !searcher.remoteStopped()) {
                        result.score = shift(value, bonus);
                        result.pv.push_back(move);
                        result.pv.insert(result.pv.end(), searcher.pv[1].begin(), searcher.pv[1].end());
                    }
                    return result;
                };

                const auto shifted=[&](int value,int offset) {
                    return workerOpt.twoPartScores?score_words::shift(value,displayCp(offset)):value+offset;
                };
                auto research = [&](Searcher& searcher, Move move, int low, int high) {
                    s->rootResearches.fetch_add(1);
                    auto result = evaluateRoot(searcher, move, low, high);
                    if (!result.pv.empty() && result.score > shifted(previousScore,-PANIC_SCORE_DROP))
                        s->rootDropped.store(false);
                    s->rootResearches.fetch_sub(1);
                    return result;
                };

                const bool aspiration=workerOpt.reconstructedHost && best
                    && std::abs(previousScore)<MATE_BAND-PANIC_SCORE_DROP;
                const int floor = (s->matchClock && best) || aspiration ? shifted(previousScore,-PANIC_SCORE_DROP) : -INF;
                const int ceiling=aspiration?shifted(previousScore,PANIC_SCORE_DROP):INF;
                const int aspirationFloor=floor<ceiling?floor:-INF;
                const int aspirationCeiling=floor<ceiling?ceiling:INF;
                if (floor > -INF) s->rootResearches.fetch_add(1);
                RootResult leader = evaluateRoot(se,rootMoves[0],aspirationFloor,aspirationCeiling);
                if (floor > -INF) s->rootResearches.fetch_sub(1);
                if (leader.pv.empty()) break;
                if (aspirationFloor > -INF && leader.score <= aspirationFloor) {
                    if (workerOpt.reconstructedHost) ++s->hostTrace.rootLow;
                    s->rootDropped.store(true);
                    leader = research(se, rootMoves[0], -INF, INF);
                    if (leader.pv.empty()) break;
                } else if (aspiration && leader.score>=aspirationCeiling) {
                    ++s->hostTrace.rootHigh;
                    leader=research(se,rootMoves[0],aspirationFloor,INF);
                    if (leader.pv.empty()) break;
                } else if (aspiration && leader.score<previousScore) {
                    ++s->hostTrace.rootNearLow;
                }

                // The master handles warm-up iterations. Later iterations
                // dispatch independent root jobs after the first PV move.
                const bool useWorkers = threadCount > 1 && (opt.mode != "1997" || d > 5);
                auto alternative = [&](Searcher& searcher, Move move, int alpha,
                                       const std::atomic<int>* liveAlpha = nullptr) {
                    auto result = evaluateRoot(searcher, move, alpha, alpha + 1);
                    if (!result.pv.empty() && result.score > alpha) {
                        if (workerOpt.reconstructedHost) ++s->hostTrace.rootHigh;
                        const int floor = liveAlpha ? liveAlpha->load(std::memory_order_relaxed) : alpha;
                        result = research(searcher, move, floor, INF);
                        if (result.score > floor) return result;
                    }
                    return RootResult{};
                };
                if (cluster && cluster->canSplit() && d>cluster->settings().warmup && rootMoves.size()>1) {
                    struct Reply { RootResult result; std::vector<TTEntry> entries; };
                    std::vector<Reply> replies(rootMoves.size()-1);
                    std::vector<size_t> retry;
                    cluster->split(sp::Split::Root,replies.size(),leader.score,[&](size_t i,int node,int bound) {
                        auto& worker=se.remote(node);
                        worker.beginRemote(se);
                        ++s->dispatchJobs;
                        replies[i].result=alternative(worker,rootMoves[i+1],bound);
                        const auto status=worker.remoteStatus();
                        if (status==sp::Status::Done) replies[i].entries=std::move(worker.workerResults);
                        return sp::TaskResult{status,replies[i].entries.size()};
                    },[&](size_t i,int,sp::TaskResult result) {
                        if (result.status==sp::Status::Interrupted || se.shouldStop()) return sp::Decision{false,{}};
                        if (result.status==sp::Status::Redistribute) {
                            retry.push_back(i+1);
                            return sp::Decision{};
                        }
                        auto& reply=replies[i];
                        se.importWorkerEntries(reply.entries);
                        if (reply.result.score<=leader.score) return sp::Decision{};
                        leader=std::move(reply.result);
                        ++leaderChanges;
                        ++s->dispatchBoundRaises;
                        return sp::Decision{true,leader.score};
                    });
                    for (auto i : retry) {
                        if (se.shouldStop()) break;
                        auto result=alternative(se,rootMoves[i],leader.score);
                        if (result.score>leader.score) { leader=std::move(result); ++leaderChanges; }
                    }
                } else if (!useWorkers) {
                    for (size_t i = 1; i < rootMoves.size() && !se.shouldStop(); ++i) {
                        auto result = alternative(se, rootMoves[i], leader.score);
                        if (result.score > leader.score) { leader = std::move(result); ++leaderChanges; }
                    }
                } else {
                    std::vector<RootResult> results(rootMoves.size());
                    std::atomic<size_t> next{1};
                    const int alpha = leader.score;
                    std::atomic<int> liveAlpha{alpha};
                    const bool publishBounds = opt.mode == "1997";
                    auto run = [&](Searcher& searcher) {
                        while (!searcher.shouldStop()) {
                            size_t i = next.fetch_add(1);
                            if (i >= rootMoves.size()) break;
                            s->dispatchJobs.fetch_add(1, std::memory_order_relaxed);
                            const int floor = publishBounds ? liveAlpha.load(std::memory_order_relaxed) : alpha;
                            auto result = alternative(searcher, rootMoves[i], floor,
                                                      publishBounds ? &liveAlpha : nullptr);
                            if (publishBounds && !result.pv.empty()) {
                                int observed = liveAlpha.load(std::memory_order_relaxed);
                                while (result.score > observed) {
                                    if (liveAlpha.compare_exchange_weak(observed, result.score,
                                                                        std::memory_order_relaxed)) {
                                        s->dispatchBoundRaises.fetch_add(1, std::memory_order_relaxed);
                                        break;
                                    }
                                }
                            }
                            results[i] = std::move(result);
                        }
                    };
                    std::vector<std::thread> tasks;
                    for (auto& other : extra) {
                        ++other->age;
                        other->exportWorkerResults = opt.mode == "1997";
                        other->workerResults.clear();
                        tasks.emplace_back(run, std::ref(*other));
                    }
                    run(se);
                    for (auto& task : tasks) task.join();
                    for (const auto& other : extra) se.importWorkerResults(*other);
                    for (auto& result : results)
                        if (result.score > leader.score) { leader = std::move(result); ++leaderChanges; }
                }

                if (s->stop.load()) {
                    // A confirmed candidate from the active iteration can be
                    // played when the match clock expires.
                    if (s->matchClock && s->timedOut.load()) {
                        best = leader.pv[0];
                        bestPv = std::move(leader.pv);
                    }
                    break;
                }
                int sharedPrefix=0;
                auto former=bestPv.begin(), nextPv=leader.pv.begin();
                while (former!=bestPv.end() && nextPv!=leader.pv.end() && *former++==*nextPv++) ++sharedPrefix;
                best = leader.pv[0];
                bestPv = std::move(leader.pv);
                previousScore = leader.score;
                if (useMemory) {
                    completed.reset();
                    if (bestPv.size()>=2) {
                        completed.emplace();
                        completed->expected=rootPosition;
                        completed->expected.moves.push_back(moveUci(bestPv[0]));
                        completed->expected.moves.push_back(moveUci(bestPv[1]));
                        completed->line.assign(bestPv.begin()+2,bestPv.end());
                        completed->order=se.hostOrder;
                        completed->depth=d;
                    }
                }
                uint64_t n = s->nodes.load();
                auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count();
                uint64_t nps = ms > 0 ? n * 1000 / uint64_t(ms) : 0;
                int score = leader.score;
                std::unique_lock<std::mutex> output(outputMutex);
                std::cout << "info depth " << d << " seldepth " << s->maxPly.load() << " score ";
                if (std::abs(score) > MATE_BAND)
                    std::cout << "mate " << (score > 0 ? (MATE-score+1)/2 : -(MATE+score+1)/2);
                else {
                    int cp=workerOpt.twoPartScores?score_words::words(score).primary:displayCp(score);
                    if (workerOpt.twoPartScores && std::abs(cp)==score_words::TheoreticalWord)
                        cp=(cp>0?1:-1)*score_words::UciTheoreticalCp;
                    std::cout<<"cp "<<cp;
                }
                std::cout << " nodes " << n << " nps " << nps << " time " << ms
                          << " tbhits " << s->endgameHits.load()
                          << " hashfull " << std::min<uint64_t>(1000,n*1000/se.tt.size()) << " pv";
                for (Move move : bestPv) std::cout << ' ' << moveUci(move);
                std::cout << std::endl;
                if (opt.diagnostics && workerOpt.twoPartScores) {
                    const auto pair=score_words::words(score);
                    std::cout<<"info string score_words depth="<<d<<" primary="<<pair.primary
                             <<" secondary="<<pair.secondary<<'\n';
                }
                if (opt.diagnostics && searchEndgames)
                    std::cout<<"info string endgame_knowledge depth="<<d<<" host_cutoffs="<<s->hostEndgameHits.load()
                             <<" chip_draws="<<s->fortressDraws.load()<<'\n';
                if (opt.diagnostics)
                    std::cout << "info string trace depth=" << d << " host_search_nodes=" << s->hostNodes.load()
                              << " chip_tail_search_nodes=" << s->chipNodes.load() << " chip_probes=" << s->chipProbes.load()
                              << " max_host_ply=" << s->maxHostPly.load() << " max_combined_ply=" << s->iterationMaxPly.load()
                              << " chip_tail_qnodes=" << s->chipQnodes.load() << " chip_mating_checks=" << s->chipMatingChecks.load()
                              << " chip_singular_checks=" << s->chipSingularChecks.load() << " cutoffs=" << s->cutoffs.load()
                              << " chip_aborts=" << s->chipAborts.load() << " chip_offset_probes=" << s->chipOffsetProbes.load()
                              << " chip_root_extensions=" << s->chipRootExtensions.load()
                              << " chip_pawn_extensions=" << s->chipPawnExtensions.load()
                              << " chip_capture_mode=" << s->chipCaptureMode.load()
                              << " chip_hung_extensions=" << s->chipHungExtensions.load()
                              << " threat_probes=" << s->threatProbes.load() << " envelope_hits=" << s->envelopeHits.load()
                              << " credit_extension_plies=" << s->creditExtensionPlies.load()
                              << " credit_researches=" << s->creditResearches.load()
                              << " worker_tt_imports=" << s->workerTtImports.load()
                              << " dispatch_jobs=" << s->dispatchJobs.load()
                              << " dispatch_bound_raises=" << s->dispatchBoundRaises.load()
                              << " near_draws=" << s->nearDraws.load() << " endgame_hits=" << s->endgameHits.load()
                              << " hash=" << std::hex << rootKey << std::dec << std::endl;
                if (workerOpt.diagnostics && workerOpt.reconstructedHost) {
                    const auto& t=s->hostTrace;
                    std::cout << "info string host_trace depth=" << d << " nominal_host=" << std::max(0,d-host::ChipDepth)
                              << " main_combined=" << t.mainCombined.load() << " tt_hits=" << t.ttHits.load()
                              << " tt_cutoffs=" << t.ttCutoffs.load() << " tt_stores=" << t.ttStores.load()
                              << " order_hits=" << t.orderHits.load() << " envelope=" << t.envelopeHits.load()
                              << " cash_events=" << t.cashEvents.load() << " quarters_spent=" << t.quartersSpent.load()
                              << " quarters_awarded=" << t.quartersAwarded.load() << " credit_rechecks=" << t.creditRechecks.load()
                              << " forced_retained=" << t.retained.load() << " absolute_topups=" << t.absoluteTopups.load()
                              << " topup_quarters=" << t.topupQuarters.load()
                              << " absolute=" << t.absSingular.load() << " singular=" << t.singular.load()
                              << " binary=" << t.binary.load() << " trinary=" << t.trinary.load()
                              << " offset_commands=" << t.offsetCommands.load() << " threat_tests=" << t.threatTests.load()
                              << " auxiliary_visits=" << t.auxiliaryVisits.load()
                              << " inconclusive_offsets=" << t.inconclusiveOffsets.load()
                              << " threat_awards=" << t.threatAwards.load() << " mate_awards=" << t.mateAwards.load()
                              << " influence=" << t.influence.load() << " domain=" << t.domain.load()
                              << " cutoffs=" << t.cutoffs.load() << " first_cutoffs=" << t.firstCutoffs.load()
                              << " scouts=" << t.scouts.load() << " window_rechecks=" << t.windowRechecks.load()
                              << " no_progress=" << t.noProgress.load() << " chip_no_progress=" << s->asicNoProgress.load()
                              << " resplits=" << t.resplits.load()
                              << " depth_caps=" << t.depthCaps.load() << " root_high=" << t.rootHigh.load()
                              << " root_low=" << t.rootLow.load() << " root_near_low=" << t.rootNearLow.load()
                              << " leader_changes=" << leaderChanges << " previous_pv_prefix=" << sharedPrefix << '\n';
                    auto histogram=[&](const char* label,const auto& values) {
                        std::cout << ' ' << label << '=';
                        bool any=false;
                        for (int ply=0;ply<MAX_PLY;++ply) if (auto count=values[ply].load()) {
                            std::cout << (any?",":"") << ply << ':' << count;
                            any=true;
                        }
                        if (!any) std::cout << '-';
                    };
                    std::cout << "info string host_hist depth=" << d;
                    histogram("software",t.software);
                    histogram("boundary",t.boundary);
                    std::cout << std::endl;
                }
                if (cluster && opt.diagnostics) cluster->report(std::cout,d,false);
                output.unlock();
                if (cluster && s->modelClock) s->clusterMilliseconds.store(cluster->now()/1000000);
                if (s->checkClock(true) || (std::abs(score) > MATE_BAND && MATE-std::abs(score) <= d))
                    break;
            }
            std::unique_lock<std::mutex> output(outputMutex);
            if (cluster) cluster->report(std::cout,-1,opt.clusterDetail);
            if (config && workerOpt.diagnostics)
                std::cout << "info string chip_eval fast_tests=" << s->fastEvaluations.load()
                          << " slow_tests=" << s->slowEvaluations.load()
                          << " fast_window_cp=" << workerOpt.chipFastWindow << std::endl;
            if (workerOpt.asicEmulator && workerOpt.diagnostics)
                std::cout << "info string asic commands=" << s->asicCommands.load()
                          << " fast_decisions=" << s->asicFastDecisions.load()
                          << " exact_repeats=" << s->asicExactRepeats.load()
                          << " attack_modes=" << s->asicAttackModes.load()
                          << " no_progress=" << s->asicNoProgress.load() << std::endl;
            output.unlock();
            s->waitForPonderRelease();
            if (!best) best = rootMoves.front();
            if (useMemory && (!ponder || s->hitConfirmed)) {
                // A clock timeout may have substituted a different partial PV.
                if (completed && (bestPv.size()<2 ||
                    completed->expected.moves[rootPosition.moves.size()]!=moveUci(best) ||
                    completed->expected.moves.back()!=moveUci(bestPv[1]))) completed.reset();
                memory=std::move(completed);
            }
            std::string guess;
            if (opt.offerPonder && bestPv.size()>1 && bestPv.front()==best) guess=moveUci(bestPv[1]);
            if (s->matchSession && (!ponder || s->hitConfirmed)) {
                if (opt.offerPonder) {
                    Board reply=root;
                    reply.make(best);
                    Move predicted;
                    if (guess.empty() || !parseMove(reply,guess,predicted)) guess=forecastReply(reply);
                }
                std::lock_guard<std::mutex> lock(stateMutex);
                matchState.save({moveUci(best),guess,s->chargedMs(),false});
            }
            output.lock();
            if (opt.diagnostics && s->normalBudgetMs >= 0)
                std::cout << "info string clock normal_ms=" << s->normalBudgetMs
                          << " hard_ms=" << s->hardBudgetMs << " panic=" << s->panicUsed.load()
                          << " timeout=" << s->timedOut.load()
                          << " ponder_credit_ms=" << s->ponderCreditMs << std::endl;
            if (s->matchSession && opt.diagnostics)
                std::cout<<"info string match_search move="<<root.full<<" charged_ms="<<s->chargedMs()
                         <<" clock_source="<<(s->clockRate?"visits":s->modelClock?"cluster":"wall")
                         <<" stop="<<s->clockStop<<" ponder="<<(ponder?(s->hitConfirmed?"hit":"stopped"):"none")
                         <<" history="<<rootPosition.moves.size()<<std::endl;
            std::cout << "bestmove " << moveUci(best);
            if (!guess.empty()) std::cout<<" ponder "<<guess;
            std::cout << std::endl;
            output.unlock();
            {std::lock_guard<std::mutex>g(stateMutex);if(active==s)active=nullptr;}
        });
    }
};

static uint64_t perft(Board& b,int d){if(!d)return 1;std::vector<Move> ms;b.legal(ms);uint64_t n=0;for(Move m:ms){auto u=b.make(m);n+=perft(b,d-1);b.unmake(m,u);}return n;}
static bool perftSuite(){struct Case{const char*fen;int d;uint64_t expected;};const Case c[]={
 {"rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",3,8902},
 {"r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",2,2039},
 {"8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",3,2812},
 {"r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1",2,264}};
 for(auto&x:c){Board b;if(!b.setFen(x.fen)||uint64_t(perft(b,x.d))!=x.expected){std::cerr<<"perft failed expected "<<x.expected<<" got "<<perft(b,x.d)<<"\n";return false;}}return true;}

static bool searchSuite() {
    Options options;
    options.hashMB = 1;
    options.threePieceEndgames = false;
    options.historicalDraws = false;
    Shared shared;
    Searcher searcher(options, &shared);
    Board board;
    if (!board.setFen("7k/5K2/6Q1/8/8/8/8/8 w - - 0 1")) return false;
    const int mateInOne = MATE - 1;
    if (!searcher.chipAtLeast(board, 1, mateInOne, 0, 0, {}, {})
        || searcher.chipAtLeast(board, 1, mateInOne + 1, 0, 0, {}, {})
        || searcher.searchChip(board, 1, -INF, INF, 0, 0, {}) != mateInOne
        || searcher.pv[0].empty()) {
        std::cerr << "chip probe failed to recover a mate-in-one score and PV\n";
        return false;
    }
    auto mate = board.make(searcher.pv[0][0]);
    std::vector<Move> replies;
    board.legal(replies);
    bool checkmate = replies.empty() && board.inCheck(board.side);
    board.unmake(searcher.pv[0][0], mate);
    if (!checkmate) return false;
    const ChipCheckBudget whiteMatingCheck{{1, 0}, {0, 0}};
    const ChipCheckBudget blackMatingCheck{{0, 1}, {0, 0}};
    if (!searcher.chipAtLeast(board, 0, mateInOne, 0, 0, {}, whiteMatingCheck)
        || searcher.chipAtLeast(board, 0, mateInOne, 0, 0, {}, blackMatingCheck)
        || shared.chipMatingChecks.load() == 0) {
        std::cerr << "chip quiescence did not apply the quiet mating check budget by color\n";
        return false;
    }

    if (!board.setFen("7k/6R1/5K2/8/8/8/8/8 w - - 0 1")) return false;
    Move rookContact;
    if (!parseMove(board, "g7h7", rookContact)) return false;
    auto undo = board.make(rookContact);
    if (!board.inCheck(board.side)
        || Searcher::chipCheckKind(board, rookContact, false, true) != Searcher::SingularCheck
        || Searcher::chipCheckKind(board, rookContact, false, false)) {
        std::cerr << "chip quiescence did not classify a rook contact check\n";
        return false;
    }
    board.unmake(rookContact, undo);

    if (!board.setFen("7k/8/8/3r4/2P1r3/3Q4/8/6K1 w - - 0 1")) return false;
    Move queenEarly, queenLate, pawnLate;
    if (!parseMove(board, "d3e4", queenEarly) || !parseMove(board, "d3d5", queenLate)
        || !parseMove(board, "c4d5", pawnLate)
        || !(Searcher::chipPriority(board, queenEarly) > Searcher::chipPriority(board, pawnLate))
        || !(Searcher::chipPriority(board, pawnLate) > Searcher::chipPriority(board, queenLate))) {
        std::cerr << "chip arbitration did not select the victim square before the cheapest attacker\n";
        return false;
    }
    if (!board.setFen("7k/8/8/8/8/8/4P3/1N4K1 w - - 0 1")) return false;
    Move central, edge;
    if (!parseMove(board, "e2e4", central) || !parseMove(board, "b1a3", edge)
        || !(Searcher::chipPriority(board, central) > Searcher::chipPriority(board, edge))) {
        std::cerr << "chip arbitration did not order noncaptures by centrality\n";
        return false;
    }

    EvalParams weights;
    EvalParams noOutposts = weights;
    noOutposts.outpost = 0;
    const RookFileTable rookFiles(weights);
    Board fullRoot, sparseRoot;
    fullRoot.setFen(BookData::startFen());
    if (!sparseRoot.setFen("7k/8/8/3N4/8/8/8/K7 w - - 0 1")) return false;
    const EvaluationImage fullImage(fullRoot, weights), sparseImage(sparseRoot, weights);
    if (fullImage.rootPhase != 24 || sparseImage.rootPhase != 1
        || fullImage.checksum == sparseImage.checksum
        || evaluate(sparseRoot, weights, rookFiles, &fullImage) != evaluate(sparseRoot, weights, rookFiles)
        || evaluate(sparseRoot, weights, rookFiles, &sparseImage) >= evaluate(sparseRoot, weights, rookFiles)) {
        std::cerr << "piece placement did not use the original root image\n";
        return false;
    }
    for (const char* fen : {"7k/8/2p5/3N4/8/8/8/K7 w - - 0 1",
                            "k7/8/8/8/3n4/2P5/8/7K b - - 0 1"}) {
        if (!board.setFen(fen) || evaluate(board, weights, rookFiles) != evaluate(board, noOutposts, rookFiles)) {
            std::cerr << "a knight under an enemy pawn attack received an outpost bonus\n";
            return false;
        }
    }
    EvalParams noMajority = weights;
    noMajority.pawnMajority = 0;
    if (!board.setFen("7k/pp6/8/8/8/8/PP3P2/K7 w - - 0 1")
        || evaluate(board, weights, rookFiles) - evaluate(board, noMajority, rookFiles)
            != scoreCp(weights.pawnMajority)
        || !board.setFen("7k/pp6/8/8/8/8/PPP2P2/K7 w - - 0 1")
        || evaluate(board, weights, rookFiles) - evaluate(board, noMajority, rookFiles)
            != scoreCp(2 * weights.pawnMajority)
        || !board.setFen("7k/pp6/2p5/8/8/8/PP3P2/K7 w - - 0 1")
        || evaluate(board, weights, rookFiles) != evaluate(board, noMajority, rookFiles)) {
        std::cerr << "pawn majority did not distinguish separate wings\n";
        return false;
    }

    if (!board.setFen("7k/5K2/6Q1/8/8/8/8/8 b - - 0 1")) return false;
    if (searcher.searchChip(board, 0, -INF, INF, 0, 0, {}) != 0
        || searcher.chipAtLeast(board, 0, 1, 0, 0, {}, {})) {
        std::cerr << "chip quiescence did not recognize stalemate\n";
        return false;
    }

    if (!board.setFen("7k/P7/8/3pP3/8/8/8/K7 w - d6 0 1")) return false;
    board.legal(replies, false, Board::MoveMode::CapturesAndPromotions);
    if (replies.size() != 5 || !std::any_of(replies.begin(), replies.end(), [](Move move) {
            return moveUci(move) == "e5d6";
        })) {
        std::cerr << "chip capture mode omitted an en passant capture or a promotion\n";
        return false;
    }
    if (!board.setFen("7k/1r6/8/8/8/8/8/KQ6 w - - 0 1")) return false;
    searcher.opt.chip.extendOpponentHung = true;
    searcher.chipAtLeast(board, 0, 1, 0, 1, {}, {});
    searcher.opt.chip.extendOpponentHung = false;
    if (!shared.chipHungExtensions.load()) {
        std::cerr << "configured chip hung-piece extension did not fire\n";
        return false;
    }

    if (!board.setFen("7k/5K2/4Q3/8/8/8/8/8 b - - 0 1")) return false;
    board.legal(replies);
    if (replies.size() != 1) return false;
    uint64_t key = board.hash();
    uint32_t onlyMove = pack(replies[0]);
    TTEntry& entry = searcher.tt[key % searcher.tt.size()];
    entry = {key, 73, 9, EXACT, onlyMove, 0};
    auto probes = shared.chipProbes.load();
    int alternatives = searcher.search(board, 3, 0, 1, 0, 0, {}, onlyMove);
    if (alternatives >= 1 || shared.chipProbes.load() != probes
        || entry.key != key || entry.score != 73 || entry.depth != 9
        || entry.bound != EXACT || entry.best != onlyMove) {
        std::cerr << "singularity verification ignored the exclusion or changed the ordinary TT entry\n";
        return false;
    }
    return true;
}

static bool rookFileSuite() {
    const EvalParams params;
    const RookFileTable files(params);
    Board board;
    auto score = [&](const char* fen, int color, int file, bool semiOpen, bool unopposed) {
        if (!board.setFen(fen)) return -1;
        return files.score(board, params, 0, color, file, semiOpen, unopposed);
    };
    const int open = score("7k/8/8/8/8/8/8/K3R3 w - - 0 1", 0, 4, true, true);
    const int lever = score("7k/8/8/3p4/4P3/8/8/K3R3 w - - 0 1", 0, 4, false, true);
    const int fixedPawn = score("7k/8/3p4/8/4P3/8/8/K3R3 w - - 0 1", 0, 4, false, true);
    const int reflectedLever = score("k3r3/8/8/4p3/3P4/8/8/7K b - - 0 1", 1, 4, false, true);
    const int doubled = score("7k/8/8/8/4R3/8/8/K3R3 w - - 0 1", 0, 4, true, true);
    const int edge = score("7k/8/8/8/8/8/8/RK6 w - - 0 1", 0, 0, true, true);
    if (open <= 0 || lever != open / 2 || fixedPawn != 0 || reflectedLever != lever
        || doubled <= open || edge <= 0 || edge >= open) {
        std::cerr << "rook-file lever, doubled rooks, centrality or color symmetry failed\n";
        return false;
    }
    const int unprotected = score("7k/8/8/4p3/8/3P4/8/K3R3 w - - 0 1", 0, 4, true, false);
    const int granite = score("7k/8/3p4/4p3/8/3P4/8/K3R3 w - - 0 1", 0, 4, true, false);
    const int enemyLever = score("7k/8/8/4p3/3P4/8/8/K3R3 w - - 0 1", 0, 4, true, false);
    if (granite <= 0 || granite >= unprotected || enemyLever != (unprotected + open) / 2) {
        std::cerr << "rook-file defended blockers or opposing pawn lever failed\n";
        return false;
    }

    if (!board.setFen("r3k3/8/8/8/8/8/1R6/4K2R w Kq - 0 1")) return false;
    Move whiteCastle, blackCastle;
    if (!parseMove(board, "e1g1", whiteCastle)) return false;
    auto whiteUndo = board.make(whiteCastle);
    if (!parseMove(board, "e8c8", blackCastle)) return false;
    auto blackUndo = board.make(blackCastle);
    int fullMaterial = files.score(board, params, 24, 0, 1, true, true);
    int endgame = files.score(board, params, 0, 0, 1, true, true);
    Board fenOnly;
    if (!fenOnly.setFen(board.fen()) || fenOnly.hash() != board.hash()
        || fullMaterial <= endgame || files.score(fenOnly, params, 24, 0, 1, true, true) != endgame) {
        std::cerr << "rook-file king pressure ignored phase or known castling history\n";
        return false;
    }
    board.unmake(blackCastle, blackUndo);
    board.unmake(whiteCastle, whiteUndo);
    return board.castled[0] == NeitherWing && board.castled[1] == NeitherWing;
}

static bool searchControlSuite() {
    using namespace std::chrono_literals;
    const Clock::time_point start{};
    Shared hit;
    hit.normalBudgetMs = 199000;
    hit.hardBudgetMs = 709000;
    hit.startClock(start, 51000);
    if (hit.normalDeadline != start + 148s || hit.hardDeadline != start + 709s) return false;
    int mine = 5, theirs = 13;
    if (cashExtensionCredit(mine, theirs) != 2 || mine != 0 || theirs != 5) return false;
    mine = 14;
    theirs = 17;
    if (cashExtensionCredit(mine, theirs) != 3 || mine != 2 || theirs != 5) return false;
    if (matchMovesRemaining(1) != 40 || matchMovesRemaining(40) != 1 || matchMovesRemaining(41) != 20
        || matchMovesRemaining(60) != 1 || matchMovesRemaining(61) != 30
        || matchReserveMs(7200000, 13) != 900000 || matchReserveMs(5000000, 20) != 1050000
        || matchReserveMs(900000, 45) != 450000
        || matchClockDecision(start + 9ms, start + 10ms, start + 30ms, false, false) != ClockDecision::Continue
        || matchClockDecision(start + 10ms, start + 10ms, start + 30ms, false, false) != ClockDecision::Stop
        || matchClockDecision(start + 10ms, start + 10ms, start + 30ms, true, false) != ClockDecision::Panic
        || matchClockDecision(start + 10ms, start + 10ms, start + 30ms, false, true) != ClockDecision::Panic
        || matchClockDecision(start + 30ms, start + 10ms, start + 30ms, true, true) != ClockDecision::Stop) {
        std::cerr << "match clock failed to enter or leave panic time\n";
        return false;
    }

    Options settings;
    settings.hashMB = 1;
    settings.threePieceEndgames = false;
    Shared shared;
    Searcher searcher(settings, &shared);
    Searcher worker(settings, &shared);
    worker.workerResults.push_back(TTEntry{47, 23, 6, EXACT, 0, 0});
    searcher.importWorkerResults(worker);
    if (searcher.tt[47 % searcher.tt.size()].score != 23 || shared.workerTtImports.load() != 1)
        return false;
    Board board;
    const char* forcingPositions[] = {
        "7k/5K2/4Q3/8/8/8/8/8 b - - 0 1",
        "k7/8/8/8/8/8/7Q/K7 b - - 0 1",
        "k7/8/8/7Q/8/8/8/K7 b - - 0 1",
    };
    for (int i = 0; i < 3; ++i) {
        if (!board.setFen(forcingPositions[i])) return false;
        if (searcher.chipRootMoves(board, 4, 0, 2).size() != size_t(i + 1)) {
            std::cerr << "chip root offset tests did not retain " << i + 1 << " forced alternatives\n";
            return false;
        }
    }
    searcher.opt.chip.rootAlternatives = 2;
    if (!searcher.chipRootMoves(board, 4, 0, 2).empty()) return false;

    if (!board.setFen("8/8/8/8/8/6q1/5k2/7K w - - 0 1")
        || board.inCheck(board.side)) return false;
    const auto before = board.fen();
    if (searcher.nullThreatCredit(board, 0) != 4 || board.fen() != before) {
        std::cerr << "host mate-threat probe did not detect the threat on a pass\n";
        return false;
    }

    if (!board.setFen("7k/8/4P3/8/8/8/8/K7 w - - 0 1")) return false;
    Move pawnPush;
    if (!parseMove(board, "e6e7", pawnPush)) return false;
    auto undo = board.make(pawnPush);
    searcher.chipAtLeast(board, 0, 1, 1, 1, pawnPush, {});
    board.unmake(pawnPush, undo);
    if (!shared.chipPawnExtensions.load()) return false;

    searcher.opt.chip.jobNodes = 1;
    if (!board.setFen("7k/5K2/6Q1/8/8/8/8/8 w - - 0 1")) return false;
    const auto key = board.hash();
    if (searcher.searchChip(board, 1, -INF, INF, 0, 0, {})
        || searcher.search(board, 1, -INF, INF, 0, 0, {}) != MATE - 1
        || shared.chipAborts.load() == 0 || shared.hostNodes.load() == 0 || board.hash() != key) {
        std::cerr << "oversized chip job was not restarted as a host split\n";
        return false;
    }
    return true;
}

static bool historicalHostSuite() {
    auto require=[](bool condition,const char* label) {
        if (!condition) std::cerr << "historical host check failed: " << label << '\n';
        return condition;
    };
    host::Credit credit{10,13};
    if (!require(host::cash(credit.mine,credit.theirs,6)==2 && credit.mine==2 && credit.theirs==5,
                 "Fig. 1 charges both accounts")) return false;
    auto swapped=credit.child(3);
    if (!require(swapped.mine==5 && swapped.theirs==5,"award follows the mover across negamax")) return false;
    auto forced=host::Credit{5,6}.child(8,true);
    if (!require(forced.theirs==16 && host::cash(forced.mine,forced.theirs,8)==2
                 && forced.mine==0 && forced.theirs==8,"sole reply credit tops up and charges both sides")) return false;
    auto pair=forced.child(0,true).child(8,true);
    if (!require(pair.theirs==16 && host::cash(pair.mine,pair.theirs,8)==2,
                 "repeated forced replies spend only the new credit")) return false;
    if (!require(host::Credit{3,4}.child(0,true).theirs==3,"no top-up before an award")) return false;
    credit={2,8};
    if (!require(host::cash(credit.mine,credit.theirs,6)==0 && credit.theirs==8,"exact 2.0 credit remains pending")) return false;
    credit={10,17};
    if (!require(host::cash(credit.mine,credit.theirs,1)==1 && credit.mine==6 && credit.theirs==13,
                 "cap preserves unused quarters")) return false;
    if (!require(!host::creditEligible(12,12,10) && host::creditEligible(13,12,12),"credit follows expectation")) return false;
    host::CreditSignals grade;
    grade.competitive=1;
    const int singular=grade.quarters(8);
    grade.competitive=2;
    const int binary=grade.quarters(8);
    grade.competitive=3;
    if (!require(singular>binary && binary>grade.quarters(8) && grade.quarters(8)>=grade.quarters(4),
                 "graded fractional credit and depth weighting")) return false;
    host::Envelope envelope;
    if (!require(envelope.preserve(1,3) && !envelope.preserve(1,2) && envelope.preserve(1,5)
                 && envelope.get(1)==5 && envelope.generation==2,"envelope never discards an awarded floor")) return false;
    Board old,board;
    old.setFen(BookData::startFen());
    board=old;
    Move alternative, followed;
    if (!parseMove(board,"g1f3",alternative) || !parseMove(board,"g1h3",followed)) return false;
    board.make(alternative);
    std::vector<Move> legal;
    old.legal(legal);
    if (!require(host::reversibleShortcut(old,board,legal,followed)==alternative
                 && !host::reversibleShortcut(old,board,legal,alternative),"no-progress proof requires a legal alternate move")) return false;
    auto changed=board;
    auto recent=board;
    changed.half=recent.half=0;
    changed.positionHistory.insert(changed.positionHistory.begin(),123);
    changed.positionHistory[1]=456;
    if (!require(host::context(recent)!=host::context(changed),"transposition context retains recent history after a reset")) return false;
    // Dispatch a real lower-tree search with 2.25 plies in the last mover's
    // account. The whole ply moves the boundary node back onto the host.
    Options opt;
    opt.hashMB=4;
    opt.reconstructedHost=opt.asicEmulator=true;
    opt.chip.rootAlternatives=0;
    opt.chip.matingChecks=opt.chip.singularChecks=0;
    Shared shared;
    shared.nodeLimit=30000;
    shared.hostTrace.newIteration();
    const chip_eval::Image image(board,opt.eval);
    Searcher searcher(opt,&shared,nullptr,&image);
    searcher.hostIteration=6;
    searcher.historicalHostSearch(board,4,-1,0,1,alternative,{2,9},false);
    if (!require(shared.hostTrace.cashEvents.load()>0 && shared.hostTrace.software[1].load()>0
                 && shared.asicCommands.load()>0 && shared.hostTrace.boundary[2].load()>0,
                 "cashed credit moves the software boundary and still dispatches to the ASIC")) return false;
    const int cpProbe=searcher.staticEvaluation(board);
    const std::string before=board.fen();
    const auto pathBefore=board.positionHistory;
    searcher.nullThreatCredit(board,1);
    const int left=searcher.historicalHostSearch(board,0,cpProbe-10,cpProbe+10,1,alternative);
    const int right=searcher.historicalHostSearch(board,0,cpProbe-10,cpProbe+10,1,alternative);
    if (!require(left==right && shared.threatProbes.load()>0 && board.fen()==before
                 && board.positionHistory==pathBefore,"pass and score probes leave the real history intact")) return false;

    Shared experimental;
    opt.hostExtensionProbes=true;
    Searcher probes(opt,&experimental,nullptr,&image);
    std::vector<Move> options;
    board.legal(options);
    if (options.empty()) return false;
    probes.hostCompetitive(board,options,options.front(),5,cpProbe,1);
    if (!require(experimental.hostTrace.offsetCommands.load()>0
                 && experimental.hostTrace.auxiliaryVisits.load()>0
                 && board.fen()==before && board.positionHistory==pathBefore,
                 "shallower host offset probes count separately and undo their moves")) return false;
    const std::vector<Move> witness{options.front()};
    probes.pv[1]=witness;
    probes.nullThreatCredit(board,1,true);
    if (!require(probes.pv[1]==witness && board.fen()==before && board.positionHistory==pathBefore,
                 "isolated pass leaves move history and the main witness intact")) return false;
    probes.opt.chip.jobNodes=1;
    if (!require(probes.hostCompetitive(board,options,options.front(),5,cpProbe,1)==0
                 && experimental.hostTrace.inconclusiveOffsets.load()>0,
                 "unfinished offset probes cannot award credit")) return false;

    const auto splitFixture=[&](const char* fen,int alpha,Searcher::Expected expected,
                                sp::Split phase,const char* first=nullptr) {
        Board position;
        if (!position.setFen(fen)) return false;
        Options config;
        config.asicEmulator=config.reconstructedHost=true;
        config.chip.rootAlternatives=0;
        config.chip.matingChecks=config.chip.singularChecks=0;
        config.hostNoProgress=false;
        config.hashMB=1;
        sp::Config cluster;
        cluster.policy=sp::Policy::Deterministic;
        cluster.warmup=0;
        cluster.nodes=6;
        sp::Machine machine(cluster);
        Shared storage;
        storage.nodeLimit=180000;
        const chip_eval::Image image(position,config.eval);
        Searcher master(config,&storage,nullptr,&image);
        master.machine=&machine;
        master.hostIteration=6;
        std::vector<std::unique_ptr<Searcher>> workers(cluster.nodes);
        master.remote=[&](int node)->Searcher& {
            auto& worker=workers[node];
            if (!worker) {
                worker=std::make_unique<Searcher>(config,&storage,nullptr,&image);
                worker->machine=&machine;
                worker->logicalNode=node;
            }
            return *worker;
        };
        if (first) {
            Move hint;
            if (!parseMove(position,first,hint)) return false;
            const auto key=position.hash();
            master.hostOrder[key%master.hostOrder.size()]={key,hint};
        }
        const auto before=position.fen();
        const int score=master.historicalHostSearch(position,5,alpha,alpha+1,0,{},
                                                    {},true,false,expected);
        const auto& measured=machine.stats();
        if (position.fen()!=before || storage.stop.load()) return false;
        if (phase==sp::Split::All) {
            std::vector<Move> legal;
            position.legal(legal);
            return score==alpha && measured.all==1 && measured.completed[size_t(sp::Job::Search)]==legal.size();
        }
        const bool typed=measured.started[size_t(sp::Job::ReducedOffset)]>0 &&
            measured.completed[size_t(sp::Job::MaterialThreat)]>0 &&
            measured.completed[size_t(sp::Job::MateThreat)]>0 && measured.mixedEvidence>0;
        return score>alpha && typed && (phase==sp::Split::FirstCut?measured.firstCut>0 && !measured.lateCut:
            measured.lateCut>0 && !measured.firstCut);
    };
    const char* quiet="7k/7p/8/8/8/8/P6P/K7 w - - 0 1";
    if (!require(splitFixture(quiet,-scoreCp(1000),Searcher::Expected::Cut,sp::Split::FirstCut),
                 "first fail-high schedules reduced offsets and independent threats")) return false;
    if (!require(splitFixture(quiet,scoreCp(1000),Searcher::Expected::All,sp::Split::All),
                 "expected all node schedules every move including its first")) return false;
    if (!require(splitFixture("7k/7p/8/8/3q4/8/K2R3P/8 w - - 0 1",0,
                              Searcher::Expected::Cut,sp::Split::LateCut,"d2d1"),
                 "late fail-high is confirmed before its evidence wave")) return false;
    return true;
}

static bool drawEndgameSuite() {
    Options settings;
    settings.hashMB = 1;
    Shared shared;
    Searcher searcher(settings, &shared);
    Board board, noEp;
    if (!board.setFen("k3r3/8/8/3pP3/8/8/8/4K3 w - d6 0 1")
        || !noEp.setFen("k3r3/8/8/3pP3/8/8/8/4K3 w - - 0 1")
        || board.hash() == noEp.hash() || board.repetitionHash() != noEp.repetitionHash()) {
        std::cerr << "a pinned en passant capture changed the repetition identity\n";
        return false;
    }
    if (!board.setFen("k4r2/8/8/3pP3/8/8/8/4K3 w - d6 0 1")
        || board.repetitionHash() == board.hash(false)) return false;
    if (!board.setFen("7k/8/8/8/8/2N1N3/8/K7 w - - 0 1")
        || board.insufficientMaterial()) return false;

    if (!board.setFen("7k/8/8/8/8/8/4Q3/K7 w - - 0 1")) return false;
    for (const char* move : {"a1a2", "h8g8", "a2a1", "g8h8", "a1a2", "h8g8", "a2a1"}) {
        Move parsed;
        if (!parseMove(board, move, parsed)) return false;
        board.make(parsed);
    }
    if (!searcher.chipAtLeast(board, 0, 1, 0, 0, {}, {})
        || searcher.pv[0].empty() || moveUci(searcher.pv[0][0]) != "g8h8"
        || !shared.nearDraws.load()) {
        std::cerr << "quiescence missed a legal move claiming an imminent repetition\n";
        return false;
    }
    const Move claim = searcher.pv[0][0];
    searcher.opt.chip.repetitionLookahead = false;
    if (searcher.chipAtLeast(board, 0, 1, 0, 0, {}, {})) {
        std::cerr << "disabled chip repetition lookahead still detected an imminent claim\n";
        return false;
    }
    searcher.opt.chip.repetitionLookahead = true;
    board.make(claim);
    if (searcher.repetitionDistance(board, board.repetitionHash(), 0) != 4
        || displayCp(searcher.drawValue(board, 4)) != 0) return false;

    auto probe = [&](const char* fen) -> std::optional<int> {
        if (!board.setFen(fen)) return std::nullopt;
        return searcher.endgameValue(board, 0);
    };
    const auto whitePawn = probe("7k/4P3/4K3/8/8/8/8/8 w - - 0 1");
    const auto blackPawn = probe("8/8/8/8/8/4k3/4p3/7K b - - 0 1");
    const auto rookPawnDraw = probe("k7/P7/K7/8/8/8/8/8 w - - 0 1");
    const auto queenMate = probe("7k/5K2/6Q1/8/8/8/8/8 w - - 0 1");
    const auto rookCapture = probe("6Rk/8/8/8/8/8/8/K7 b - - 0 1");
    if (whitePawn != ENDGAME_WIN - SCORE_UNIT || blackPawn != whitePawn
        || !rookPawnDraw || displayCp(*rookPawnDraw) != 0 || queenMate != MATE - 1
        || !rookCapture || displayCp(*rookCapture) != 0) {
        std::cerr << "three-piece tables gave an incorrect conversion, mate or draw\n";
        return false;
    }
    if (!board.setFen("7k/5KQ1/8/8/8/8/8/8 b - - 100 1")
        || searcher.searchChip(board, 0, -INF, INF, 0, 0, {}) != -MATE) {
        std::cerr << "the fifty-move rule took priority over mate\n";
        return false;
    }
    return true;
}

static std::string lower(std::string s){for(char&c:s)c=char(std::tolower(static_cast<unsigned char>(c)));return s;}
static std::string trim(const std::string& s){auto a=s.find_first_not_of(" \t\r\n");if(a==std::string::npos)return "";auto z=s.find_last_not_of(" \t\r\n");return s.substr(a,z-a+1);}
static void uciSmoke(){Board b;if(!b.setFen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"))std::exit(1);std::vector<Move>ms;b.legal(ms);Move m;if(ms.size()!=20||!parseMove(b,"e2e4",m))std::exit(1);auto u=b.make(m);b.legal(ms);b.unmake(m,u);if(ms.size()!=20)std::exit(1);std::cout<<"internal smoke ok\n";}
}

int main(int argc,char**argv){using namespace nb;if(argc>1){std::string a=argv[1];if(a=="--version"){std::cout<<"NeoBlue "<<NEOBLUE_VERSION<<'\n';return 0;}if(a=="--perft-suite")return perftSuite()?0:1;if(a=="--search-suite")return searchSuite()?0:1;if(a=="--rook-file-suite")return rookFileSuite()?0:1;if(a=="--search-control-suite")return searchControlSuite()?0:1;if(a=="--sp-suite")return sp::selfTest()?0:1;if(a=="--historical-host-suite")return historicalHostSuite()?0:1;if(a=="--draw-endgame-suite")return drawEndgameSuite()?0:1;if(a=="--uci-smoke"){uciSmoke();return 0;}}
    // Build the compact tables before any UCI clock starts.
    threePieceTables();
    Engine e;std::string line;
    if (argc>0) e.executableDir=std::filesystem::path(argv[0]).parent_path();
    while(std::getline(std::cin,line)){line=trim(line);if(line.empty())continue;std::istringstream in(line);std::string cmd;in>>cmd;
      if(cmd=="uci"){std::cout<<"id name NeoBlue " NEOBLUE_VERSION "\nid author clean-room historical chess reconstruction\noption name Mode type combo default 1997 var 1997 var Unrestricted var Deterministic\noption name Threads type spin default 1 min 1 max 32\noption name Hash type spin default 64 min 1 max 4096\noption name OwnBook type check default true\noption name BookFile type string default data/period-repertoire.book\noption name Extended Book File type string default <empty>\noption name Book Override File type string default <empty>\noption name Historical Draws type check default true\noption name Three Piece Endgames type check default true\noption name Diagnostics type check default false\noption name Log Clock Reserve type check default true\noption name Move Overhead type spin default 30 min 0 max 5000\noption name Deterministic Nodes type spin default 300000 min 1 max 1000000000\noption name Throughput Limit type spin default 0 min 0 max 200000000\noption name Chip Square Arbitration type check default true\noption name Chip Repetition Lookahead type check default true\noption name Chip Opponent Hung Extension type check default false\noption name Chip Sixth Rank Pawn Extension type check default false\noption name Chip Multiple Or Pinned Hung Extension type check default false\noption name Chip Consecutive Hung Extension type check default false\noption name Chip Mating Checks type spin default 1 min 0 max 4\noption name Chip Singular Checks type spin default 1 min 0 max 4\noption name Pawn Value type spin default 100 min 50 max 200\noption name Knight Value type spin default 320 min 200 max 500\noption name Bishop Value type spin default 335 min 200 max 500\noption name Rook Value type spin default 500 min 300 max 800\noption name Queen Value type spin default 975 min 600 max 1500\noption name Bishop Pair type spin default 28 min 0 max 100\noption name Doubled Pawn type spin default 14 min 0 max 100\noption name Isolated Pawn type spin default 12 min 0 max 100\noption name Passed Pawn type spin default 18 min 0 max 150\noption name Pawn Advance type spin default 3 min 0 max 30\noption name Passed Advance type spin default 3 min 0 max 30\noption name Backward Pawn type spin default 8 min 0 max 100\noption name Pawn Majority type spin default 4 min 0 max 50\noption name Historical Extensions type check default true\noption name Chip Root Alternatives type spin default 3 min 0 max 3\noption name Chip Job Nodes type spin default 8000 min 0 max 1000000\noption name Deep Blue Rook Files type check default true\noption name Root Evaluation Generator type check default true\noption name Chip Evaluation type check default false\noption name Experimental ASIC type check default false\noption name Reconstructed Host type check default false\noption name Host No Progress type check default true\noption name ASIC Attack Plies type spin default 0 min 0 max 2\noption name Chip Fast Window type spin default 0 min 0 max 400\noption name Rook Open File type spin default 16 min 0 max 100\noption name Rook Seventh type spin default 18 min 0 max 100\noption name Semi Open Rook type spin default 8 min 0 max 100\noption name King Shelter type spin default 9 min 0 max 100\noption name King Attack type spin default 5 min 0 max 100\noption name Pinned Piece type spin default 10 min 0 max 100\noption name Central Control type spin default 3 min 0 max 50\noption name Tempo type spin default 8 min 0 max 50\noption name Outpost type spin default 10 min 0 max 100\noption name Mobility type spin default 2 min 0 max 30\noption name Cluster Simulation type combo default Off var Off var Deterministic var Async\noption name Cluster Telemetry type check default false\noption name Cluster Seed type spin default 1997 min 0 max 2147483647\noption name Cluster Warmup type spin default 5 min 0 max 30\noption name Cluster Split Ply type spin default 4 min 1 max 8\noption name Cluster Worker Visits type spin default 60000 min 0 max 100000000\noption name Cluster Network us type spin default 35 min 0 max 1000\noption name Cluster Poll us type spin default 4 min 1 max 1000\noption name Cluster Host Visit ns type spin default 8000 min 0 max 1000000\noption name Cluster Jitter type spin default 20 min 0 max 100\noption name Cluster Probe Width type spin default 2 min 1 max 2\noption name Cluster Budget ms type spin default 0 min 0 max 3600000\noption name Cluster Quiet Rate type spin default 2500000 min 100000 max 10000000\noption name Cluster Forcing Rate type spin default 2000000 min 100000 max 10000000\noption name Cluster Bus ns type spin default 2000 min 0 max 1000000\noption name Historical Match type check default false\noption name Match Clock Rate type spin default 0 min 0 max 100000000\noption name Ponder type check default true\noption name Host Competitiveness type spin default 32 min 16 max 48\noption name Host Credit Percent type spin default 100 min 75 max 125\noption name Host Reverse Quiet Order type check default false\noption name Clock Reserve Percent type spin default 100 min 80 max 120\noption name Chip No Progress type check default false\noption name Host Extension Probes type check default false\noption name Search Memory type combo default Off var Off var Hints var Resume\noption name Clear Hash type button\noption name Host Absolute Replies type check default false\noption name Host Retain Forced type check default false\noption name Chip Quiet Filter type check default true\noption name Cluster Search Policy type combo default Historical var Historical var Legacy\noption name Historical Evaluation Interactions type check default false\noption name Historical Two Part Scores type check default false\noption name Draw Preference type spin default 0 min -1 max 1\noption name Historical Endgames type check default false\noption name Host Endgame Probes type check default true\noption name Endgame File type string default data/period-endgames.nbe\noption name Profile type combo default Custom var Custom var Closest Parity var Most Faithful\nuciok"<<std::endl;}
      else if(cmd=="isready"){std::lock_guard<std::mutex> output(e.outputMutex);std::cout<<"readyok"<<std::endl;}
      else if(cmd=="setoption"){std::string rem;std::getline(in,rem);rem=trim(rem);e.stop();auto n=rem.find("name ");if(n!=0)continue;auto v=rem.find(" value ");if(v==std::string::npos&&rem.size()>=6&&rem.compare(rem.size()-6,6," value")==0)v=rem.size()-6;std::string name=trim(rem.substr(5,v==std::string::npos?std::string::npos:v-5));std::string val=v==std::string::npos||v+7>rem.size()?"":trim(rem.substr(v+7));if(val=="<empty>")val.clear();std::string k=lower(name);
        if(k=="profile") { e.selectProfile(lower(val)); continue; }
        if(k=="clear hash") { e.memory.reset(); continue; }
        const bool custom=e.profile=="custom";
        Options& options=custom?e.opt:e.customOptions;
        if (custom && k!="ponder" && k!="diagnostics") e.memory.reset();
        if(k=="search memory") {
            const auto mode=lower(val);
            if (mode=="off") options.memory=Options::Memory::Off;
            else if (mode=="hints") options.memory=Options::Memory::Hints;
            else if (mode=="resume") options.memory=Options::Memory::Resume;
        }
        else if(k=="mode"){
            if(val=="1997"||val=="Unrestricted"||val=="Deterministic") {
                if (custom && options.matchController && options.mode!=val) e.resetMatchSettings();
                options.mode=val;
            }
        }
        else if(k=="historical match") {
            const bool enabled=lower(val)=="true";
            if (custom && enabled!=options.matchController) e.resetMatchSettings();
            options.matchController=enabled;
        }
        else if(k=="match clock rate") options.matchClockRate=std::clamp(std::stoi(val),0,100000000);
        else if(k=="ponder") e.opt.offerPonder=options.offerPonder=lower(val)=="true";
        else if(k=="chip no progress") options.chipNoProgress=lower(val)=="true";
        else if(k=="host extension probes") options.hostExtensionProbes=lower(val)=="true";
        else if(k=="host absolute replies") options.absoluteReplies=lower(val)=="true";
        else if(k=="host retain forced") options.retainForced=lower(val)=="true";
        else if(k=="chip quiet filter") options.filterQuiet=lower(val)=="true";
        else if(k=="historical evaluation interactions") options.eval.historicalInteractions=lower(val)=="true";
        else if(k=="historical two part scores") options.twoPartScores=lower(val)=="true";
        else if(k=="historical endgames") options.historicalEndgames=lower(val)=="true";
        else if(k=="host endgame probes") options.hostEndgameProbes=lower(val)=="true";
        else if(k=="endgame file") { options.endgameFile=val; if (custom) e.endgameLoaded=false; }
        else if(k=="draw preference") options.eval.drawPreference=std::clamp(std::stoi(val),-1,1);
        else if(k=="host competitiveness") options.hostCompetitiveness=std::clamp(std::stoi(val),16,48);
        else if(k=="host credit percent") options.hostCreditPercent=std::clamp(std::stoi(val),75,125);
        else if(k=="host reverse quiet order") options.reverseQuietOrder=lower(val)=="true";
        else if(k=="clock reserve percent") options.clockReservePercent=std::clamp(std::stoi(val),80,120);
        else if(k=="cluster simulation") {
            if (val=="Off") options.cluster.policy=sp::Policy::Off;
            else if (val=="Deterministic") options.cluster.policy=sp::Policy::Deterministic;
            else if (val=="Async") options.cluster.policy=sp::Policy::Async;
        }
        else if(k=="cluster search policy") {
            if (val=="Historical" || val=="Legacy") options.cluster.historicalSearch=val=="Historical";
        }
        else if(k=="cluster telemetry") options.clusterDetail=lower(val)=="true";
        else if(k=="cluster seed") options.cluster.seed=std::stoull(val);
        else if(k=="cluster warmup") options.cluster.warmup=std::clamp(std::stoi(val),0,30);
        else if(k=="cluster split ply") options.cluster.splitPly=std::clamp(std::stoi(val),1,8);
        else if(k=="cluster worker visits") options.cluster.workerVisits=std::clamp(std::stoi(val),0,100000000);
        else if(k=="cluster network us") options.cluster.network=1000ULL*std::clamp(std::stoi(val),0,1000);
        else if(k=="cluster poll us") options.cluster.poll=1000ULL*std::clamp(std::stoi(val),1,1000);
        else if(k=="cluster host visit ns") options.cluster.hostVisit=std::clamp(std::stoi(val),0,1000000);
        else if(k=="cluster jitter") options.cluster.jitter=std::clamp(std::stoi(val),0,100);
        else if(k=="cluster probe width") options.cluster.probeWidth=std::clamp(std::stoi(val),1,2);
        else if(k=="cluster budget ms") options.cluster.budget=1000000ULL*std::clamp(std::stoi(val),0,3600000);
        else if(k=="cluster quiet rate") options.cluster.quietRate=std::clamp(std::stoi(val),100000,10000000);
        else if(k=="cluster forcing rate") options.cluster.forcingRate=std::clamp(std::stoi(val),100000,10000000);
        else if(k=="cluster bus ns") options.cluster.bus=std::clamp(std::stoi(val),0,1000000);
        else if(k=="threads")options.threads=std::clamp(std::stoi(val),1,32);else if(k=="hash")options.hashMB=std::clamp(std::stoi(val),1,4096);else if(k=="ownbook")options.ownBook=lower(val)=="true";else if(k=="bookfile"){options.bookFile=val;if (custom) e.invalidateBook();}else if(k=="extended book file"){options.extendedBookFile=val;if (custom) e.invalidateBook();}else if(k=="book override file"){options.bookOverrideFile=val;if (custom) e.invalidateBook();}else if(k=="historical draws")options.historicalDraws=lower(val)=="true";else if(k=="three piece endgames")options.threePieceEndgames=lower(val)=="true";else if(k=="diagnostics")options.diagnostics=lower(val)=="true";else if(k=="log clock reserve")options.logClockReserve=lower(val)=="true";else if(k=="move overhead")options.moveOverhead=std::clamp(std::stoi(val),0,5000);else if(k=="deterministic nodes")options.detNodes=std::max<uint64_t>(1,std::stoull(val));else if(k=="throughput limit")options.throughput=std::stoull(val);
        else if(k=="chip sixth rank pawn extension") options.chip.extendPawnSixth=lower(val)=="true";
        else if(k=="chip multiple or pinned hung extension") options.chip.extendMultipleOrPinnedHung=lower(val)=="true";
        else if(k=="chip consecutive hung extension") options.chip.extendConsecutiveHung=lower(val)=="true";
        else if(k=="chip repetition lookahead")options.chip.repetitionLookahead=lower(val)=="true";else if(k=="chip square arbitration")options.chip.squareArbitration=lower(val)=="true";else if(k=="chip opponent hung extension")options.chip.extendOpponentHung=lower(val)=="true";else if(k=="chip mating checks")options.chip.matingChecks=std::clamp(std::stoi(val),0,4);else if(k=="chip singular checks")options.chip.singularChecks=std::clamp(std::stoi(val),0,4);
        else if(k=="pawn value")options.eval.pawn=std::stoi(val);else if(k=="knight value")options.eval.knight=std::stoi(val);else if(k=="bishop value")options.eval.bishop=std::stoi(val);else if(k=="rook value")options.eval.rook=std::stoi(val);else if(k=="queen value")options.eval.queen=std::stoi(val);else if(k=="bishop pair")options.eval.bishopPair=std::stoi(val);else if(k=="doubled pawn")options.eval.doubledPawn=std::stoi(val);else if(k=="isolated pawn")options.eval.isolatedPawn=std::stoi(val);else if(k=="passed pawn")options.eval.passedPawn=std::stoi(val);else if(k=="pawn advance")options.eval.pawnAdvance=std::stoi(val);else if(k=="passed advance")options.eval.passedAdvance=std::stoi(val);else if(k=="backward pawn")options.eval.backwardPawn=std::stoi(val);else if(k=="pawn majority")options.eval.pawnMajority=std::stoi(val);else if(k=="historical extensions")options.historicalExtensions=lower(val)=="true";else if(k=="chip root alternatives")options.chip.rootAlternatives=std::clamp(std::stoi(val),0,3);else if(k=="chip job nodes")options.chip.jobNodes=std::clamp(std::stoi(val),0,1000000);else if(k=="reconstructed host")options.reconstructedHost=lower(val)=="true";else if(k=="host no progress")options.hostNoProgress=lower(val)=="true";else if(k=="experimental asic")options.asicEmulator=lower(val)=="true";else if(k=="asic attack plies")options.asicAttackPlies=std::clamp(std::stoi(val),0,2);else if(k=="chip evaluation")options.chipEvaluation=lower(val)=="true";else if(k=="chip fast window")options.chipFastWindow=std::clamp(std::stoi(val),0,400);else if(k=="root evaluation generator")options.rootEvaluation=lower(val)=="true";else if(k=="deep blue rook files")options.eval.deepBlueRookFiles=lower(val)=="true";else if(k=="rook open file")options.eval.rookOpen=std::stoi(val);else if(k=="rook seventh")options.eval.rookSeventh=std::stoi(val);else if(k=="semi open rook")options.eval.semiOpenRook=std::stoi(val);else if(k=="king shelter")options.eval.kingShelter=std::stoi(val);else if(k=="king attack")options.eval.kingAttack=std::stoi(val);else if(k=="pinned piece")options.eval.pinnedPiece=std::stoi(val);else if(k=="central control")options.eval.centralControl=std::stoi(val);else if(k=="tempo")options.eval.tempo=std::stoi(val);else if(k=="outpost")options.eval.outpost=std::stoi(val);else if(k=="mobility")options.eval.mobility=std::stoi(val);
      }
      else if(cmd=="ucinewgame"){e.newGame(e.historicalMatch());}
      else if(cmd=="matchcommit"){e.commitPosition();}
      else if(cmd=="matchclock"){e.matchClockInput(in);}
      else if(cmd=="bookforecast"){
        e.stop();
        Board board=e.pos;
        const auto forecast=e.forecastReply(board);
        std::cout<<"info string book_forecast move="<<(forecast.empty()?"-":forecast)<<std::endl;
      }
      else if(cmd=="matchstate"){e.matchStatus();}
      else if(cmd=="position"){e.setPosition(line.substr(9));}
      else if(cmd=="go"){e.go(line.substr(3));}
      else if(cmd=="eval"||cmd=="evallegacy"||cmd=="evalconfig")e.evaluationDiagnostic(cmd,in);
      else if(cmd=="ponderhit"){e.ponderHit();}
      else if(cmd=="stop"){e.stop();}
      else if(cmd=="quit"){e.stop();break;}
      else if(cmd=="perft"){int d=1;in>>d;Board b;{std::lock_guard<std::mutex>g(e.stateMutex);b=e.pos;}auto t=Clock::now();uint64_t n=0;if(d==0)n=1;else{std::vector<Move>ms;b.legal(ms);for(Move m:ms){auto u=b.make(m);uint64_t c=perft(b,d-1);b.unmake(m,u);n+=c;std::cout<<moveUci(m)<<": "<<c<<"\n";}}std::cout<<"nodes "<<n<<" time "<<std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-t).count()<<"ms"<<std::endl;}
    }
    return 0;
}
