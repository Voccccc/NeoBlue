// Included inside namespace nb after the board and legacy evaluation definitions.
// Logical layout from Campbell, Hoane & Hsu, Tables 4–5. Family offsets
// and field encodings without published addresses are NeoBlue's address model.
namespace chip_eval {

struct Family {
    const char* name;
    int banks, entries, bits;
};

enum Register {
    Seventh, Bias, BehindPassed, MpinHung, PinSimpleHung, Hung, Xray, PinHung,
    PermanentPinHung, KnightTrap, RookTrap, QueenTrap, Wasted, BishopPair,
    Separated, MissingWing, OppositeBishops, Control, Tempo, RegisterCount
};
constexpr Family registers[] = {
    {"rook_seventh",12,1,8}, {"external_bias",1,1,8}, {"rook_behind_passed",1,1,9},
    {"equal_pin_hung",1,1,7}, {"pin_simple_hung",1,1,8}, {"hung",4,1,7},
    {"xray",2,1,6}, {"pin_hung",1,1,7}, {"permanent_pin_simple_hung",1,1,8},
    {"knight_trap",6,1,8}, {"rook_trap",8,1,8}, {"queen_trap",2,1,8},
    {"wasted_pawns",2,1,6}, {"bishop_pair",2,1,7}, {"separated_passed",2,1,8},
    {"missing_wing",2,1,10}, {"opposite_bishops",2,1,6}, {"evaluation_control",2,1,32},
    {"side_to_move",2,1,4}
};

enum Table {
    Multiple, MinorWeak, SelfBlock, OpponentBlock, BackBlock, Pinned, Mobility,
    Structure, Passed, JointSignature, RookFiles, Bishops, Storm, Shelter,
    Development, TrappedBishop, Signature, Contempt, Placement, TableCount
};
constexpr Family tables[] = {
    {"multiple_pawns",2,80,8}, {"minor_on_weak",2,192,12}, {"self_block",2,320,5},
    {"opponent_block",2,128,4}, {"back_block",2,160,5}, {"pinned",2,128,8},
    {"mobility",8,128,9}, {"pawn_structure",2,160,32}, {"passed_pawns",2,320,32},
    {"joint_signature",1,256,8}, {"rooks_on_files",2,192,10}, {"bishops",4,128,11},
    {"pawn_storm",2,128,18}, {"pawn_shelter",2,384,14}, {"development",1,256,9},
    {"trapped_bishop",1,128,8}, {"signature",2,128,20}, {"contempt",1,256,8},
    {"piece_placement",1,1024,10}
};

template <size_t N>
constexpr std::array<int,N+1> offsets(const Family (&families)[N]) {
    std::array<int,N+1> result{};
    for (size_t i = 0; i < N; ++i)
        result[i+1] = result[i] + families[i].banks * families[i].entries;
    return result;
}
constexpr auto registerOffset = offsets(registers);
constexpr auto tableOffset = offsets(tables);
static_assert(registerOffset.back() == 54 && tableOffset.back() == 8096);

inline uint32_t mask(int bits) { return bits == 32 ? UINT32_MAX : (uint32_t(1) << bits) - 1; }
inline uint32_t signedWord(int value, int bits) {
    if (bits == 32) return uint32_t(value);
    const int range = 1 << (bits-1);
    return uint32_t(std::clamp(value, -range, range-1)) & mask(bits);
}
inline int signedValue(uint32_t value, int bits) {
    const int64_t sign = int64_t(1) << (bits-1);
    return int((int64_t(value) ^ sign) - sign);
}
inline int squareIndex(int square) { return (square >> 4)*8 + (square & 7); }
inline int fileClass(int square) { const int file = square & 7; return std::min(file, 7-file); }
inline int relativeRank(int square, int side) { return side ? 7-(square >> 4) : square >> 4; }
inline int sideSign(int side) { return side == 0 ? 1 : -1; }
constexpr int knightSteps[] = {33,31,18,14,-14,-18,-31,-33};
constexpr int rays[] = {16,-16,1,-1,15,17,-15,-17};

struct Pieces {
    std::array<std::array<int,KING+1>,2> count{}, locationXor{};
    std::array<std::array<int,8>,2> pawns{};
    int phase = 0;
    explicit Pieces(const Board& board) {
        for (int rank = 0; rank < 8; ++rank) for (int file = 0; file < 8; ++file) {
            const int square = rank*16+file, piece = board.sq[square];
            if (!piece) continue;
            const int side = piece < 0, type = typeOf(piece);
            ++count[side][type];
            locationXor[side][type] ^= square;
            if (type == PAWN) ++pawns[side][file];
        }
        for (const auto& side : count)
            phase += side[KNIGHT]+side[BISHOP]+2*side[ROOK]+4*side[QUEEN];
        phase = std::min(24, phase);
    }
    int signature(int side) const {
        const auto& c = count[side];
        return int(bool(c[KNIGHT])) | (int(bool(c[BISHOP]))<<1) | (int(bool(c[ROOK]))<<2)
            | (int(bool(c[QUEEN]))<<3) | (int(c[BISHOP]>=2)<<4) | (int(c[ROOK]>=2)<<5)
            | (int(bool(c[PAWN]))<<6);
    }
};

struct Scales { int king, pawns, passers; };

class Image {
    std::array<uint32_t,54> reg{};
    std::array<uint32_t,8096> ram{};
    void set(Register family, int bank, int value) { reg[registerOffset[family]+bank] = signedWord(value, registers[family].bits); }
    void set(Table family, int bank, int address, int value) {
        ram[tableOffset[family]+bank*tables[family].entries+address] = signedWord(value,tables[family].bits);
    }
    std::array<std::pair<const char*,int>,23> generatorInputs() const {
        const auto& p=weights;
        return {{{"pawn",p.pawn},{"knight",p.knight},{"bishop",p.bishop},{"rook",p.rook},{"queen",p.queen},
            {"bishop_pair",p.bishopPair},{"doubled_pawn",p.doubledPawn},{"isolated_pawn",p.isolatedPawn},
            {"passed_pawn",p.passedPawn},{"rook_open",p.rookOpen},{"rook_seventh",p.rookSeventh},
            {"king_shelter",p.kingShelter},{"king_attack",p.kingAttack},{"central_control",p.centralControl},
            {"tempo",p.tempo},{"outpost",p.outpost},{"mobility",p.mobility},{"pawn_advance",p.pawnAdvance},
            {"passed_advance",p.passedAdvance},{"backward_pawn",p.backwardPawn},{"pawn_majority",p.pawnMajority},
            {"pinned_piece",p.pinnedPiece},{"semi_open_rook",p.semiOpenRook}}};
    }
public:
    const EvalParams weights;
    const int rootPhase, rootSide;
    const RookFileTable rookModel;
    std::array<Scales,25> scales{};
    uint64_t checksum = 14695981039346656037ULL;

    Image(const Board& root, const EvalParams& p, bool contextual = true)
        : weights(p), rootPhase(contextual ? materialPhase(root) : 24), rootSide(root.side), rookModel(p) {
        for (int phase = 0; phase <= 24; ++phase)
            scales[phase] = {phase, 12+phase/2, 36-phase/2};
        set(BehindPassed,0,p.passedPawn/2);
        set(MpinHung,0,p.pinnedPiece/3); set(PinSimpleHung,0,p.pinnedPiece/3);
        set(PinHung,0,p.pinnedPiece/2); set(PermanentPinHung,0,p.pinnedPiece/3);
        for (int bank=0; bank<4; ++bank) set(Hung,bank,p.pinnedPiece*(bank+1)/3);
        for (int side=0; side<2; ++side) {
            set(Xray,side,p.mobility);
            set(BishopPair,side,p.bishopPair);
            set(Separated,side,p.passedPawn/2);
            set(MissingWing,side,p.pawnMajority);
            set(OppositeBishops,side,6);
            // Tempo is an unsigned magnitude (four model bits).
            reg[registerOffset[Tempo]+side] = uint32_t(std::clamp(p.tempo,0,15));
            set(Wasted,side,p.backwardPawn/2);
            set(QueenTrap,side,p.pinnedPiece);
            for (int i=0; i<3; ++i) set(KnightTrap,side*3+i,p.pinnedPiece*(i+1)/2);
            for (int i=0; i<4; ++i) set(RookTrap,side*4+i,p.pinnedPiece*(i+1)/2);
            for (int i=0; i<6; ++i) set(Seventh,side*6+i,p.rookSeventh*(2+i/3+i%3)/2);
        }

        for (int file=0; file<8; ++file) for (int rank=0; rank<8; ++rank) {
            const int square=rank*16+file, slot=squareIndex(square);
            const int center=fileClass(square)+std::min(rank,7-rank);
            for (int side=0; side<2; ++side) for (int piece=PAWN; piece<=KING; ++piece) {
                const int rel=relativeRank(square,side);
                if (piece==PAWN && (rel==0 || rel==7)) continue;
                int value=pieceValue(piece,p);
                if (piece==PAWN) value += (rel-1)*p.pawnAdvance;
                if (piece==KNIGHT || piece==BISHOP) value += center*p.centralControl*(72+rootPhase)/96;
                ram[tableOffset[Placement]+(side*8+piece)*64+slot] =
                    uint32_t(std::clamp(value,0,1023));
            }
            for (int level=0; level<16; ++level) {
                const int control=level<8 ? level-7 : level-8;
                set(Mobility,file,rank*16+level,control*p.mobility*(4+center)/16);
            }
        }

        const bool rootHasQueens = !contextual || std::find(root.sq.begin(),root.sq.end(),QUEEN)!=root.sq.end()
            || std::find(root.sq.begin(),root.sq.end(),-QUEEN)!=root.sq.end();
        for (int side=0; side<2; ++side) {
            for (int i=0; i<80; ++i) {
                const int profile=i/16;
                set(Multiple,side,i,-(p.doubledPawn*(1+(i/4)%2)+(profile<=1?p.isolatedPawn/2:0))/2);
            }
            for (int i=0; i<192; ++i) {
                const int flags=i%4, centrality=(i/4)%4;
                set(MinorWeak,side,i,p.outpost*(2+centrality+2*(flags&1)-(flags>>1)+(i/96==0))/8);
                ram[tableOffset[RookFiles]+side*192+i]=rookModel.packed(i);
            }
            for (int i=0; i<320; ++i) {
                set(SelfBlock,side,i,-p.mobility*(1+i/64)/2);
                const int rank=(i%32)/4, kind=i/32;
                set(Passed,side,i,p.passedPawn+rank*p.passedAdvance/2
                    +(kind%3)*p.passedAdvance/2+(kind/3==1?p.passedAdvance:0)
                    -(kind/3==2?p.passedAdvance:0));
            }
            for (int i=0; i<160; ++i) {
                set(BackBlock,side,i,-p.mobility*(1+i/32)/2);
                const int penalties[] = {0,-p.isolatedPawn,-p.backwardPawn,p.pawnAdvance,p.pawnMajority};
                set(Structure,side,i,penalties[i/32]);
            }
            for (int i=0; i<128; ++i) {
                set(OpponentBlock,side,i,-p.mobility*(1+i/64)/2);
                set(Pinned,side,i,p.pinnedPiece*(1+(i>>5)+((i>>3)&3))/3);
                set(Storm,side,i,-p.kingAttack*std::max(0,(i%8)/2+int(bool(i&8))-int(bool(i&16)))
                    *(rootHasQueens?2:1)/4);
                const bool queenKnight=(i&9)==9, queenBishop=(i&10)==10;
                set(Signature,side,i,queenKnight && !queenBishop?p.mobility:0);
            }
            for (int i=0; i<384; ++i) {
                const int gap=(i/8)%8, fileGroup=i/64;
                set(Shelter,side,i,gap==0?-p.kingShelter/2:p.kingShelter*(8-gap)*(7-fileGroup)/48);
            }
        }
        for (int i=0; i<128; ++i) {
            for (int bank=0; bank<4; ++bank)
                set(Bishops,bank,i,p.mobility*((i%8)+((i>>3)&3)+(i>>5))/2);
            set(TrappedBishop,0,i,-p.pinnedPiece*(1+(i>>6))/2);
        }
        for (int i=0; i<256; ++i) {
            const int white=i/16, black=i%16;
            const auto majorMinor=[](int s) { return int(bool(s&8)&&bool(s&1)&&!(s&2)); };
            set(JointSignature,0,i,(majorMinor(white)-majorMinor(black))*p.mobility);
            set(Development,0,i,((i%16)-(i/16))*p.mobility*(rootPhase+8)/32);
        }
        if (p.drawPreference)
            for (int address=0;address<tables[Contempt].entries;++address)
                set(Contempt,0,address,p.drawPreference);
        updateChecksum();
    }

    void updateChecksum() {
        checksum = 14695981039346656037ULL;
        for (uint32_t word : reg) checksum = (checksum ^ word)*1099511628211ULL;
        for (uint32_t word : ram) checksum = (checksum ^ word)*1099511628211ULL;
        for (const auto& value : scales)
            for (int word : {value.king,value.pawns,value.passers}) checksum = (checksum ^ word)*1099511628211ULL;
        for (const auto& input : generatorInputs()) checksum = (checksum ^ uint32_t(input.second))*1099511628211ULL;
        checksum = (checksum ^ uint32_t(weights.deepBlueRookFiles))*1099511628211ULL;
        if (weights.historicalInteractions) checksum=(checksum^2u)*1099511628211ULL;
        const auto contempt=ram.begin()+tableOffset[Contempt];
        if (std::any_of(contempt,contempt+tables[Contempt].entries,[](auto word){return word!=0;}))
            checksum=(checksum^uint32_t(rootSide))*1099511628211ULL;
    }

    bool writeRegister(const std::string& name, int bank, uint32_t value) {
        for (int id=0; id<RegisterCount; ++id) {
            const auto& family=registers[id];
            if (family.name!=name) continue;
            if (bank<0 || bank>=family.banks || value>mask(family.bits)) return false;
            reg[registerOffset[id]+bank]=value;
            updateChecksum();
            return true;
        }
        return false;
    }

    bool writeTable(const std::string& name, int bank, int address, uint32_t value) {
        for (int id=0; id<TableCount; ++id) {
            const auto& family=tables[id];
            if (family.name!=name) continue;
            if (bank<0 || bank>=family.banks || address<0 || address>=family.entries
                || value>mask(family.bits)) return false;
            ram[tableOffset[id]+bank*family.entries+address]=value;
            updateChecksum();
            return true;
        }
        return false;
    }

    int read(Register family, int bank=0) const { return signedValue(reg[registerOffset[family]+bank],registers[family].bits); }
    int read(Table family, int bank, int address) const {
        const int bits=tables[family].bits;
        const int value=signedValue(ram[tableOffset[family]+bank*tables[family].entries+address],bits);
        // These families have unpublished packed output fields. The scalar
        // software model keeps the raw word and limits its adder contribution.
        return bits==32?std::clamp(value,-32768,32767):value;
    }
    int tempo(int side) const { return int(reg[registerOffset[Tempo]+side]); }
    int placement(int side, int type, int square) const {
        return int(ram[tableOffset[Placement]+(side*8+type)*64+squareIndex(square)]);
    }
    const uint32_t* rookEntries(int side) const { return ram.data()+tableOffset[RookFiles]+side*192; }
    void dump(std::ostream& out) const {
        out << "info string config_begin layout=logical registers=54 entries=8096 phase=" << rootPhase
            << " checksum=" << checksum << '\n';
        out << "info string config_inputs rook_file_model=" << weights.deepBlueRookFiles;
        for (const auto& [name,value] : generatorInputs()) out << ' ' << name << '=' << value;
        out << '\n';
        for (int id=0; id<RegisterCount; ++id) for (int bank=0; bank<registers[id].banks; ++bank)
            out << "info string config_register family=" << registers[id].name << " bank=" << bank
                << " bits=" << registers[id].bits << " raw=" << reg[registerOffset[id]+bank] << '\n';
        for (int id=0; id<TableCount; ++id) for (int bank=0; bank<tables[id].banks; ++bank) {
            out << "info string config_table family=" << tables[id].name << " bank=" << bank
                << " bits=" << tables[id].bits << " raw=";
            for (int address=0; address<tables[id].entries; ++address) {
                if (address) out << ',';
                out << ram[tableOffset[id]+bank*tables[id].entries+address];
            }
            out << '\n';
        }
        for (int phase=0; phase<=24; ++phase)
            out << "info string config_phase index=" << phase << " king=" << scales[phase].king
                << " pawns=" << scales[phase].pawns << " passers=" << scales[phase].passers << " divisor=24\n";
        out << "info string config_end" << std::endl;
    }
};

struct Breakdown {
    std::array<int,RegisterCount> reg{};
    std::array<int,TableCount> ram{};
    int material=0, pawnRace=0, kingPressure=0, pawnMajority=0, oppositeReduction=0;
    int fast=0, total=0;
    int rookKingPressure=0;
    void dump(std::ostream& out, const Board& leaf, const Image& image, const Pieces& pieces) const {
        out << "info string eval_begin perspective=white leaf_phase=" << pieces.phase << " root_phase="
            << image.rootPhase << " checksum=" << image.checksum << '\n';
        for (int side=0; side<2; ++side) {
            out << "info string eval_material_state side=" << (side?"black":"white")
                << " signature=" << pieces.signature(side) << " counts=";
            for (int type=PAWN; type<=KING; ++type) out << (type==PAWN?"":",") << pieces.count[side][type];
            out << " square_xors=";
            for (int type=PAWN; type<=KING; ++type) out << (type==PAWN?"":",") << pieces.locationXor[side][type];
            out << '\n';
        }
        for (int i=0; i<RegisterCount; ++i)
            out << "info string eval_component family=" << registers[i].name << " cp=" << reg[i] << '\n';
        for (int i=0; i<TableCount; ++i)
            out << "info string eval_component family=" << tables[i].name << " cp=" << ram[i] << '\n';
        out << "info string eval_extra material=" << material << " pawn_race=" << pawnRace
            << " king_pressure=" << kingPressure << " pawn_majority=" << pawnMajority
            << " rook_king_pressure=" << rookKingPressure
            << " opposite_bishop_reduction=" << oppositeReduction << '\n';
        out << "info string eval_end fast=" << fast << " slow=" << total-fast << " total=" << total
            << " side_to_move=" << total*leaf.side << std::endl;
    }
};

struct Attacks {
    struct Square { unsigned types=0; int pressure=0; std::array<uint8_t,KING+1> count{}; };
    std::array<std::array<Square,128>,2> on{};
    explicit Attacks(const Board& board) {
        for (int rank=0; rank<8; ++rank) for (int file=0; file<8; ++file) {
            const int from=rank*16+file, piece=board.sq[from];
            if (!piece) continue;
            const int side=piece<0, type=typeOf(piece);
            auto visit=[&](int to) {
                if (to&0x88) return false;
                auto& square=on[side][to];
                square.types |= 1u<<type;
                ++square.count[type];
                square.pressure += type==PAWN ? 3 : type<=BISHOP ? 2 : 1;
                return board.sq[to]==EMPTY;
            };
            if (type==PAWN) {
                const int ahead=from+sideSign(side)*16;
                visit(ahead-1); visit(ahead+1);
            } else if (type==KNIGHT) {
                for (int step : knightSteps) visit(from+step);
            } else {
                for (int ray=type==BISHOP?4:0; ray<(type==ROOK?4:8); ++ray)
                    for (int to=from+rays[ray]; visit(to) && type!=KING; to+=rays[ray]) {}
            }
        }
    }
    bool has(int side, int square, int type) const { return on[side][square].types & (1u<<type); }
    bool any(int side, int square) const { return on[side][square].types!=0; }
    int level(int square) const {
        const int balance=std::clamp(on[0][square].pressure-on[1][square].pressure,-7,7);
        return balance+(balance<=0?7:8);
    }
};

inline int distance(int a, int b) {
    return std::max(std::abs((a&7)-(b&7)),std::abs((a>>4)-(b>>4)));
}

inline bool opposingPawnAhead(const Board& board, int square, int side, int width) {
    const int file=square&7, step=sideSign(side);
    for (int rank=(square>>4)+step; rank>=0 && rank<8; rank+=step)
        for (int f=std::max(0,file-width); f<=std::min(7,file+width); ++f)
            if (board.sq[rank*16+f]==-step*PAWN) return true;
    return false;
}

inline bool pawnLever(const Board& board, int square, int side) {
    const int ahead=square+16*sideSign(side);
    for (int to : {ahead-1,ahead+1})
        if (!(to&0x88) && board.sq[to]==-sideSign(side)*PAWN) return true;
    return false;
}

inline int raceTime(const Board& board, int square, int side) {
    const int sign=sideSign(side), step=16*sign, rank=relativeRank(square,side);
    if (opposingPawnAhead(board,square,side,1)) return 8;
    const int promotion=(side?0:112)+(square&7), turn=board.side==sign?0:1;
    int moves=0;
    int first=square+step;
    if (rank==1 && !board.sq[first] && !board.sq[first+step]) first+=step;
    for (int target=first; !(target&0x88); target+=step) {
        ++moves;
        if (board.sq[target] || distance(board.king[1-side],target)<=moves-1+turn) return 8;
        if (target==promotion) return moves;
    }
    return 8;
}

static Breakdown fast(const Board& board, const Image& image, const Pieces& pieces) {
    Breakdown delta;
    std::array<int,2> race{8,8};
    const bool purePawns=pieces.phase==0 && pieces.count[0][PAWN]+pieces.count[1][PAWN]>1;
    for (int rank=0; rank<8; ++rank) for (int file=0; file<8; ++file) {
        const int square=rank*16+file, piece=board.sq[square];
        if (!piece) continue;
        const int side=piece<0, sign=sideSign(side), type=typeOf(piece);
        const int nominal=std::clamp(pieceValue(type,image.weights),0,1023);
        const int value=image.placement(side,type,square);
        delta.material+=sign*nominal;
        delta.ram[Placement]+=sign*(value-nominal);
        if (purePawns && type==PAWN) race[side]=std::min(race[side],raceTime(board,square,side));
    }
    for (int side=0; side<2; ++side) {
        if (pieces.count[side][BISHOP]>=2)
            delta.reg[BishopPair]+=sideSign(side)*image.read(BishopPair,side);
        delta.ram[Signature]+=sideSign(side)*image.read(Signature,side,pieces.signature(side));
        if (race[side]+(board.side==sideSign(side)?0:1)<race[1-side])
            delta.pawnRace+=sideSign(side)*2*image.weights.passedPawn;
    }
    delta.ram[JointSignature]=image.read(JointSignature,0,(pieces.signature(0)&15)*16+(pieces.signature(1)&15));
    delta.reg[Tempo]=board.side*image.tempo(board.side<0);
    delta.fast=delta.material+delta.ram[Placement]+delta.ram[JointSignature]+delta.ram[Signature]
        +delta.reg[BishopPair]+delta.reg[Tempo]+delta.pawnRace;
    delta.total=delta.fast;
    return delta;
}

struct PawnState {
    std::array<int,2> left{8,8}, right{-1,-1};
};

static void evaluatePawns(const Board& board, const Image& image, const Pieces& pieces,
                          const Attacks& attacks, Breakdown& delta, PawnState& passers) {
    const auto scale=image.scales[pieces.phase];
    for (int side=0; side<2; ++side) {
        const int sign=sideSign(side);
        for (int file=0; file<8; ++file) {
            if (!pieces.pawns[side][file]) continue;
            const int adjacent=(file?pieces.pawns[side][file-1]:0)+(file<7?pieces.pawns[side][file+1]:0);
            const int centrality=std::min(file,7-file);
            bool countedMultiple=false;
            for (int rel=1; rel<=6; ++rel) {
                const int square=(side?7-rel:rel)*16+file;
                if (board.sq[square]!=sign*PAWN) continue;
                const int address=rel*4+centrality, ahead=square+sign*16;
                const bool opposed=opposingPawnAhead(board,square,side,0);
                const bool passed=!opposingPawnAhead(board,square,side,1);
                const bool support=attacks.has(side,square,PAWN);
                const bool duo=(file && board.sq[square-1]==sign*PAWN)
                    || (file<7 && board.sq[square+1]==sign*PAWN);
                const bool backward=!support && !duo && !passed && attacks.has(1-side,ahead,PAWN);
                if (pieces.pawns[side][file]>1 && !countedMultiple) {
                    const int profile=backward?0:!adjacent?1:duo?4:support?3:2;
                    const int idx=((profile*2+int(opposed))*2+int(pieces.pawns[side][file]>2))*4+centrality;
                    delta.ram[Multiple]+=sign*image.read(Multiple,side,idx)*scale.pawns/24;
                    countedMultiple=true;
                }
                const int structure=!adjacent?1:backward?2:duo?3:support?4:0;
                delta.ram[Structure]+=sign*image.read(Structure,side,structure*32+address)*scale.pawns/24;
                if (!passed) continue;
                passers.left[side]=std::min(passers.left[side],file);
                passers.right[side]=std::max(passers.right[side],file);
                const int lane=board.sq[ahead]?2:attacks.any(1-side,ahead)?1:0;
                const int kind=(support?3:duo?6:0)+lane;
                delta.ram[Passed]+=sign*image.read(Passed,side,kind*32+address)*scale.passers/24;
                for (int behind=square-sign*16; !(behind&0x88); behind-=sign*16) {
                    if (!board.sq[behind]) continue;
                    if (board.sq[behind]==sign*ROOK) delta.reg[BehindPassed]+=sign*image.read(BehindPassed);
                    break;
                }
            }
        }
        if (passers.right[side]-passers.left[side]>=3 && pieces.count[0][BISHOP]==1
            && pieces.count[1][BISHOP]==1 && !pieces.count[0][KNIGHT] && !pieces.count[1][KNIGHT]) {
            const int a=pieces.locationXor[0][BISHOP], b=pieces.locationXor[1][BISHOP];
            if (((a+(a>>4))^(b+(b>>4)))&1) delta.reg[Separated]+=sign*image.read(Separated,side);
        }
    }
    for (int wing : {0,4}) {
        int count[2]={}, occupied[2]={};
        for (int file=wing; file<wing+4; ++file) for (int side=0; side<2; ++side) {
            count[side]+=pieces.pawns[side][file];
            occupied[side]+=pieces.pawns[side][file]!=0;
        }
        for (int side=0; side<2; ++side) {
            const int sign=sideSign(side), opponent=1-side;
            if (count[side]>count[opponent] && occupied[side]>occupied[opponent])
                delta.pawnMajority+=sign*image.weights.pawnMajority;
            if (count[side]>count[opponent] && occupied[side]<=occupied[opponent])
                delta.reg[Wasted]-=sign*image.read(Wasted,side)*scale.pawns/24;
        }
    }
}

static int countSafe(const Board& board, const Attacks& attacks, int square, int side, int type) {
    const unsigned cheaper=(1u<<type)-2u;
    const int sign=sideSign(side);
    auto safe=[&](int to) {
        return !(to&0x88) && sideOf(board.sq[to])!=sign && !(attacks.on[1-side][to].types&cheaper);
    };
    int moves=0;
    if (type==KNIGHT) {
        for (int step : knightSteps) moves+=safe(square+step);
    } else {
        for (int ray=type==BISHOP?4:0; ray<(type==ROOK?4:8); ++ray)
            for (int to=square+rays[ray]; !(to&0x88); to+=rays[ray]) {
                moves+=safe(to);
                if (board.sq[to]) break;
            }
    }
    return moves;
}

static void evaluatePieces(const Board& board, const Image& image, const Attacks& attacks,
                           const Pieces& pieces, Breakdown& delta) {
    int onSeventh[2]={};
    for (int file=0; file<8; ++file) for (int rank=0; rank<8; ++rank) {
        const int square=rank*16+file, piece=board.sq[square], type=typeOf(piece);
        delta.ram[Mobility]+=image.read(Mobility,file,rank*16+attacks.level(square));
        if (type<KNIGHT || type>KING) continue;
        const int side=piece<0, sign=sideSign(side), enemy=1-side, rel=relativeRank(square,side);
        if ((type==KNIGHT || type==BISHOP) && rel>=3 && rel<=6
            && !attacks.has(enemy,square,PAWN) && !opposingPawnAhead(board,square,side,1)) {
            const int ahead=square+sign*16;
            const int flags=int(attacks.has(side,square,PAWN))+2*int(board.sq[ahead]==sign*PAWN);
            const int index=((type==BISHOP?6:0)+rel-1)*16+fileClass(square)*4+flags;
            delta.ram[MinorWeak]+=sign*image.read(MinorWeak,side,index);
        }
        if (type==KING) continue;
        const int safe=countSafe(board,attacks,square,side,type);
        const bool threatened=attacks.any(enemy,square);
        if (type==KNIGHT && safe<=1 && (threatened || fileClass(square)==0))
            delta.reg[KnightTrap]-=sign*image.read(KnightTrap,side*3+(safe==0?2:0)+int(safe && threatened));
        if (type==QUEEN && !safe) delta.reg[QueenTrap]-=sign*image.read(QueenTrap,side);
        if (type==ROOK) {
            if (rel==6) ++onSeventh[side];
            if (safe<=1 && (threatened || rel==0))
                delta.reg[RookTrap]-=sign*image.read(RookTrap,side*4+2*int(!safe)+int(threatened));
        }
        if (type==BISHOP && safe<=1 && threatened)
            delta.ram[TrappedBishop]+=sign*image.read(TrappedBishop,0,squareIndex(square)+64*int(!safe));
        if (type<BISHOP) continue;
        for (int ray=type==BISHOP?4:0; ray<(type==ROOK?4:8); ++ray) {
            const int step=rays[ray];
            int reach=0, targets=0, transparent=0, screened=0;
            for (int to=square+step; !(to&0x88); to+=step) {
                const int blocker=board.sq[to];
                if (!blocker) { ++reach; continue; }
                if (sideOf(blocker)==-sign) {
                    if (screened) delta.reg[Xray]+=sign*image.read(Xray,side);
                    ++targets;
                }
                if (type!=BISHOP) {
                    if (sideOf(blocker)==sign && !screened++) continue;
                    break;
                }
                if (blocker==sign*PAWN) {
                    const int doubled=pieces.pawns[side][to&7]>1;
                    const bool lever=pawnLever(board,to,side);
                    const int bank=lever?0:doubled?4:1+std::min(2,reach);
                    delta.ram[SelfBlock]+=sign*image.read(SelfBlock,side,bank*64+squareIndex(to));
                    if (doubled) delta.ram[BackBlock]+=sign*image.read(BackBlock,side,
                        bank*32+relativeRank(to,side)*4+fileClass(to));
                    if (lever && !transparent++) { ++reach; ++screened; continue; }
                }
                if (blocker==-sign*PAWN)
                    delta.ram[OpponentBlock]+=sign*image.read(OpponentBlock,side,
                        64*int(attacks.has(enemy,to,PAWN))+squareIndex(to));
                if (sideOf(blocker)==sign && !screened++) continue;
                break;
            }
            if (type==BISHOP) {
                const int nearKing=distance(square,board.king[enemy])<=3;
                const int idx=std::min(7,reach)+8*std::min(3,targets+nearKing)+32*std::min(3,transparent);
                delta.ram[Bishops]+=sign*image.read(Bishops,side*2+(std::abs(step)==17?0:1),idx);
            }
        }
    }
    for (int side=0; side<2; ++side) {
        const int sign=sideSign(side), enemy=1-side;
        if (onSeventh[side]) {
            const int king=board.king[enemy], absolute=relativeRank(king,side)==7;
            bool trapped=absolute;
            const int ahead=king-16*sign;
            for (int to : {ahead-1,ahead,ahead+1})
                if (!(to&0x88) && sideOf(board.sq[to])!= -sign && !attacks.any(side,to)) trapped=false;
            const int profile=!absolute?0:trapped?1:2;
            delta.reg[Seventh]+=sign*image.read(Seventh,side*6+3*int(onSeventh[side]>=2)+profile);
        }
        for (int file=0; file<8; ++file) if (pieces.count[side][ROOK]) {
            bool rook=false;
            for (int rank=0; rank<8; ++rank) rook|=board.sq[rank*16+file]==sign*ROOK;
            if (rook) delta.ram[RookFiles]+=sign*image.rookModel.score(board,image.weights,
                image.weights.historicalInteractions?0:pieces.phase,
                side,file,!pieces.pawns[side][file],!pieces.pawns[enemy][file],image.rookEntries(side));
        }
    }
}

static int lowestAttacker(const Attacks& attacks, int side, int target) {
    for (int type=PAWN; type<=KING; ++type) if (attacks.has(side,target,type)) return type;
    return EMPTY;
}

static bool losesMaterial(const Attacks& attacks, const EvalParams& weights, int side,
                          int square, int victim, bool absolutePin=false) {
    auto attackers=attacks.on[1-side][square].count;
    const auto& defenders=attacks.on[side][square].count;
    int first=PAWN, reply=PAWN;
    while (first<KING && !attackers[first]) ++first;
    if (first==KING) return false;
    --attackers[first];
    while (reply<KING && !defenders[reply]) ++reply;
    int third=PAWN;
    while (third<KING && !attackers[third]) ++third;
    const int exchange=reply==KING ? 0 : std::max(0,pieceValue(first,weights)
        -(third==KING ? 0 : pieceValue(reply,weights)));
    return pieceValue(victim,weights)>exchange || (absolutePin && !exchange);
}

static void evaluatePins(const Board& board, const Image& image, const Attacks& attacks,
                         Breakdown& delta) {
    for (int rank=0; rank<8; ++rank) for (int file=0; file<8; ++file) {
        const int target=16*rank+file, piece=board.sq[target], type=typeOf(piece);
        if (type<=PAWN || type==KING) continue;
        const int side=piece<0, sign=sideSign(side), enemy=1-side;
        const int attacker=lowestAttacker(attacks,enemy,target);
        const bool defended=attacks.any(side,target);
        const bool simplyHung=attacker && (!defended || attacker<type);
        const bool hung=simplyHung && losesMaterial(attacks,image.weights,side,target,type);
        if (hung) delta.reg[Hung]-=sign*image.read(Hung,std::min(3,type-KNIGHT));
    }
    for (int rank=0; rank<8; ++rank) for (int file=0; file<8; ++file) {
        const int target=16*rank+file, anchor=board.sq[target], type=typeOf(anchor);
        if (type<KING && (type<ROOK || type>QUEEN)) continue;
        if (!anchor) continue;
        const int side=anchor<0, sign=sideSign(side), enemy=1-side;
        for (int ray=0; ray<8; ++ray) {
            const int step=rays[ray];
            int pinned=-1;
            for (int square=target+step; !(square&0x88); square+=step) {
                const int piece=board.sq[square], pinner=typeOf(piece);
                if (!piece) continue;
                if (pinned<0) {
                    if (sideOf(piece)!=sign || (type!=KING && pinner>=type)) break;
                    pinned=square;
                    continue;
                }
                if (sideOf(piece)==-sign && (pinner==QUEEN || pinner==(ray<4?ROOK:BISHOP))) {
                    const int victim=typeOf(board.sq[pinned]);
                    int pressure=std::min(3,attacks.on[enemy][pinned].pressure);
#ifdef NEOBLUE_PIN_TRIAL
                    // Appendix A specifies pin strength and pressure, but not their encoding.
                    // Test net pressure using the existing square-control signals. A defended
                    // anchor worth less than its attacker is a poor relative pin.
                    if (type!=KING && pinner>type && attacks.any(side,target)) break;
                    pressure=std::clamp(attacks.on[enemy][pinned].pressure
                                        -attacks.on[side][pinned].pressure,0,3);
#endif
                    const int index=32*int(type==KING)+64*int(victim>=ROOK)+8*pressure
                        +4*int(attacks.any(side,pinned))+std::min(3,pinner-BISHOP);
                    delta.ram[Pinned]-=sign*image.read(Pinned,side,index);
                    const int attacker=lowestAttacker(attacks,enemy,pinned);
                    const bool simple=!attacks.any(side,pinned) || (attacker && attacker<victim);
                    // A second non-slider attack is an extra source of pressure.
                    const bool detailed=simple && losesMaterial(attacks,image.weights,side,pinned,victim,type==KING);
                    if (simple) delta.reg[PinSimpleHung]-=sign*image.read(PinSimpleHung);
                    if (simple && type==KING && ray>=4 && victim==PAWN)
                        delta.reg[PermanentPinHung]-=sign*image.read(PermanentPinHung);
                    if (detailed) delta.reg[PinHung]-=sign*image.read(PinHung);
                    if (detailed && type==pinner) delta.reg[MpinHung]-=sign*image.read(MpinHung);
                }
                break;
            }
        }
    }
}

struct Safety {
    int shelter=0, storm=0, pressure=0, rookHalf=0;
    int total() const { return 2*(shelter+storm+pressure)-rookHalf; }
};

static Safety kingArea(const Board& board, const Image& image, const Attacks& attacks,
                       int side, int king) {
    Safety terms;
    const int file=king&7, sign=sideSign(side), enemy=1-side, rank=king>>4;
    for (int f=std::max(0,file-1); f<=std::min(7,file+1); ++f) {
        int gap=0, storm=0;
        bool supported=false, opposed=false;
        for (int r=rank; r>=0 && r<8; r+=sign) {
            const int target=r*16+f, piece=board.sq[target];
            if (!gap && r!=rank && piece==sign*PAWN) gap=std::abs(r-rank);
            if (!storm && piece==-sign*PAWN) {
                storm=8-std::abs(r-rank);
                supported=attacks.has(enemy,target,PAWN);
                const int front=target-sign*16;
                opposed=!(front&0x88) && board.sq[front]==sign*PAWN;
                break;
            }
        }
        const int group=2*fileClass(king)+int(f!=file);
        const int idx=std::min(5,group)*64+std::min(7,gap)*8+f;
        terms.shelter+=image.read(Shelter,side,idx);
        if (storm) {
            const int stormIndex=std::min(7,storm)+8*int(supported)+16*int(opposed)+32*fileClass(king);
            terms.storm+=image.read(Storm,side,stormIndex);
        }
        for (int r=std::max(0,rank-1); r<=std::min(7,rank+1); ++r) {
            const int square=r*16+f;
            const int pressure=attacks.on[enemy][square].pressure;
            const int defense=attacks.on[side][square].pressure;
            if (pressure) terms.pressure-=image.weights.kingAttack*(pressure+std::max(0,pressure-defense))/4;
        }
    }
    return terms;
}

static int rookKingPressure(const Board& board,const Image& image,const Pieces& pieces,
                            int side,int king,CastledWing wing) {
    const int attacker=1-side;
    if (wing==NeitherWing || !pieces.count[attacker][ROOK]) return 0;
    int pressure=0;
    for (int file=0;file<8;++file) {
        if (std::abs(file-(king&7))>1 && !(file==0 && (king&7)==2) && !(file==7 && (king&7)==5)) continue;
        pressure+=image.rookModel.score(board,image.weights,0,attacker,file,!pieces.pawns[attacker][file],
                                        !pieces.pawns[side][file],image.rookEntries(attacker),king,wing);
    }
    return pressure;
}

static void evaluateKingAndDevelopment(const Board& board, const Image& image, const Attacks& attacks,
                                       const Pieces& pieces, Breakdown& delta) {
    int undeveloped[2]={};
    const int relevance=image.scales[pieces.phase].king;
    for (int side=0; side<2; ++side) {
        const int king=board.king[side], sign=sideSign(side), home=side?112:0;
        struct Option { Safety terms; int weight; };
        std::array<Option,3> positions{};
        const bool interactions=image.weights.historicalInteractions;
        const auto assess=[&](int square,CastledWing wing) {
            auto terms=kingArea(board,image,attacks,side,square);
            if (interactions) terms.rookHalf=rookKingPressure(board,image,pieces,side,square,wing);
            return terms;
        };
        positions[0]={assess(king,board.castled[side]),4};
        for (int wing=0; wing<2; ++wing) {
            if (!(board.castle & (1<<(side*2+wing))) || board.castled[side]!=NeitherWing) continue;
            const int destination=home+(wing?2:6);
            int difficulty=0;
            for (int f=wing?1:5; f<=(wing?3:6); ++f) {
                difficulty+=int(bool(board.sq[home+f]));
                if (!interactions || f!=1) difficulty+=int(attacks.any(1-side,home+f));
            }
            if (interactions) {
                if (king!=home+4 || board.sq[home+(wing?0:7)]!=sign*ROOK) continue;
                difficulty+=int(attacks.any(1-side,home+4));
            }
            positions[wing+1]={assess(destination,wing?QueenSide:KingSide),std::max(1,4-difficulty)};
        }
        int best=positions[0].terms.total();
        for (const auto& option : positions)
            if (option.weight) best=std::max(best,option.terms.total());
        int weights=0;
        Safety blended;
        for (auto option : positions) if (option.weight) {
            if (interactions) {
                for (const auto& other : positions)
                    if (other.weight && option.terms.total()>other.terms.total()) ++option.weight;
            } else option.weight+=int(option.terms.total()==best);
            weights+=option.weight;
            blended.shelter+=option.weight*option.terms.shelter;
            blended.storm+=option.weight*option.terms.storm;
            blended.pressure+=option.weight*option.terms.pressure;
            blended.rookHalf+=option.weight*option.terms.rookHalf;
        }
        delta.ram[Shelter]+=sign*blended.shelter*relevance/(24*weights);
        delta.ram[Storm]+=sign*blended.storm*relevance/(24*weights);
        delta.kingPressure+=sign*blended.pressure*relevance/(24*weights);
        delta.rookKingPressure-=sign*blended.rookHalf*relevance/(48*weights);
        for (int f : {1,2,5,6}) {
            const int pc=board.sq[home+f];
            undeveloped[side]+=pc==sign*((f==1 || f==6)?KNIGHT:BISHOP);
        }
        if (board.castled[side]==NeitherWing && king==home+4) ++undeveloped[side];
    }
    delta.ram[Development]=image.read(Development,0,undeveloped[0]*16+undeveloped[1])*relevance/24;
}

static Breakdown full(const Board& board, const Image& image, const Pieces& pieces,
                      Breakdown delta) {
    const Attacks attacks(board);
    PawnState passers;
    evaluatePawns(board,image,pieces,attacks,delta,passers);
    evaluatePieces(board,image,attacks,pieces,delta);
    evaluatePins(board,image,attacks,delta);
    evaluateKingAndDevelopment(board,image,attacks,pieces,delta);
    const int lead=(delta.material>0)-(delta.material<0);
    if (lead) {
        const int side=lead<0;
        const auto& pawns=pieces.pawns[side];
        bool wings[2]={};
        for (int file=0; file<8; ++file) wings[file/4]|=pawns[file]>0;
        if (wings[0]!=wings[1]) delta.reg[MissingWing]-=lead*image.read(MissingWing,side);
    }
    delta.total=delta.material+delta.pawnRace+delta.pawnMajority+delta.kingPressure+delta.rookKingPressure;
    for (int value : delta.reg) delta.total+=value;
    for (int value : delta.ram) delta.total+=value;
    const auto& a=pieces.count[0];
    const auto& b=pieces.count[1];
    if (a[BISHOP]==1 && b[BISHOP]==1 && !a[KNIGHT] && !b[KNIGHT]) {
        const int white=pieces.locationXor[0][BISHOP], black=pieces.locationXor[1][BISHOP];
        if (((white+(white>>4))^(black+(black>>4)))&1) {
            const int side=delta.total<0, major=a[ROOK]+b[ROOK]+a[QUEEN]+b[QUEEN];
            delta.oppositeReduction=-delta.total*image.read(OppositeBishops,side)/(24*(1+major));
            delta.total+=delta.oppositeReduction;
        }
    }
    return delta;
}

inline int score(const Board& leaf, const Image& image) {
    const Pieces pieces(leaf);
    return full(leaf,image,pieces,fast(leaf,image,pieces)).total*leaf.side;
}

inline int positionalScore(const Board& leaf,const Image& image) {
    return score(leaf,image)-image.tempo(leaf.side<0);
}

inline int drawRank(const Board& leaf,const Image& image,int repetition=0) {
    if (!repetition) return score_words::draw(positionalScore(leaf,image));
    // The original material-to-contempt address map was not published.
    const auto phase=Pieces(leaf).phase;
    const int preference=image.read(Contempt,0,phase*8);
    if (preference) return score_words::draw((preference>0?1:-1)*leaf.side*image.rootSide*repetition);
    const int positional=positionalScore(leaf,image);
    return score_words::draw(((positional<0)-(positional>0))*repetition);
}

} // namespace chip_eval
