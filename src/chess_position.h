#pragma once

#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

namespace nb {

enum Piece : int { EMPTY=0, PAWN=1, KNIGHT=2, BISHOP=3, ROOK=4, QUEEN=5, KING=6 };
enum { WK=1, WQ=2, BK=4, BQ=8 };
enum CastledWing { NeitherWing, KingSide, QueenSide };
struct Move {
    uint8_t from=0, to=0, promo=0;
    bool operator==(const Move& x) const { return from==x.from && to==x.to && promo==x.promo; }
    bool operator!=(const Move& x) const { return !(*this==x); }
    explicit operator bool() const { return from!=to || promo!=0; }
};
inline uint32_t pack(Move m) { return uint32_t(m.from) | (uint32_t(m.to)<<7) | (uint32_t(m.promo)<<14); }
inline Move unpack(uint32_t x) { return Move{uint8_t(x&127),uint8_t((x>>7)&127),uint8_t((x>>14)&7)}; }
inline std::string sqName(int s) { std::string r="a1"; r[0]=char('a'+(s&7)); r[1]=char('1'+(s>>4)); return r; }
inline int parseSq(const std::string& s) { if(s.size()<2||s[0]<'a'||s[0]>'h'||s[1]<'1'||s[1]>'8') return -1; return (s[1]-'1')*16+(s[0]-'a'); }
inline int typeOf(int p) { return std::abs(p); }
inline int sideOf(int p) { return (p>0)-(p<0); }
inline int pieceFromChar(char c) {
    int p=0; switch(char(std::tolower(static_cast<unsigned char>(c)))) {
      case 'p':p=PAWN;break; case 'n':p=KNIGHT;break; case 'b':p=BISHOP;break;
      case 'r':p=ROOK;break; case 'q':p=QUEEN;break; case 'k':p=KING;break; default:return 0;
    }
    return std::isupper(static_cast<unsigned char>(c))?p:-p;
}
inline char charOf(int p) { const char a[]=" PNBRQK"; if(!p)return '.'; char c=a[std::abs(p)]; return p>0?c:char(std::tolower(c)); }

namespace position_keys {

constexpr uint64_t mix(uint64_t value) {
    value+=0x9e3779b97f4a7c15ULL;
    value=(value^(value>>30))*0xbf58476d1ce4e5b9ULL;
    value=(value^(value>>27))*0x94d049bb133111ebULL;
    return value^(value>>31);
}

// Keep the historical hash values, with zero as the contribution of empty squares.
inline constexpr auto pieces=[] {
    std::array<std::array<uint64_t,2*KING+1>,128> keys{};
    for (size_t square=0;square<keys.size();++square) {
        if (square&0x88) continue;
        for (int index=0;index<=2*KING;++index)
            if (index!=KING) keys[square][index]=mix((square+1)*37+uint64_t(index)*8191);
    }
    return keys;
}();

inline constexpr auto castling=[] {
    std::array<uint64_t,16> keys{};
    for (size_t rights=0;rights<keys.size();++rights) keys[rights]=mix(rights+0x123456);
    return keys;
}();

} // namespace position_keys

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
        uint64_t h=0x9e3779b97f4a7c15ULL ^ position_keys::castling[castle];
        for (int rank=0;rank<128;rank+=16)
            for (int square=rank;square<rank+8;++square)
                h^=position_keys::pieces[square][sq[square]+KING];
        if (includeEp && ep>=0 && pawnAttacks(ep,side))
            h^=position_keys::mix(uint64_t(ep&7)+0x9182);
        if (side<0) h^=position_keys::mix(0x7f32aab1ULL);
        return h;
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
    enum class MoveMode { All, CapturesAndPromotions, CapturesPromotionsChecks };

    void pseudo(std::vector<Move>& out, MoveMode mode=MoveMode::All) const {
        out.clear(); const int us=side;
        static const int kn[8]={33,31,18,14,-14,-18,-31,-33};
        static const int dirs[8]={16,-16,1,-1,15,17,-15,-17};
        auto add = [&](int from, int to, int promo=0) {
            const bool enPassant = to == ep && sq[from] == us * PAWN && (from & 7) != (to & 7);
            if (mode != MoveMode::CapturesAndPromotions || promo || sq[to] || enPassant)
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
    void legal(std::vector<Move>& out,std::vector<Move>& pseudoMoves,bool firstOnly,MoveMode mode) {
        pseudo(pseudoMoves,mode);
        out.clear();
        out.reserve(firstOnly?1:pseudoMoves.size());
        const int us=side;
        for (Move move : pseudoMoves) {
            const auto undo=make(move,false);
            const bool keep=mode!=MoveMode::CapturesPromotionsChecks || undo.captured || move.promo || inCheck(-us);
            const bool legal=keep && !inCheck(us);
            unmake(move,undo);
            if (!legal) continue;
            out.push_back(move);
            if (firstOnly) return;
        }
    }
    void legal(std::vector<Move>& out,bool firstOnly=false,MoveMode mode=MoveMode::All) {
        std::vector<Move> pseudoMoves;
        legal(out,pseudoMoves,firstOnly,mode);
    }
};

inline std::string moveUci(Move m){if(!m)return "0000";std::string s=sqName(m.from)+sqName(m.to);if(m.promo){const char p[]=" pnbrqk";s+=p[m.promo];}return s;}
inline bool parseMove(Board& b,const std::string& text,Move& out){std::vector<Move> ms;b.legal(ms);for(Move m:ms)if(moveUci(m)==text){out=m;return true;}return false;}

inline int captureKind(const Board& b, Move move) {
    if (b.sq[move.to]) return typeOf(b.sq[move.to]);
    if (move.to==b.ep && typeOf(b.sq[move.from])==PAWN && (move.from&7)!=(move.to&7)) return PAWN;
    return EMPTY;
}

// A same-colored piece occupies a different square. Castling rights and
// en-passant state must agree before this can represent one reversible move.
inline Move reversibleDisplacement(const Board& earlier,const Board& current) {
    if (earlier.side!=-current.side || earlier.castle!=current.castle || earlier.ep>=0 || current.ep>=0
        || earlier.castled!=current.castled) return {};
    int from=-1,to=-1;
    for (int rank=0;rank<8;++rank) for (int file=0;file<8;++file) {
        const int square=16*rank+file, old=earlier.sq[square], piece=current.sq[square];
        if (old==piece) continue;
        if (!piece && sideOf(old)==earlier.side && typeOf(old)!=PAWN && from<0) from=square;
        else if (!old && sideOf(piece)==earlier.side && to<0) to=square;
        else return {};
    }
    if (from<0 || to<0 || earlier.sq[from]!=current.sq[to]) return {};
    return {uint8_t(from),uint8_t(to)};
}

inline auto chipOrderKey(const Board& b, Move move) {
    const auto squarePriority = [&](int square) { return 127-(b.side>0?square:(square^112)); };
    const int victim=captureKind(b,move);
    const int centrality=14-std::abs(2*(move.to&7)-7)-std::abs(2*(move.to>>4)-7);
    return std::make_tuple(victim,victim?0:centrality,squarePriority(move.to),
                           KING-typeOf(b.sq[move.from]),squarePriority(move.from),move.promo);
}

} // namespace nb
