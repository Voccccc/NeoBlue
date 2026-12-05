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

static const ThreePieceEndgames& threePieceTables() {
    static const ThreePieceEndgames tables;
    return tables;
}
constexpr int MAX_PLY = 128;

enum Piece : int { EMPTY=0, PAWN=1, KNIGHT=2, BISHOP=3, ROOK=4, QUEEN=5, KING=6 };
enum { WK=1, WQ=2, BK=4, BQ=8 };
enum CastledWing { NeitherWing, KingSide, QueenSide };
struct Move {
    uint8_t from=0, to=0, promo=0;
    bool operator==(const Move& x) const { return from==x.from && to==x.to && promo==x.promo; }
    bool operator!=(const Move& x) const { return !(*this==x); }
    explicit operator bool() const { return from!=to || promo!=0; }
};
static uint32_t pack(Move m) { return uint32_t(m.from) | (uint32_t(m.to)<<7) | (uint32_t(m.promo)<<14); }
static Move unpack(uint32_t x) { return Move{uint8_t(x&127),uint8_t((x>>7)&127),uint8_t((x>>14)&7)}; }
static std::string sqName(int s) { std::string r="a1"; r[0]=char('a'+(s&7)); r[1]=char('1'+(s>>4)); return r; }
static int parseSq(const std::string& s) { if(s.size()<2||s[0]<'a'||s[0]>'h'||s[1]<'1'||s[1]>'8') return -1; return (s[1]-'1')*16+(s[0]-'a'); }
static int typeOf(int p) { return std::abs(p); }
static int sideOf(int p) { return (p>0)-(p<0); }
static int pieceFromChar(char c) {
    int p=0; switch(char(std::tolower(static_cast<unsigned char>(c)))) {
      case 'p':p=PAWN;break; case 'n':p=KNIGHT;break; case 'b':p=BISHOP;break;
      case 'r':p=ROOK;break; case 'q':p=QUEEN;break; case 'k':p=KING;break; default:return 0;
    }
    return std::isupper(static_cast<unsigned char>(c))?p:-p;
}
static char charOf(int p) { const char a[]=" PNBRQK"; if(!p)return '.'; char c=a[std::abs(p)]; return p>0?c:char(std::tolower(c)); }

struct Board {
    std::array<int8_t,128> sq{};
    int side=1, castle=WK|WQ|BK|BQ, ep=-1, half=0, full=1;
    int king[2]={4,116};
    std::array<CastledWing,2> castled{};
    std::vector<uint64_t> positionHistory;
    int nonKingCount = 0;
    bool setFen(const std::string& fen) {
        sq.fill(0); side=1; castle=0; ep=-1; half=0; full=1; castled.fill(NeitherWing);
        nonKingCount=0;
        std::istringstream in(fen); std::string board,turn,cast,eps;
        if(!(in>>board>>turn>>cast>>eps)) return false;
        int f=0,r=7; king[0]=king[1]=-1;
        for(char c:board) {
            if(c=='/') { if(f!=8) return false; f=0; --r; continue; }
            if(c>='1'&&c<='8') { f+=c-'0'; continue; }
            int p=pieceFromChar(c); if(!p||f>=8||r<0) return false;
            int s=r*16+f++; sq[s]=int8_t(p); if(typeOf(p)==KING) king[p>0?0:1]=s;else ++nonKingCount;
        }
        if(f!=8||r!=0||king[0]<0||king[1]<0) return false;
        if(turn=="b") side=-1; else if(turn!="w") return false;
        for(char c:cast) { if(c=='K')castle|=WK; if(c=='Q')castle|=WQ; if(c=='k')castle|=BK; if(c=='q')castle|=BQ; }
        if(eps!="-") ep=parseSq(eps);
        in>>half>>full;positionHistory.clear();recordPosition();return true;
    }
    std::string fen() const {
        std::string s;
        for(int r=7;r>=0;--r) { int empty=0; for(int f=0;f<8;++f) { int p=sq[r*16+f]; if(!p)++empty; else { if(empty)s+=char('0'+empty),empty=0; s+=charOf(p); } } if(empty)s+=char('0'+empty); if(r)s+='/'; }
        s+=side==1?" w ":" b "; std::string c; if(castle&WK)c+='K';if(castle&WQ)c+='Q';if(castle&BK)c+='k';if(castle&BQ)c+='q'; s+=c.empty()?"-":c; s+=' '; s+=ep<0?"-":sqName(ep); s+=' '; s+=std::to_string(half); s+=' '; s+=std::to_string(full); return s;
    }
    uint64_t hash(bool includeEp=true) const {
        // Deterministic Zobrist-like keys generated from a fixed SplitMix stream.
        uint64_t h=0x9e3779b97f4a7c15ULL;
        auto mix=[](uint64_t x){ x+=0x9e3779b97f4a7c15ULL; x=(x^(x>>30))*0xbf58476d1ce4e5b9ULL; x=(x^(x>>27))*0x94d049bb133111ebULL; return x^(x>>31); };
        for(int s=0;s<128;++s) if(!(s&0x88)&&sq[s]) h^=mix(uint64_t(s+1)*37+uint64_t(sq[s]+6)*8191);
        h^=mix(uint64_t(castle)+0x123456);if(includeEp&&ep>=0){int from=ep-(side==1?16:-16);bool capturable=false;for(int df:{-1,1}){int q=from+df;if(!(q&0x88)&&sq[q]==side*PAWN)capturable=true;}if(capturable)h^=mix(uint64_t(ep&7)+0x9182);} if(side<0)h^=mix(0x7f32aab1ULL); return h;
    }
    bool pawnAttacks(int s,int by) const {
        int pawnFrom=s-(by==1?16:-16);
        for(int df:{-1,1}) { int q=pawnFrom+df; if(!(q&0x88)&&sq[q]==by*PAWN)return true; }
        return false;
    }
    bool attacked(int s,int by) const {
        if(s<0||(s&0x88))return false;
        if(pawnAttacks(s,by))return true;
        static const int kn[8]={33,31,18,14,-14,-18,-31,-33};
        for(int d:kn){int q=s+d;if(!(q&0x88)&&sq[q]==by*KNIGHT)return true;}
        static const int dirs[8]={16,-16,1,-1,15,17,-15,-17};
        for(int i=0;i<8;++i){int d=dirs[i],q=s+d,steps=1;while(!(q&0x88)){int p=sq[q];if(p){if(sideOf(p)==by&&(typeOf(p)==QUEEN||(i<4&&typeOf(p)==ROOK)||(i>=4&&typeOf(p)==BISHOP)||(steps==1&&typeOf(p)==KING)))return true;break;}q+=d;++steps;}}
        return false;
    }
    bool inCheck(int who) const { return king[who==1?0:1]>=0 && attacked(king[who==1?0:1],-who); }
    bool insufficientMaterial() const {
        int minors=0,bishopColor=-1;bool bishopsOnly=true;
        for(int s=0;s<128;++s){if(s&0x88){s+=7;continue;}int p=sq[s],t=typeOf(p);if(!p||t==KING)continue;if(t==PAWN||t==ROOK||t==QUEEN)return false;if(t==KNIGHT){++minors;bishopsOnly=false;}else if(t==BISHOP){++minors;int color=((s&7)+(s>>4))&1;if(bishopColor<0)bishopColor=color;else if(color!=bishopColor)bishopsOnly=false;}}
        if(minors<=1)return true;
        if(bishopsOnly)return true;
        return false;
    }
    struct Undo {
        int castle,ep,half,full,side,kingW,kingB,captured,captureSq;
        size_t historyCount;
        std::array<CastledWing,2> castled;
    };
    void recordPosition() {
        positionHistory.push_back(repetitionHash());
    }
    Undo make(Move m, bool recordHistory=true) {
        Undo u{castle,ep,half,full,side,king[0],king[1],sq[m.to],m.to,positionHistory.size(),castled};
        int p=sq[m.from], t=typeOf(p); ep=-1; ++half;
        if(t==PAWN||u.captured)half=0;
        sq[m.from]=0; sq[m.to]=int8_t(m.promo?side*m.promo:p);
        if(t==KING) {
            const int index = side==1?0:1;
            king[index]=m.to;
            if(m.to-m.from==2){sq[m.from+1]=sq[m.from+3];sq[m.from+3]=0;castled[index]=KingSide;}
            if(m.to-m.from==-2){sq[m.from-1]=sq[m.from-4];sq[m.from-4]=0;castled[index]=QueenSide;}
        }
        if(t==PAWN && m.to==u.ep && (m.to&7)!=(m.from&7)) { u.captureSq=m.to-(side==1?16:-16);u.captured=sq[u.captureSq];sq[u.captureSq]=0; }
        if(u.captured && typeOf(u.captured)!=KING)--nonKingCount;
        if(t==PAWN&&std::abs(int(m.to)-int(m.from))==32) ep=m.from+(side==1?16:-16);
        if(p==WK*0+6) castle&=~(WK|WQ); if(p==-6)castle&=~(BK|BQ);
        if(m.from==0||m.to==0)castle&=~WQ; if(m.from==7||m.to==7)castle&=~WK;
        if(m.from==112||m.to==112)castle&=~BQ; if(m.from==119||m.to==119)castle&=~BK;
        if(side==-1)++full; side=-side;if(recordHistory)recordPosition(); return u;
    }
    void unmake(Move m,const Undo& u) {
        side=u.side;castle=u.castle;ep=u.ep;half=u.half;full=u.full;king[0]=u.kingW;king[1]=u.kingB;positionHistory.resize(u.historyCount);castled=u.castled;
        if(u.captured && typeOf(u.captured)!=KING)++nonKingCount;
        int moved=sq[m.to]; sq[m.from]=int8_t(m.promo?side*PAWN:moved); sq[m.to]=0;
        if(typeOf(sq[m.from])==KING&&std::abs(int(m.to)-int(m.from))==2){ if(m.to>m.from){sq[m.from+3]=sq[m.from+1];sq[m.from+1]=0;}else{sq[m.from-4]=sq[m.from-1];sq[m.from-1]=0;} }
        sq[u.captureSq]=int8_t(u.captured);
    }
    uint64_t repetitionHash() {
        if (ep < 0) return hash();
        const int mover = side;
        if ((ep - mover * 16) & 0x88 || sq[ep - mover * 16] != -mover * PAWN) return hash(false);
        for (int offset : {-1, 1}) {
            const int from = ep - mover * 16 + offset;
            if ((from & 0x88) || sq[from] != mover * PAWN) continue;
            Move move{uint8_t(from), uint8_t(ep)};
            auto undo = make(move, false);
            const bool legal = !inCheck(mover);
            unmake(move, undo);
            if (legal) return hash();
        }
        return hash(false);
    }
    enum class MoveMode { All, CapturesAndPromotions };

    void pseudo(std::vector<Move>& out, MoveMode mode=MoveMode::All) const {
        out.clear(); const int us=side;
        static const int kn[8]={33,31,18,14,-14,-18,-31,-33};
        static const int dirs[8]={16,-16,1,-1,15,17,-15,-17};
        auto add = [&](int from, int to, int promo=0) {
            const bool enPassant = to == ep && sq[from] == us * PAWN && (from & 7) != (to & 7);
            if (mode == MoveMode::All || promo || sq[to] || enPassant)
                out.push_back(Move{uint8_t(from), uint8_t(to), uint8_t(promo)});
        };
        for(int s=0;s<128;++s){if(s&0x88){s+=7;continue;}int p=sq[s];if(!p||sideOf(p)!=us)continue;int t=typeOf(p);
          if(t==PAWN){int d=us==1?16:-16,rank=s>>4,to=s+d;
            if(!(to&0x88)&&!sq[to]){if((to>>4)==(us==1?7:0)){for(int pr:{QUEEN,ROOK,BISHOP,KNIGHT})add(s,to,pr);}else{add(s,to);int t2=s+2*d;if(rank==(us==1?1:6)&&!sq[t2])add(s,t2);}}
            for(int df:{-1,1}){int q=to+df;if(q&0x88)continue;if((sq[q]&&sideOf(sq[q])==-us)||q==ep){if((q>>4)==(us==1?7:0)){for(int pr:{QUEEN,ROOK,BISHOP,KNIGHT})add(s,q,pr);}else add(s,q);}}
          } else if(t==KNIGHT){for(int d:kn){int q=s+d;if(!(q&0x88)&&sideOf(sq[q])!=us)add(s,q);}}
          else if(t==KING){for(int d:dirs){int q=s+d;if(!(q&0x88)&&sideOf(sq[q])!=us)add(s,q);} if(us==1&&s==4&&!inCheck(us)){if((castle&WK)&&!sq[5]&&!sq[6]&&!attacked(5,-us)&&!attacked(6,-us))add(4,6);if((castle&WQ)&&!sq[3]&&!sq[2]&&!sq[1]&&!attacked(3,-us)&&!attacked(2,-us))add(4,2);}if(us==-1&&s==116&&!inCheck(us)){if((castle&BK)&&!sq[117]&&!sq[118]&&!attacked(117,-us)&&!attacked(118,-us))add(116,118);if((castle&BQ)&&!sq[115]&&!sq[114]&&!sq[113]&&!attacked(115,-us)&&!attacked(114,-us))add(116,114);}}
          else {int first=t==BISHOP?4:t==ROOK?0:0,last=t==BISHOP?8:t==ROOK?4:8;for(int i=first;i<last;++i){int q=s+dirs[i];while(!(q&0x88)){if(sideOf(sq[q])==us)break;add(s,q);if(sq[q])break;q+=dirs[i];}}}
        }
    }
    void legal(std::vector<Move>& out, bool firstOnly=false, MoveMode mode=MoveMode::All) {
        std::vector<Move> p;pseudo(p,mode);out.clear();out.reserve(p.size());int us=side;
        for(Move m:p){Undo u=make(m,false);bool ok=!inCheck(us);unmake(m,u);if(ok){out.push_back(m);if(firstOnly)return;}}
    }
};

struct ChipOptions {
    bool squareArbitration = true;
    bool repetitionLookahead = true;
    int matingChecks = 1;
    int singularChecks = 1;
    int rootAlternatives = 3;
    int jobNodes = 8000;
    bool extendOpponentHung = false;
};

struct EvalParams {
    int pawn=100, knight=320, bishop=335, rook=500, queen=975;
    int bishopPair=28, doubledPawn=14, isolatedPawn=12, passedPawn=18, rookOpen=16, rookSeventh=18;
    int kingShelter=9, kingAttack=5, centralControl=3, tempo=8, outpost=10, mobility=2;
    int pawnAdvance=3, passedAdvance=3, backwardPawn=8, pawnMajority=4, pinnedPiece=10, semiOpenRook=8;
    bool deepBlueRookFiles=true;
};
struct Options {
    std::string mode="1997", bookFile="data/period-repertoire.book"; bool ownBook=true, diagnostics=false;
    int threads=1, hashMB=64, moveOverhead=30, maxDepth=20;
    uint64_t detNodes=300000, throughput=0;
    std::string extendedBookFile, bookOverrideFile;
    EvalParams eval;
    ChipOptions chip;
    bool historicalExtensions = true;
    bool historicalDraws = true;
    bool threePieceEndgames = true;
    bool rootEvaluation = true;
    bool chipEvaluation = false;
    int chipFastWindow = 0;
    bool logClockReserve = true;
};
static bool parseMove(Board& b,const std::string& text,Move& out);
static std::string moveUci(Move m);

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

    std::string decisiveExtendedMove(Board& board) const {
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
        return eligible && best >= 45 && best - second >= 20 ? moveUci(choice) : std::string{};
    }
};

static int pieceValue(int t,const EvalParams& p){switch(t){case PAWN:return p.pawn;case KNIGHT:return p.knight;case BISHOP:return p.bishop;case ROOK:return p.rook;case QUEEN:return p.queen;default:return 0;}}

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
              bool semiOpen, bool unopposed, const uint32_t* words = nullptr) const {
        if (!enabled) return semiOpen ? (unopposed ? p.rookOpen : p.semiOpenRook) : 0;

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
        const int enemyKingFile = b.king[1 - sideIndex] & 7;
        const bool nearKing = std::abs(file - enemyKingFile) <= 1
            || (file == 0 && enemyKingFile == 2) || (file == 7 && enemyKingFile == 5);
        const bool bothCastled = b.castled[0] != NeitherWing && b.castled[1] != NeitherWing;
        auto read = [&](bool open, int block, bool semi, int rooks) {
            // A promoted third rook shares the two-rook hardware bucket.
            const int address=index(open, block, semi, std::min(2, rooks), centrality);
            const uint32_t raw=words?words[address]:0;
            const Entry entry=words?Entry{int(raw&63),4-int((raw>>6)&3),4-int(raw>>8)}:table[address];
            if (!bothCastled || !nearKing) return entry.base;
            int multiplier = b.castled[0] == b.castled[1] ? entry.sameWing : entry.oppositeWing;
            return entry.base + entry.base * multiplier * phase / 48;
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

static int materialPhase(const Board& b) {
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

#include "chip_evaluation.h"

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
    const int plies = (std::max(0, theirs - 8) + 3) / 4;
    theirs -= plies * 4;
    mine = std::max(0, mine - plies * 4);
    return plies;
}

struct Shared {
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> nodes{0}, hostNodes{0}, chipNodes{0}, chipQnodes{0}, chipProbes{0}, cutoffs{0};
    std::atomic<uint64_t> fastEvaluations{0}, slowEvaluations{0};
    std::atomic<uint64_t> chipMatingChecks{0}, chipSingularChecks{0};
    std::atomic<uint64_t> chipAborts{0}, chipOffsetProbes{0}, chipRootExtensions{0}, chipPawnExtensions{0};
    std::atomic<uint64_t> chipCaptureMode{0}, chipHungExtensions{0};
    std::atomic<uint64_t> threatProbes{0}, envelopeHits{0};
    std::atomic<uint64_t> creditExtensionPlies{0}, creditResearches{0};
    std::atomic<uint64_t> workerTtImports{0};
    std::atomic<uint64_t> dispatchJobs{0}, dispatchBoundRaises{0};
    std::atomic<uint64_t> nearDraws{0}, endgameHits{0};
    std::atomic<int> maxPly{0}, maxHostPly{0}, iterationMaxPly{0};
    std::atomic<int> rootResearches{0};
    std::atomic<bool> rootDropped{false}, timedOut{false}, panicUsed{false};
    Clock::time_point normalDeadline=Clock::time_point::max(), hardDeadline=Clock::time_point::max();
    bool matchClock=false, pondering=false;
    int normalBudgetMs=-1, hardBudgetMs=-1;
    int ponderCreditMs=0;
    std::mutex deadlineMutex;
    std::condition_variable ponderChanged;
    uint64_t nodeLimit=0,rateLimit=0;Clock::time_point started=Clock::now();

    void startClock(Clock::time_point now, int priorSearchMs=0) {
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
        auto decision = matchClockDecision(Clock::now(), normalDeadline, hardDeadline,
                                           !iterationComplete && rootResearches.load() > 0,
                                           !iterationComplete && rootDropped.load());
        if (decision == ClockDecision::Panic) panicUsed.store(true);
        if (decision == ClockDecision::Stop) {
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
    explicit Searcher(const Options& o,Shared* sh,const EvaluationImage* evalImage=nullptr,
                      const chip_eval::Image* config=nullptr):opt(o),shared(sh),rookFiles(o.eval),image(evalImage),chipImage(config){size_t n=std::max<size_t>(1024,size_t(std::max(1,o.hashMB))*1024*1024/sizeof(TTEntry));tt.resize(n);}

    int staticEvaluation(const Board& b) const {
        if (chipImage) return chip_eval::score(b,*chipImage);
        return evaluate(b, opt.eval, rookFiles, image);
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
        if (shared->stop.load(std::memory_order_relaxed)) return true;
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
        if ((clockPoll++ & 127) == 0) return shared->checkClock();
        return shared->stop.load(std::memory_order_relaxed);
    }
    static void raiseMax(std::atomic<int>& maximum, int ply) {
        int seen = maximum.load(std::memory_order_relaxed);
        while (ply > seen && !maximum.compare_exchange_weak(seen, ply, std::memory_order_relaxed)) {}
    }

    void countNode(std::atomic<uint64_t>& counter, int ply) {
        ++localNodes;
        counter.fetch_add(1, std::memory_order_relaxed);
        shared->nodes.fetch_add(1, std::memory_order_relaxed);
        raiseMax(shared->maxPly, ply);
        raiseMax(shared->iterationMaxPly, ply);
    }

    void importWorkerResults(const Searcher& worker) {
        for (const auto& result : worker.workerResults) {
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
        const int positional = displayCp(staticEvaluation(b)) - (chipImage ? chipImage->tempo(b.side<0) : opt.eval.tempo);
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

    std::optional<int> endgameValue(const Board& b, int ply) {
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
            shared->endgameHits.fetch_add(1, std::memory_order_relaxed);
            if (!distance) return drawValue(b);
            const int score = kind == PAWN ? ENDGAME_WIN - scoreCp(distance - 1)
                                          : MATE - ply - (distance - 1);
            return b.side == strong ? score : -score;
        }
        return std::nullopt;
    }

    static int capturedPiece(const Board& b, Move move) {
        if (b.sq[move.to]) return typeOf(b.sq[move.to]);
        if (move.to == b.ep && typeOf(b.sq[move.from]) == PAWN
            && (move.from & 7) != (move.to & 7)) return PAWN;
        return EMPTY;
    }

    int capturePriority(const Board& b, Move move, int victim) const {
        return 100000 + pieceValue(victim, opt.eval) * 16
            - pieceValue(typeOf(b.sq[move.from]), opt.eval);
    }

    static auto chipPriority(const Board& b, Move move) {
        // Hsu gives piece priorities and the square arbitration stages. Use
        // ascending, side-relative square indices where the encoding is unknown.
        auto squarePriority = [&](int square) {
            return 127 - (b.side > 0 ? square : (square ^ 112));
        };
        const int victim = capturedPiece(b, move);
        const int centrality = 14 - std::abs(2 * (move.to & 7) - 7)
                                  - std::abs(2 * (move.to >> 4) - 7);
        // IBM orders noncaptures by centrality. The victim square is
        // arbitrated before choosing an attacker for captures.
        return std::make_tuple(victim, victim ? 0 : centrality, squarePriority(move.to),
                               KING - typeOf(b.sq[move.from]), squarePriority(move.from), move.promo);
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

    std::vector<Move> chipRootMoves(Board& b, int depth, int ply, int extensionBudget) {
        if (!opt.historicalExtensions || !opt.chip.rootAlternatives || depth < 4 || !extensionBudget)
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

    int nullThreatCredit(const Board& b, int ply) {
        Board passed = b;
        passed.side = -passed.side;
        passed.ep = -1;
        ChipJob job{opt.chip.jobNodes > 0 ? opt.chip.jobNodes : -1, false, true};
        const int threat = -staticEvaluation(b) + scoreCp(160);
        shared->threatProbes.fetch_add(1, std::memory_order_relaxed);
        if (!chipAtLeast(passed, 1, threat, ply, 0, {}, chipChecks(), 0, &job)
            || job.aborted || shouldStop()) return 0;
        shared->threatProbes.fetch_add(1, std::memory_order_relaxed);
        bool mate = chipAtLeast(passed, 1, MATE - MAX_PLY, ply, 0, {}, chipChecks(), 0, &job);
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
            bool passed = chipAtLeast(b, depth, threshold, ply, extBudget, previous, chipChecks(), 0, &job);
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

static std::string moveUci(Move m){if(!m)return "0000";std::string s=sqName(m.from)+sqName(m.to);if(m.promo){const char p[]=" pnbrqk";s+=p[m.promo];}return s;}
static bool parseMove(Board& b,const std::string& text,Move& out){std::vector<Move> ms;b.legal(ms);for(Move m:ms)if(moveUci(m)==text){out=m;return true;}return false;}

struct Engine {
    Options opt; Board pos; BookData book;bool bookLoaded=false;std::thread worker; Shared* active=nullptr; std::mutex stateMutex;
    Engine(){pos.setFen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");}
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
                active->stop.store(true);
                active->pondering = false;
                active->ponderChanged.notify_all();
            }
        }
        if (worker.joinable()) worker.join();
    }
    void invalidateBook(){bookLoaded=false;}
    void ponderHit() {
        std::lock_guard<std::mutex> lock(stateMutex);
        if (!active) return;
        std::lock_guard<std::mutex> clockLock(active->deadlineMutex);
        if (!active->pondering) return;
        active->pondering = false;
        if (active->normalBudgetMs >= 0) {
            const auto now = Clock::now();
            const auto alreadySearched = std::chrono::duration_cast<std::chrono::milliseconds>(
                now - active->started).count();
            const int credit = active->matchClock
                ? int(std::min<int64_t>(alreadySearched, active->normalBudgetMs)) : 0;
            active->startClock(now, credit);
        }
        active->ponderChanged.notify_all();
    }
    const BookData* bookData() {
        if (!opt.ownBook) return nullptr;
        if (!bookLoaded) {
            book = BookData{};
            book.load(opt.bookFile, BookData::Role::Repertoire);
            book.load(opt.extendedBookFile, BookData::Role::Extended);
            book.load(opt.bookOverrideFile, BookData::Role::Override);
            bookLoaded = true;
        }
        return &book;
    }
    BookData::Decision bookMove(Board& board) {
        const auto* db = bookData();
        if (!db) return {};
        auto direct = db->directMove(board);
        if (!direct.move.empty()) return direct;
        return {db->decisiveExtendedMove(board), "extended_auto"};
    }
    void setPosition(const std::string& line){stop();std::istringstream in(line);std::string tok;in>>tok;Board b;if(tok=="startpos"){b.setFen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");in>>tok;}else if(tok=="fen"){std::string fen,part;for(int i=0;i<6&&in>>part;++i){if(i)fen+=' ';fen+=part;}if(!b.setFen(fen))return;in>>tok;}if(tok=="moves"){std::string m;while(in>>m){Move mv;if(!parseMove(b,m,mv))break;b.make(mv);}}std::lock_guard<std::mutex>g(stateMutex);pos=b;}
    void go(const std::string& line){stop();Board root;{std::lock_guard<std::mutex>g(stateMutex);root=pos;}bool analysis=line.find("searchmoves")!=std::string::npos||line.find("infinite")!=std::string::npos||line.find("ponder")!=std::string::npos;
        const auto decision = analysis ? BookData::Decision{} : bookMove(root);
        if (!decision.move.empty()) {
            std::cout << "info string opening book\n";
            if (opt.diagnostics)
                std::cout << "info string book_decision source=" << decision.source
                          << " move=" << decision.move << '\n';
            std::cout << "bestmove " << decision.move << std::endl;
            return;
        }
        auto sh=std::make_shared<Shared>();Shared* s=sh.get();{std::lock_guard<std::mutex>g(stateMutex);active=s;}
        std::istringstream in(line);std::vector<std::string> args;std::string tok;while(in>>tok)args.push_back(tok);
        int movetime=-1,wtime=-1,btime=-1,winc=0,binc=0,movestogo=0,depth=0,mate=0;uint64_t nodes=0;bool ponder=false,infinite=false;std::vector<std::string> searchmoves;
        auto isGoWord=[](const std::string& x){return x=="movetime"||x=="wtime"||x=="btime"||x=="winc"||x=="binc"||x=="movestogo"||x=="depth"||x=="mate"||x=="nodes"||x=="infinite"||x=="ponder"||x=="searchmoves";};
        for(size_t i=0;i<args.size();++i){const auto& x=args[i];if(x=="movetime"&&i+1<args.size())movetime=std::stoi(args[++i]);else if(x=="wtime"&&i+1<args.size())wtime=std::stoi(args[++i]);else if(x=="btime"&&i+1<args.size())btime=std::stoi(args[++i]);else if(x=="winc"&&i+1<args.size())winc=std::stoi(args[++i]);else if(x=="binc"&&i+1<args.size())binc=std::stoi(args[++i]);else if(x=="movestogo"&&i+1<args.size())movestogo=std::stoi(args[++i]);else if(x=="depth"&&i+1<args.size())depth=std::stoi(args[++i]);else if(x=="mate"&&i+1<args.size())mate=std::stoi(args[++i]);else if(x=="nodes"&&i+1<args.size())nodes=std::stoull(args[++i]);else if(x=="infinite")infinite=true;else if(x=="ponder")ponder=true;else if(x=="searchmoves"){for(++i;i<args.size()&&!isGoWord(args[i]);++i)searchmoves.push_back(args[i]);if(i<args.size())--i;}}
        const int remain = root.side == 1 ? wtime : btime;
        const int increment = root.side == 1 ? winc : binc;
        s->pondering = ponder;
        s->nodeLimit = nodes;
        if (opt.mode == "Deterministic") {
            s->nodeLimit = nodes ? nodes : opt.detNodes;
        } else if (!infinite && (movetime >= 0 || remain >= 0)) {
            s->matchClock = opt.mode == "1997" && movetime < 0;
            if (movetime >= 0) {
                s->normalBudgetMs = s->hardBudgetMs = std::max(1, movetime - opt.moveOverhead);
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
            if (!ponder) s->startClock(Clock::now());
        }
        if (opt.throughput && opt.mode != "Deterministic") s->rateLimit = opt.throughput;
        int maxd = depth ? std::min(depth, MAX_PLY - 2) : opt.maxDepth;
        if (mate > 0) maxd = std::min(MAX_PLY - 2, mate * 2);
        if (!depth && !mate) {
            if (infinite || ponder || s->matchClock || opt.mode == "Deterministic") maxd = MAX_PLY - 2;
            else if (opt.mode == "1997") maxd = 10;
        }
        const BookData* searchBook=bookData();
        worker=std::thread([this,root,s,maxd,sh,searchmoves,searchBook](){
            Board b=root;Options workerOpt=opt;int threadCount=opt.mode=="Deterministic"?1:std::max(1,opt.threads);workerOpt.hashMB=std::max(1,opt.hashMB/threadCount);
            std::optional<EvaluationImage> image;
            std::optional<chip_eval::Image> config;
            if (workerOpt.chipEvaluation) config.emplace(root,workerOpt.eval,workerOpt.rootEvaluation);
            else if (workerOpt.rootEvaluation) image.emplace(root, workerOpt.eval);
            const auto* legacyImage=image?&*image:nullptr;
            const auto* chipImage=config?&*config:nullptr;
            Searcher se(workerOpt,s,legacyImage,chipImage);std::vector<std::unique_ptr<Searcher>> extra;for(int i=1;i<threadCount;++i)extra.emplace_back(new Searcher(workerOpt,s,legacyImage,chipImage));
            if ((image || config) && workerOpt.diagnostics)
                std::cout << "info string eval_image phase=" << (config?config->rootPhase:image->rootPhase)
                          << " checksum=" << (config?config->checksum:image->checksum) << std::endl;
            Move best{};std::vector<Move> bestPv;auto start=Clock::now();
            std::vector<Move> rootMoves;b.legal(rootMoves);if(!searchmoves.empty())rootMoves.erase(std::remove_if(rootMoves.begin(),rootMoves.end(),[&](Move m){return std::find(searchmoves.begin(),searchmoves.end(),moveUci(m))==searchmoves.end();}),rootMoves.end());if(rootMoves.empty()){s->waitForPonderRelease();std::cout<<"bestmove 0000"<<std::endl;std::lock_guard<std::mutex>g(stateMutex);if(active==s)active=nullptr;return;}
            const uint64_t rootKey = root.hash();
            const uint64_t rootRepetition = b.repetitionHash();
            if (opt.diagnostics && searchBook) {
                for (Move move : rootMoves) {
                    const int bonus = searchBook->bonus(root, move);
                    if (bonus) std::cout << "info string book_offset move=" << moveUci(move)
                                         << " cp=" << bonus << std::endl;
                }
            }
            int previousScore = -INF;
            for (int d = 1; d <= maxd && !se.shouldStop(); ++d) {
                ++se.age;
                s->maxHostPly.store(0);
                s->iterationMaxPly.store(0);
                s->rootDropped.store(false);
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
                    const auto shift = [](int score, int offset) {
                        if (std::abs(score) > MATE_BAND) return score;
                        return std::clamp(score + offset, -MATE_BAND, MATE_BAND);
                    };
                    const int childAlpha = shift(-rootBeta, bonus);
                    const int childBeta = shift(-rootAlpha, bonus);
                    int value = -searcher.search(child, d - 1, childAlpha < childBeta ? childAlpha : -INF,
                                                 childAlpha < childBeta ? childBeta : INF,
                                                 1, 8, move, 0, 0, 0, forcing);
                    RootResult result;
                    if (!s->stop.load()) {
                        result.score = shift(value, bonus);
                        result.pv.push_back(move);
                        result.pv.insert(result.pv.end(), searcher.pv[1].begin(), searcher.pv[1].end());
                    }
                    return result;
                };

                auto research = [&](Searcher& searcher, Move move, int low, int high) {
                    s->rootResearches.fetch_add(1);
                    auto result = evaluateRoot(searcher, move, low, high);
                    if (!result.pv.empty() && result.score > previousScore - PANIC_SCORE_DROP)
                        s->rootDropped.store(false);
                    s->rootResearches.fetch_sub(1);
                    return result;
                };

                const int floor = s->matchClock && best ? previousScore - PANIC_SCORE_DROP : -INF;
                if (floor > -INF) s->rootResearches.fetch_add(1);
                RootResult leader = evaluateRoot(se, rootMoves[0], floor, INF);
                if (floor > -INF) s->rootResearches.fetch_sub(1);
                if (leader.pv.empty()) break;
                if (floor > -INF && leader.score <= floor) {
                    s->rootDropped.store(true);
                    leader = research(se, rootMoves[0], -INF, INF);
                    if (leader.pv.empty()) break;
                }

                // The master handles warm-up iterations. Later iterations
                // dispatch independent root jobs after the first PV move.
                const bool useWorkers = threadCount > 1 && (opt.mode != "1997" || d > 5);
                auto alternative = [&](Searcher& searcher, Move move, int alpha,
                                       const std::atomic<int>* liveAlpha = nullptr) {
                    auto result = evaluateRoot(searcher, move, alpha, alpha + 1);
                    if (!result.pv.empty() && result.score > alpha) {
                        const int floor = liveAlpha ? liveAlpha->load(std::memory_order_relaxed) : alpha;
                        result = research(searcher, move, floor, INF);
                        if (result.score > floor) return result;
                    }
                    return RootResult{};
                };
                if (!useWorkers) {
                    for (size_t i = 1; i < rootMoves.size() && !se.shouldStop(); ++i) {
                        auto result = alternative(se, rootMoves[i], leader.score);
                        if (result.score > leader.score) leader = std::move(result);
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
                        if (result.score > leader.score) leader = std::move(result);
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
                best = leader.pv[0];
                bestPv = std::move(leader.pv);
                previousScore = leader.score;
                uint64_t n = s->nodes.load();
                auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count();
                uint64_t nps = ms > 0 ? n * 1000 / uint64_t(ms) : 0;
                int score = leader.score;
                std::cout << "info depth " << d << " seldepth " << s->maxPly.load() << " score ";
                if (std::abs(score) > MATE_BAND)
                    std::cout << "mate " << (score > 0 ? (MATE-score+1)/2 : -(MATE+score+1)/2);
                else std::cout << "cp " << displayCp(score);
                std::cout << " nodes " << n << " nps " << nps << " time " << ms
                          << " tbhits " << s->endgameHits.load()
                          << " hashfull " << std::min<uint64_t>(1000,n*1000/se.tt.size()) << " pv";
                for (Move move : bestPv) std::cout << ' ' << moveUci(move);
                std::cout << std::endl;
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
                if (s->checkClock(true) || (std::abs(score) > MATE_BAND && MATE-std::abs(score) <= d))
                    break;
            }
            if (config && workerOpt.diagnostics)
                std::cout << "info string chip_eval fast_tests=" << s->fastEvaluations.load()
                          << " slow_tests=" << s->slowEvaluations.load()
                          << " fast_window_cp=" << workerOpt.chipFastWindow << std::endl;
            s->waitForPonderRelease();
            if (opt.diagnostics && s->normalBudgetMs >= 0)
                std::cout << "info string clock normal_ms=" << s->normalBudgetMs
                          << " hard_ms=" << s->hardBudgetMs << " panic=" << s->panicUsed.load()
                          << " timeout=" << s->timedOut.load()
                          << " ponder_credit_ms=" << s->ponderCreditMs << std::endl;
            if (!best) best = rootMoves.front();
            std::cout << "bestmove " << moveUci(best);
            if (bestPv.size() > 1 && bestPv.front() == best)
                std::cout << " ponder " << moveUci(bestPv[1]);
            std::cout << std::endl;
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

int main(int argc,char**argv){using namespace nb;if(argc>1){std::string a=argv[1];if(a=="--perft-suite")return perftSuite()?0:1;if(a=="--search-suite")return searchSuite()?0:1;if(a=="--rook-file-suite")return rookFileSuite()?0:1;if(a=="--search-control-suite")return searchControlSuite()?0:1;if(a=="--draw-endgame-suite")return drawEndgameSuite()?0:1;if(a=="--uci-smoke"){uciSmoke();return 0;}}
    // Build the compact tables before any UCI clock starts.
    threePieceTables();
    Engine e;std::string line;
    while(std::getline(std::cin,line)){line=trim(line);if(line.empty())continue;std::istringstream in(line);std::string cmd;in>>cmd;
      if(cmd=="uci"){std::cout<<"id name NeoBlue\nid author clean-room historical chess reconstruction\noption name Mode type combo default 1997 var 1997 var Unrestricted var Deterministic\noption name Threads type spin default 1 min 1 max 32\noption name Hash type spin default 64 min 1 max 4096\noption name OwnBook type check default true\noption name BookFile type string default data/period-repertoire.book\noption name Extended Book File type string default <empty>\noption name Book Override File type string default <empty>\noption name Historical Draws type check default true\noption name Three Piece Endgames type check default true\noption name Diagnostics type check default false\noption name Log Clock Reserve type check default true\noption name Move Overhead type spin default 30 min 0 max 5000\noption name Deterministic Nodes type spin default 300000 min 1 max 1000000000\noption name Throughput Limit type spin default 0 min 0 max 200000000\noption name Chip Square Arbitration type check default true\noption name Chip Repetition Lookahead type check default true\noption name Chip Opponent Hung Extension type check default false\noption name Chip Mating Checks type spin default 1 min 0 max 4\noption name Chip Singular Checks type spin default 1 min 0 max 4\noption name Pawn Value type spin default 100 min 50 max 200\noption name Knight Value type spin default 320 min 200 max 500\noption name Bishop Value type spin default 335 min 200 max 500\noption name Rook Value type spin default 500 min 300 max 800\noption name Queen Value type spin default 975 min 600 max 1500\noption name Bishop Pair type spin default 28 min 0 max 100\noption name Doubled Pawn type spin default 14 min 0 max 100\noption name Isolated Pawn type spin default 12 min 0 max 100\noption name Passed Pawn type spin default 18 min 0 max 150\noption name Pawn Advance type spin default 3 min 0 max 30\noption name Passed Advance type spin default 3 min 0 max 30\noption name Backward Pawn type spin default 8 min 0 max 100\noption name Pawn Majority type spin default 4 min 0 max 50\noption name Historical Extensions type check default true\noption name Chip Root Alternatives type spin default 3 min 0 max 3\noption name Chip Job Nodes type spin default 8000 min 0 max 1000000\noption name Deep Blue Rook Files type check default true\noption name Root Evaluation Generator type check default true\noption name Chip Evaluation type check default false\noption name Chip Fast Window type spin default 0 min 0 max 400\noption name Rook Open File type spin default 16 min 0 max 100\noption name Rook Seventh type spin default 18 min 0 max 100\noption name Semi Open Rook type spin default 8 min 0 max 100\noption name King Shelter type spin default 9 min 0 max 100\noption name King Attack type spin default 5 min 0 max 100\noption name Pinned Piece type spin default 10 min 0 max 100\noption name Central Control type spin default 3 min 0 max 50\noption name Tempo type spin default 8 min 0 max 50\noption name Outpost type spin default 10 min 0 max 100\noption name Mobility type spin default 2 min 0 max 30\nuciok"<<std::endl;}
      else if(cmd=="isready")std::cout<<"readyok"<<std::endl;
      else if(cmd=="setoption"){std::string rem;std::getline(in,rem);rem=trim(rem);e.stop();auto n=rem.find("name ");if(n!=0)continue;auto v=rem.find(" value ");if(v==std::string::npos&&rem.size()>=6&&rem.compare(rem.size()-6,6," value")==0)v=rem.size()-6;std::string name=trim(rem.substr(5,v==std::string::npos?std::string::npos:v-5));std::string val=v==std::string::npos||v+7>rem.size()?"":trim(rem.substr(v+7));if(val=="<empty>")val.clear();std::string k=lower(name);
        if(k=="mode"){if(val=="1997"||val=="Unrestricted"||val=="Deterministic")e.opt.mode=val;}
        else if(k=="threads")e.opt.threads=std::clamp(std::stoi(val),1,32);else if(k=="hash")e.opt.hashMB=std::clamp(std::stoi(val),1,4096);else if(k=="ownbook")e.opt.ownBook=lower(val)=="true";else if(k=="bookfile"){e.opt.bookFile=val;e.invalidateBook();}else if(k=="extended book file"){e.opt.extendedBookFile=val;e.invalidateBook();}else if(k=="book override file"){e.opt.bookOverrideFile=val;e.invalidateBook();}else if(k=="historical draws")e.opt.historicalDraws=lower(val)=="true";else if(k=="three piece endgames")e.opt.threePieceEndgames=lower(val)=="true";else if(k=="diagnostics")e.opt.diagnostics=lower(val)=="true";else if(k=="log clock reserve")e.opt.logClockReserve=lower(val)=="true";else if(k=="move overhead")e.opt.moveOverhead=std::clamp(std::stoi(val),0,5000);else if(k=="deterministic nodes")e.opt.detNodes=std::max<uint64_t>(1,std::stoull(val));else if(k=="throughput limit")e.opt.throughput=std::stoull(val);
        else if(k=="chip repetition lookahead")e.opt.chip.repetitionLookahead=lower(val)=="true";else if(k=="chip square arbitration")e.opt.chip.squareArbitration=lower(val)=="true";else if(k=="chip opponent hung extension")e.opt.chip.extendOpponentHung=lower(val)=="true";else if(k=="chip mating checks")e.opt.chip.matingChecks=std::clamp(std::stoi(val),0,4);else if(k=="chip singular checks")e.opt.chip.singularChecks=std::clamp(std::stoi(val),0,4);
        else if(k=="pawn value")e.opt.eval.pawn=std::stoi(val);else if(k=="knight value")e.opt.eval.knight=std::stoi(val);else if(k=="bishop value")e.opt.eval.bishop=std::stoi(val);else if(k=="rook value")e.opt.eval.rook=std::stoi(val);else if(k=="queen value")e.opt.eval.queen=std::stoi(val);else if(k=="bishop pair")e.opt.eval.bishopPair=std::stoi(val);else if(k=="doubled pawn")e.opt.eval.doubledPawn=std::stoi(val);else if(k=="isolated pawn")e.opt.eval.isolatedPawn=std::stoi(val);else if(k=="passed pawn")e.opt.eval.passedPawn=std::stoi(val);else if(k=="pawn advance")e.opt.eval.pawnAdvance=std::stoi(val);else if(k=="passed advance")e.opt.eval.passedAdvance=std::stoi(val);else if(k=="backward pawn")e.opt.eval.backwardPawn=std::stoi(val);else if(k=="pawn majority")e.opt.eval.pawnMajority=std::stoi(val);else if(k=="historical extensions")e.opt.historicalExtensions=lower(val)=="true";else if(k=="chip root alternatives")e.opt.chip.rootAlternatives=std::clamp(std::stoi(val),0,3);else if(k=="chip job nodes")e.opt.chip.jobNodes=std::clamp(std::stoi(val),0,1000000);else if(k=="chip evaluation")e.opt.chipEvaluation=lower(val)=="true";else if(k=="chip fast window")e.opt.chipFastWindow=std::clamp(std::stoi(val),0,400);else if(k=="root evaluation generator")e.opt.rootEvaluation=lower(val)=="true";else if(k=="deep blue rook files")e.opt.eval.deepBlueRookFiles=lower(val)=="true";else if(k=="rook open file")e.opt.eval.rookOpen=std::stoi(val);else if(k=="rook seventh")e.opt.eval.rookSeventh=std::stoi(val);else if(k=="semi open rook")e.opt.eval.semiOpenRook=std::stoi(val);else if(k=="king shelter")e.opt.eval.kingShelter=std::stoi(val);else if(k=="king attack")e.opt.eval.kingAttack=std::stoi(val);else if(k=="pinned piece")e.opt.eval.pinnedPiece=std::stoi(val);else if(k=="central control")e.opt.eval.centralControl=std::stoi(val);else if(k=="tempo")e.opt.eval.tempo=std::stoi(val);else if(k=="outpost")e.opt.eval.outpost=std::stoi(val);else if(k=="mobility")e.opt.eval.mobility=std::stoi(val);
      }
      else if(cmd=="ucinewgame"){e.stop();}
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
