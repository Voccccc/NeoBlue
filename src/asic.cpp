#include "asic.h"
#include "chip_model.h"
#include "endgame_book.h"
#include "three_piece.h"

namespace nb::asic {
namespace {

bool directlyAttacks(const Board& board, Move move) {
    const int attacker=-board.side, square=move.to, type=typeOf(board.sq[square]);
    const auto useful=[&](int target) {
        if (target&0x88) return false;
        const int victim=board.sq[target];
        return sideOf(victim)==board.side &&
            (typeOf(victim)>type || !board.attacked(target,board.side));
    };
    if (type==PAWN) return useful(square+16*attacker-1) || useful(square+16*attacker+1);
    if (type==KNIGHT) {
        for (int step : chip_eval::knightSteps) if (useful(square+step)) return true;
    } else {
        for (int ray=type==BISHOP?4:0; ray<(type==ROOK?4:8); ++ray)
            for (int to=square+chip_eval::rays[ray]; !(to&0x88); to+=chip_eval::rays[ray]) {
                if (useful(to)) return true;
                if (type==KING || board.sq[to]) break;
            }
    }
    return false;
}

void orderedMoves(Board& board,MoveMode mode,bool inCheck,std::vector<Move>& moves,std::vector<Move>& pseudoMoves,
                  bool filterQuiet=false) {
    if (mode==MoveMode::Evasions && !inCheck) {
        moves.clear();
        return;
    }
    board.legal(moves,pseudoMoves,false,
                filterQuiet?Board::MoveMode::CapturesPromotionsChecks:
                mode==MoveMode::Captures?Board::MoveMode::CapturesAndPromotions:Board::MoveMode::All);
    moves.erase(std::remove_if(moves.begin(),moves.end(),[&](Move move) {
        const int victim=captureKind(board,move);
        if (victim==KING) return true;
        if (mode!=MoveMode::Checks && mode!=MoveMode::Attacks) return false;
        if (mode==MoveMode::Attacks && (victim || move.promo)) return false;
        const auto undo=board.make(move,false);
        const bool selected=board.inCheck(board.side) || (mode==MoveMode::Attacks && directlyAttacks(board,move));
        board.unmake(move,undo);
        return !selected;
    }),moves.end());
    // One priority for the victim square, followed by the selected attacker's
    // priority. Sorting enumerates the same sequence as successive masks.
    // Destination, origin and promotion distinguish every legal move.
    std::sort(moves.begin(),moves.end(),[&](Move a, Move b) {
        return chipOrderKey(board,a)>chipOrderKey(board,b);
    });
}

struct HungSignal { int count=0; bool pinned=false; };

bool kingPin(const Board& board, int square, int side) {
    const int king=board.king[side<0];
    for (int ray=0; ray<8; ++ray) {
        const int step=chip_eval::rays[ray];
        int to=king+step;
        while (!(to&0x88) && !board.sq[to]) to+=step;
        if (to!=square) continue;
        to+=step;
        while (!(to&0x88) && !board.sq[to]) to+=step;
        if (to&0x88 || sideOf(board.sq[to])!=-side) return false;
        const int piece=typeOf(board.sq[to]);
        return piece==QUEEN || piece==(ray<4?ROOK:BISHOP);
    }
    return false;
}

HungSignal hung(const Board& board, const EvalParams& weights, int side) {
    const chip_eval::Attacks attacks(board);
    HungSignal signal;
    for (int rank=0; rank<8; ++rank) for (int file=0; file<8; ++file) {
        const int square=16*rank+file, piece=board.sq[square];
        if (sideOf(piece)!=side || typeOf(piece)==KING || !attacks.any(side>0,square)) continue;
        if (chip_eval::losesMaterial(attacks,weights,side<0,square,typeOf(piece))) {
            ++signal.count;
            signal.pinned|=kingPin(board,square,side);
        }
    }
    return signal;
}

// Evaluate a checking move after it has been made. Other check evasions
// still exist when the king has zero or one escape squares.
int checkClass(Board& board, Move move, int mating, int singular, const EvalParams& weights) {
    const int defender=board.side, king=board.king[defender<0];
    const int file=std::abs((king&7)-(move.to&7)), rank=std::abs((king>>4)-(move.to>>4));
    const int type=typeOf(board.sq[move.to]);
    const bool queenContact=std::max(file,rank)==1 && type==QUEEN;
    if (mating && queenContact) return 1;
    int escapes=0;
    for (int step : chip_eval::rays) {
        const int to=king+step;
        if ((to&0x88) || sideOf(board.sq[to])==defender || typeOf(board.sq[to])==KING) continue;
        const Move escape{uint8_t(king),uint8_t(to)};
        const auto undo=board.make(escape,false);
        const bool legal=!board.inCheck(defender);
        board.unmake(escape,undo);
        if (legal && ++escapes==2) break;
    }
    if (mating && !escapes) return 1;
    const bool rookContact=file+rank==1 && type==ROOK;
    return singular && (escapes==1 || queenContact || rookContact || hung(board,weights,defender).count) ? 2 : 0;
}

struct PawnRom { int owner, distance; };
std::optional<PawnRom> pawnRom(const Board& board) {
    if (board.nonKingCount!=1 || board.castle || board.ep>=0 || board.half>=98) return std::nullopt;
    for (int rank=1; rank<7; ++rank) for (int file=0; file<8; ++file) {
        const int square=rank*16+file;
        if (typeOf(board.sq[square])!=PAWN) continue;
        const int owner=sideOf(board.sq[square]);
        auto index=[&](int s) { return chip_eval::squareIndex(s)^(owner<0?56:0); };
        const auto& kpk=threePieceTables().pawn;
        const int distance=kpk.distance(index(board.king[owner<0]),index(board.king[owner>0]),
                                        index(square),board.side==owner);
        return PawnRom{owner,distance};
    }
    return std::nullopt;
}

struct Branch {
    std::array<int,2> mating, singular;
    std::array<bool,2> previouslyHung{};
    bool boundaryExtensionUsed=false;
};

class Search {
    const chip_eval::Image& image;
    const Command& command;
    const Controls& controls;
    const PermitVisit& permit;
    Result result;
    std::array<std::vector<Move>,StackSlots> proof, movesByLevel;
    std::vector<Move> pseudoMoves, firstMove;
    std::vector<Move> extended;
    struct Frame { Board board; Move followed; };
    std::vector<Frame> path;
    int slowEstimateWhite=0;
    State abort=State::Invalid;

    struct Repetition { int matches=0, distance=0; };
    Repetition repeats(const Board& board) const {
        Repetition result;
        if (!controls.repeatMatches) return result;
        const int last=int(board.positionHistory.size())-1;
        const int floor=std::max(0,last-std::min(RepetitionPlies,board.half));
        for (int i=last-2;i>=floor;i-=2) {
            if (board.positionHistory[i]!=board.positionHistory[last]) continue;
            if (!result.matches) result.distance=last-i;
            ++result.matches;
        }
        return result;
    }

    int draw(const Board& board,int distance=0) const {
        return command.orderedThreshold && controls.drawTies ? chip_eval::drawRank(board,image,distance):0;
    }

    std::optional<int> repetitionMove(Board& board, Move move) const {
        if (typeOf(board.sq[move.from])==PAWN || captureKind(board,move)) return std::nullopt;
        const auto undo=board.make(move);
        const auto repeated=repeats(board);
        std::optional<int> value;
        if (repeated.matches>=controls.repeatMatches) value=-draw(board,repeated.distance);
        board.unmake(move,undo);
        return value;
    }

    bool noProgress(const Board& board,int level) {
        const int oldest=std::max(0,level-std::min(RepetitionPlies,board.half));
        for (int index=level-3;index>=oldest;index-=2) {
            auto& earlier=path[index];
            const Move shortcut=reversibleDisplacement(earlier.board,board);
            if (!shortcut || shortcut==earlier.followed) continue;
            std::vector<Move> alternatives;
            earlier.board.legal(alternatives);
            if (std::find(alternatives.begin(),alternatives.end(),shortcut)==alternatives.end()) continue;
            const auto undo=earlier.board.make(shortcut,false);
            const bool same=earlier.board.sq==board.sq && earlier.board.side==board.side
                && earlier.board.castle==board.castle && earlier.board.castled==board.castled
                && earlier.board.ep==board.ep;
            earlier.board.unmake(shortcut,undo);
            if (same) return true;
        }
        return false;
    }

    int evaluate(const Board& board, int threshold, bool allowEstimate) {
        const chip_eval::Pieces pieces(board);
        auto fast=chip_eval::fast(board,image,pieces);
        ++result.counts.fast;
        const int prediction=std::clamp((fast.fast+slowEstimateWhite)*board.side,-StaticMax,StaticMax);
        const int orderedPrediction=command.orderedThreshold ? score_words::ordinary(prediction):prediction;
        const bool ordinaryThreshold=!command.orderedThreshold ||
            (std::abs(threshold)>score_words::TieLimit && std::abs(threshold)<=score_words::OrdinaryBase+StaticMax);
        const int compare=command.orderedThreshold?score_words::words(threshold).primary:threshold;
        if (allowEstimate && controls.fastWindow && ordinaryThreshold
            && std::abs(prediction-compare)>controls.fastWindow) {
            ++result.counts.fastDecisions;
            return orderedPrediction;
        }
        const auto full=chip_eval::full(board,image,pieces,fast);
        ++result.counts.slow;
        slowEstimateWhite=(3*slowEstimateWhite+full.total-fast.fast)/4;
        const int score=std::clamp(full.total*board.side,-StaticMax,StaticMax);
        return command.orderedThreshold?score_words::ordinary(score):score;
    }

    bool canVisit(int level) {
        if (level>=controls.stackLimit) abort=State::StackLimit;
        else if (command.nodeLimit && result.counts.nodes()>=command.nodeLimit) abort=State::NodeLimit;
        return abort==State::Invalid;
    }

    int boundaryExtension(Board& board, Move previous, Branch& branch, bool quiescence) {
        const int mask=controls.extensionMask, side=board.side, index=side<0;
        HungSignal ours;
        if (mask&(MultipleOrPinnedHung|ConsecutiveHung)) ours=hung(board,image.weights,side);
        int extension=0;
        if (quiescence && !branch.boundaryExtensionUsed) {
            branch.boundaryExtensionUsed=true;
            const int mover=1-index;
            bool pawn=false;
            if (previous && board.sq[previous.to]==-side*PAWN) {
                const int rank=chip_eval::relativeRank(previous.to,mover);
                pawn=(rank==6 && (mask&PawnSeventh)) ||
                     (rank==5 && (mask&PawnSixth) && !chip_eval::opposingPawnAhead(board,previous.to,mover,1));
            }
            const bool hungMove=(mask&MultipleOrPinnedHung && (ours.count>1 || ours.pinned)) ||
                (mask&ConsecutiveHung && ours.count && branch.previouslyHung[index]) ||
                (mask&OpponentHung && hung(board,image.weights,-side).count);
            extension=pawn?1:hungMove?2:0;
        }
        branch.previouslyHung[index]=ours.count!=0;
        return extension;
    }

    bool atLeast(Board& board, int depth, int threshold, int level, Move previous, Branch branch) {
        if (!canVisit(level)) return false;
        proof[level].clear();
        const int extension=controls.extensionMask?boundaryExtension(board,previous,branch,depth<=0):0;
        if (extension) depth=1;
        const bool check=board.inCheck(board.side), q=depth<=0;
        if (permit && !permit(q,command.plyBase+level)) { abort=State::Cancelled; return false; }
        ++(q ? result.counts.quiescence : result.counts.full);
        result.counts.maximumPly=std::max(result.counts.maximumPly,level);
        result.counts.pawnExtensions+=extension==1;
        result.counts.hungExtensions+=extension==2;
        // Determine terminal legality before accepting a static, draw, or ROM bound.
        board.legal(firstMove,pseudoMoves,true,Board::MoveMode::All);
        if (!firstMove.empty() && captureKind(board,firstMove.front())==KING)
            orderedMoves(board,MoveMode::All,check,firstMove,pseudoMoves);
        if (firstMove.empty()) {
            if (check) return -(command.orderedThreshold?score_words::Mate:Mate)+command.plyBase+level>=threshold;
            if (controls.ignoreStalemate && depth==1) return evaluate(board,threshold,false)>=threshold;
            return draw(board)>=threshold;
        }
        if (controls.rules && (board.half>=100 || board.insufficientMaterial())) return draw(board)>=threshold;
        const auto repeated=repeats(board);
        if (controls.repeatMatches && repeated.matches>=controls.repeatMatches) {
            ++result.counts.exactRepeats;
            return draw(board,repeated.distance)>=threshold;
        }
        if (controls.rom) {
            if (command.endgames && command.endgames->chipDraw(board)) {
                ++result.counts.romHits;
                ++result.counts.fortressDraws;
                return draw(board)>=threshold;
            }
            if (const auto win=controls.kpkRom?pawnRom(board):std::nullopt) {
                ++result.counts.romHits;
                if (!win->distance) return draw(board)>=threshold;
                ++result.counts.romWins;
                if (command.orderedThreshold && board.half+win->distance-1<=100) {
                    const int side=board.side==win->owner?1:-1;
                    return score_words::theoretical(side,chip_eval::positionalScore(board,image))>=threshold;
                }
            }
        }
        if (controls.noProgress) {
            if (!check && board.half<96 && std::abs(threshold)<=(command.orderedThreshold?score_words::OrdinaryBase+StaticMax:StaticMax) && noProgress(board,level)) {
                ++result.counts.noProgress;
                return false;
            }
            path[level].board=board;
        }
        if (!q && !level) {
            rootOffsets(board,branch);
            if (abort!=State::Invalid) return false;
        }
        if (q && !check && evaluate(board,threshold,true)>=threshold) return true;
        const int side=board.side<0;
        const bool quietChecks=branch.mating[side] || branch.singular[side];
        const bool tryRepeat=controls.nearRepetition && controls.repeatMatches && board.half>=3
            && threshold<=(command.orderedThreshold && controls.drawTies?RepetitionPlies:0);
        auto mode=check?MoveMode::Evasions:MoveMode::All;
        if (!check && q && !quietChecks && !tryRepeat) { mode=MoveMode::Captures; ++result.counts.captureMode; }
        if (!check && !q && depth<=controls.attackPlies && level>0) {
            mode=MoveMode::Attacks;
            ++result.counts.attackMode;
        }
        auto& moves=movesByLevel[level];
        if (mode==MoveMode::Attacks && tryRepeat) {
            orderedMoves(board,MoveMode::All,false,moves,pseudoMoves);
            for (Move move : moves) {
                const auto drawScore=repetitionMove(board,move);
                if (!drawScore || *drawScore<threshold) continue;
                proof[level].push_back(move);
                ++result.counts.nearRepeats;
                return true;
            }
        }
        // Use the made position in legal generation to detect discovered and
        // castling checks too. Repetition candidates must survive arbitration.
        const bool filtered=controls.filterQuiet && q && !check && quietChecks && !tryRepeat;
        orderedMoves(board,mode,check,moves,pseudoMoves,filtered);
        for (Move move : moves) {
            if (tryRepeat && mode!=MoveMode::Attacks) {
                const auto drawScore=repetitionMove(board,move);
                if (drawScore && *drawScore>=threshold) {
                    proof[level].push_back(move);
                    ++result.counts.nearRepeats;
                    return true;
                }
            }
            const bool quiet=q && !check && !move.promo && !captureKind(board,move);
            if (quiet && !quietChecks) continue;
            const auto undo=board.make(move);
            auto child=branch;
            if (quiet) {
                const int kind=(filtered || board.inCheck(board.side))?
                    checkClass(board,move,child.mating[side],child.singular[side],image.weights):0;
                if (!kind) { board.unmake(move,undo); continue; }
                if (kind==1) { --child.mating[side]; ++result.counts.mating; }
                else { --child.singular[side]; ++result.counts.singular; }
            }
            const bool extend=!level && std::find(extended.begin(),extended.end(),move)!=extended.end();
            if (controls.noProgress) path[level].followed=move;
            const bool reply=atLeast(board,depth-1+int(extend),1-threshold,level+1,move,child);
            board.unmake(move,undo);
            if (abort!=State::Invalid) return false;
            if (!reply) {
                ++result.counts.cutoffs;
                proof[level].push_back(move);
                proof[level].insert(proof[level].end(),proof[level+1].begin(),proof[level+1].end());
                return true;
            }
        }
        return false;
    }

    void rootOffsets(Board& board, Branch branch) {
        if (!controls.rootExtensions || command.depth<=controls.offsetDepth || controls.stackLimit<2) return;
        auto& moves=movesByLevel[0];
        orderedMoves(board,MoveMode::All,board.inCheck(board.side),moves,pseudoMoves);
        if (moves.empty()) return;
        // One absolute threshold for all candidates. The local numerical
        // defaults stand in for unpublished match offset registers.
        int offset;
        if (command.orderedThreshold) {
            offset=command.offsetThreshold?score_words::ordinary(*command.offsetThreshold):
                score_words::shift(evaluate(board,0,false),-32);
        } else offset=command.offsetThreshold?*command.offsetThreshold:evaluate(board,0,false)-32;
        for (Move move : moves) {
            const auto undo=board.make(move);
            ++result.counts.offsetTests;
            if (controls.noProgress) path[0].followed=move;
            const bool reply=atLeast(board,controls.offsetDepth,1-offset,1,move,branch);
            board.unmake(move,undo);
            if (abort!=State::Invalid) return;
            if (!reply) extended.push_back(move);
            if (extended.size()>3) break;
        }
        if (extended.empty() || extended.size()>3 || !(controls.rootExtensions&(1<<(extended.size()-1))))
            extended.clear();
        result.counts.rootExtensions=extended.size();
    }

public:
    Search(const chip_eval::Image& config,const Command& request,const PermitVisit& visitor)
        : image(config),command(request),controls(request.controls),permit(visitor) {
        result.threshold=command.orderedThreshold.value_or(command.threshold);
        result.ordered=command.orderedThreshold.has_value();
        if (controls.noProgress) path.resize(controls.stackLimit);
    }
    Result run(Board& board) {
        const Branch branch{controls.matingChecks,controls.singularChecks};
        const bool passed=atLeast(board,command.depth,result.threshold,0,command.previous,branch);
        result.state=abort!=State::Invalid?abort:passed?State::AtLeast:State::Below;
        if (result.state==State::AtLeast) result.witness=std::move(proof[0]);
        return std::move(result);
    }
};

bool valid(const Command& command) {
    const auto& c=command.controls;
    const auto score=[](int value) { return ScoreMin<=value && value<=ScoreMax; };
    const auto checks=[](const auto& budgets) {
        return std::all_of(budgets.begin(),budgets.end(),[](int count) { return count>=0 && count<=15; });
    };
    return command.depth>=0 && command.depth<StackSlots && command.plyBase>=0 && command.plyBase<=255
        && (!command.previous || (!(command.previous.from&0x88) && !(command.previous.to&0x88)
            && (!command.previous.promo || (command.previous.promo>=KNIGHT && command.previous.promo<=QUEEN))))
        && score(command.threshold)
        && (!command.orderedThreshold || (*command.orderedThreshold>=-score_words::Limit-1 &&
                                          *command.orderedThreshold<=score_words::Limit+1))
        && (!command.offsetThreshold || score(*command.offsetThreshold))
        && checks(c.matingChecks) && checks(c.singularChecks)
        && c.fastWindow>=0 && c.fastWindow<=StaticMax && c.stackLimit>=1 && c.stackLimit<=StackSlots
        && c.attackPlies>=0 && c.attackPlies<=2 && c.rootExtensions>=0 && c.rootExtensions<=7
        && c.offsetDepth>=0 && c.offsetDepth<StackSlots && c.extensionMask>=0 && c.extensionMask<=31
        && c.repeatMatches>=0 && c.repeatMatches<=2;
}

} // namespace

std::vector<Move> generate(Board position, MoveMode mode) {
    std::vector<Move> moves,pseudoMoves;
    orderedMoves(position,mode,position.inCheck(position.side),moves,pseudoMoves);
    return moves;
}

Result execute(Board position, const chip_eval::Image& image, const Command& command, const PermitVisit& permit) {
    const auto kingAt=[&](int side) {
        const int square=position.king[side];
        return square>=0 && square<128 && !(square&0x88) && position.sq[square]==(side?-KING:KING);
    };
    if (!valid(command) || (position.side!=1 && position.side!=-1) || !kingAt(0) || !kingAt(1)) {
        Result invalid;
        invalid.threshold=command.threshold;
        return invalid;
    }
    if (position.positionHistory.empty() || position.positionHistory.back()!=position.repetitionHash())
        position.recordPosition();
    return Search(image,command,permit).run(position);
}

const char* name(State state) {
    switch (state) {
        case State::AtLeast: return "at_least";
        case State::Below: return "below";
        case State::NodeLimit: return "node_limit";
        case State::StackLimit: return "stack_limit";
        case State::Cancelled: return "cancelled";
        case State::Invalid: return "invalid";
    }
    return "invalid";
}

} // namespace nb::asic
