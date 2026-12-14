#include "asic.h"
#include "chip_model.h"

namespace nb::asic {
namespace {
constexpr const char* Start="rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

bool require(bool condition,const char* label) {
    if (!condition) std::cerr << "ASIC check failed: " << label << '\n';
    return condition;
}

bool has(const std::vector<Move>& moves,const std::string& uci) {
    return std::any_of(moves.begin(),moves.end(),[&](Move move) { return moveUci(move)==uci; });
}
}

bool selfTest() {
    Board board;
    board.setFen(Start);
    chip_eval::Image image(board,EvalParams{});
    Command command;
    command.controls.rootExtensions=0;
    command.controls.matingChecks={0,0};
    command.controls.singularChecks={0,0};
    if (!require(generate(board,MoveMode::All).size()==20,"initial legal moves") ||
        !require(generate(board,MoveMode::Captures).empty(),"initial capture mode")) return false;

    board.setFen("k7/6P1/8/8/8/8/8/7K w - - 0 1");
    const auto promotions=generate(board,MoveMode::Captures);
    if (!require(promotions.size()==4 && has(promotions,"g7g8n"),"all promotion types")) return false;
    board.setFen("k7/8/8/3pP3/8/8/8/7K w - d6 0 1");
    if (!require(has(generate(board,MoveMode::Captures),"e5d6"),"en passant")) return false;
    board.setFen("4k3/8/8/8/8/8/4B3/4R1K1 w - - 0 1");
    if (!require(has(generate(board,MoveMode::Checks),"e2f3"),"discovered check")) return false;
    board.setFen("4k3/8/8/8/8/4n3/4Q3/4K3 w - - 0 1");
    if (!require(has(generate(board,MoveMode::Attacks),"e2d3"),"quiet attacking moves")) return false;
    board.setFen("7k/8/8/2q1q3/3P4/2R5/8/K7 w - - 0 1");
    const auto captures=generate(board,MoveMode::Captures);
    if (!require(captures.size()>=3 && moveUci(captures[0])=="d4c5" &&
                 moveUci(captures[1])=="c3c5" && moveUci(captures[2])=="d4e5",
                 "victim-square arbitration before attacker")) return false;

    board.setFen("7k/5K2/6Q1/8/8/8/8/8 w - - 0 1");
    command.depth=1;
    command.threshold=Mate-1;
    const auto mate=execute(board,image,command);
    if (!require(mate.state==State::AtLeast && !mate.witness.empty(),"mate lower bound")) return false;
    if (!require(execute(board,image,command).witness==mate.witness,"repeatable witness")) return false;
    command.threshold=Mate;
    if (!require(execute(board,image,command).state==State::Below,"adjacent mate bound")) return false;
    command.threshold=Mate-1;
    command.depth=0;
    command.controls.matingChecks={1,0};
    const auto qmate=execute(board,image,command);
    if (!require(qmate.state==State::AtLeast && qmate.counts.mating>0,"quiescence mating checks")) return false;
    for (const char* fen : {
             "7k/5K2/6Q1/8/8/8/8/8 w - - 0 1",
             "4k3/8/8/8/8/8/4B3/4R1K1 w - - 0 1",
             "5k2/8/8/8/8/8/8/4K2R w K - 0 1",
             "k7/6P1/8/8/8/8/8/7K w - - 0 1",
             "k7/8/8/3pP3/8/8/8/7K w - d6 0 1",
             "7k/8/5K2/8/8/8/8/7R b - - 0 1"}) {
        Board test;
        test.setFen(fen);
        std::vector<Move> all,filtered;
        test.legal(all);
        test.legal(filtered,false,Board::MoveMode::CapturesPromotionsChecks);
        for (Move move : all) {
            auto undo=test.make(move,false);
            const bool expected=move.promo || undo.captured || test.inCheck(test.side);
            test.unmake(move,undo);
            if (!require(has(filtered,moveUci(move))==expected,"quiet filter candidate set")) return false;
        }
        const chip_eval::Image config(test,EvalParams{});
        for (int threshold : {-100,0,500,Mate-1}) {
            Command q;
            q.depth=0;
            q.threshold=threshold;
            q.nodeLimit=200000;
            q.controls.filterQuiet=false;
            auto before=execute(test,config,q);
            q.controls.filterQuiet=true;
            auto after=execute(test,config,q);
            if (!require(before.complete() && before.state==after.state && before.witness==after.witness
                         && before.counts.nodes()==after.counts.nodes(),"filtered quiescence preserves tree")) return false;
        }
    }
    command.controls.matingChecks={0,1};
    if (!require(execute(board,image,command).state==State::Below,"separate side budgets")) return false;
    command.controls.matingChecks={0,0};

    board.setFen("7k/5K2/6Q1/8/8/8/8/8 b - - 0 1");
    command.depth=1; command.threshold=-100;
    if (!require(execute(board,image,command).state==State::AtLeast,"stalemate has a draw bound")) return false;
    command.controls.ignoreStalemate=true;
    if (!require(execute(board,image,command).state==State::Below,"stalemate debugging flag")) return false;
    command.controls.ignoreStalemate=false;

    board.setFen(Start);
    command.depth=2; command.threshold=0;
    command.nodeLimit=1;
    const auto limited=execute(board,image,command);
    if (!require(limited.state==State::NodeLimit && limited.counts.nodes()==1 &&
                 limited.witness.empty(),"exact node limit without bound")) return false;
    command.nodeLimit=0;
    int visits=0;
    const auto stopped=execute(board,image,command,[&](bool,int) { return ++visits<=2; });
    if (!require(stopped.state==State::Cancelled && stopped.counts.nodes()==2 &&
                 stopped.witness.empty(),"host cancellation without bound")) return false;
    command.controls.stackLimit=1;
    if (!require(execute(board,image,command).state==State::StackLimit,"stack limit")) return false;
    command.controls.stackLimit=StackSlots;
    command.threshold=32768;
    if (!require(execute(board,image,command).state==State::Invalid,"16-bit command threshold")) return false;
    command.depth=0; command.threshold=ScoreMin;
    if (!require(execute(board,image,command).state==State::AtLeast,"minimum signed threshold")) return false;
    command.threshold=ScoreMax;
    if (!require(execute(board,image,command).state==State::Below,"maximum signed threshold")) return false;

    command.threshold=8;
    const auto base=execute(board,image,command);
    if (!require(base.state==State::AtLeast && base.counts.fast==1 && base.counts.slow==1,"both evaluation stages")) return false;
    chip_eval::Image edited=image;
    const uint64_t checksum=edited.checksum;
    if (!require(!edited.writeRegister("side_to_move",0,16) &&
                 !edited.writeTable("piece_placement",0,76,1024) &&
                 edited.checksum==checksum,"reject words beyond declared widths")) return false;
    if (!require(edited.writeRegister("side_to_move",0,0) && edited.checksum!=checksum &&
                 execute(board,edited,command).state==State::Below,"register write affects search")) return false;
    command.threshold=9;
    if (!require(edited.writeTable("piece_placement",0,76,109) &&
                 execute(board,edited,command).state==State::AtLeast,"table write affects search")) return false;
    command.threshold=100;
    command.controls.fastWindow=32;
    const auto filtered=execute(board,image,command);
    if (!require(filtered.state==State::Below && filtered.counts.fastDecisions==1 &&
                 !filtered.counts.slow,"far threshold skips slow evaluation")) return false;
    command.controls.fastWindow=0;

    board.setFen("4k1n1/8/8/8/8/8/8/R3K1N1 w - - 0 1");
    for (const char* text : {"g1f3","g8f6","f3g1"}) {
        Move move;
        if (!parseMove(board,text,move)) return false;
        board.make(move);
    }
    command.depth=1; command.threshold=0;
    const auto near=execute(board,image,command);
    if (!require(near.state==State::AtLeast && near.counts.nearRepeats==1 &&
                 has(near.witness,"f6g8"),"one-move repetition witness")) return false;
    Move repeat;
    if (!parseMove(board,"f6g8",repeat)) return false;
    board.make(repeat);
    command.depth=0; command.threshold=1;
    if (!require(execute(board,image,command).counts.exactRepeats==1,"exact repetition")) return false;
    board.half=34;
    const auto key=board.repetitionHash();
    board.positionHistory.clear();
    for (uint64_t i=0; i<35; ++i) board.positionHistory.push_back(key^(i+1));
    board.positionHistory.front()=board.positionHistory.back()=key;
    if (!require(execute(board,image,command).counts.exactRepeats==0,"discard old repetition")) return false;
    board.positionHistory[2]=key;
    if (!require(execute(board,image,command).counts.exactRepeats==1,"32-ply edge")) return false;

    board.setFen("k7/P7/K7/8/8/8/8/8 w - - 0 1");
    const auto rom=execute(board,image,command);
    if (!require(rom.state==State::Below && rom.counts.romHits==1,"KPK rook-pawn draw assertion")) return false;
    board.setFen("8/8/4P3/4K3/8/8/8/7k w - - 0 1");
    command.threshold=20000;
    const auto romWin=execute(board,image,command);
    if (!require(romWin.state==State::Below && romWin.counts.romWins==1 && romWin.counts.fast==1,
                 "KPK winning flag retains normal score search")) return false;
    command.threshold=1;
    board.setFen("7k/8/4P3/8/8/8/8/K7 w - - 0 1");
    Move pawn;
    if (!parseMove(board,"e6e7",pawn)) return false;
    board.make(pawn);
    command.previous=pawn;
    if (!require(execute(board,image,command).counts.pawnExtensions==1,"first-quiescence seventh-rank extension")) return false;
    command.previous={};
    board.setFen("3r3k/8/8/8/3Q4/8/8/K7 w - - 0 1");
    command.controls.extensionMask=OpponentHung;
    if (!require(execute(board,image,command).counts.hungExtensions==1,"opponent hung flag")) return false;

    board.setFen("k7/R7/1K6/8/8/8/8/8 b - - 0 1");
    if (!require(generate(board,MoveMode::Evasions).size()==1,"only legal evasion")) return false;
    command.controls.extensionMask=0;
    command.controls.rootExtensions=1;
    command.controls.offsetDepth=0;
    command.offsetThreshold=-Mate;
    command.depth=2;
    const auto offset=execute(board,image,command);
    if (!require(offset.counts.offsetTests==1 && offset.counts.rootExtensions==1,"root-only singular offset")) return false;
    // This independent position admits reversible rook routes to the same
    // destination while the other side shuttles. Exact repetition alone
    // does not account for the shortcut firings.
    board.setFen("7k/6pp/8/8/8/8/R6P/K7 w - - 0 1");
    const chip_eval::Image reversibleImage(board,EvalParams{});
    Command progress;
    progress.depth=7;
    progress.threshold=410;
    progress.controls.rootExtensions=0;
    progress.controls.extensionMask=0;
    progress.controls.matingChecks={0,0};
    progress.controls.singularChecks={0,0};
    const auto full=execute(board,reversibleImage,progress);
    progress.controls.noProgress=true;
    const auto pruned=execute(board,reversibleImage,progress);
    if (!require(full.complete() && pruned.state==full.state && pruned.counts.noProgress>0
                 && full.counts.noProgress==0 && pruned.counts.nodes()<full.counts.nodes(),
                 "reversible shortcut finds the same bound with fewer visits")) return false;
    progress.threshold=Mate-1;
    if (!require(execute(board,reversibleImage,progress).counts.noProgress==0,
                 "no-progress cutoffs leave mate thresholds alone")) return false;
    progress.threshold=410;
    progress.nodeLimit=1;
    const auto progressAbort=execute(board,reversibleImage,progress);
    if (!require(progressAbort.state==State::NodeLimit && progressAbort.witness.empty(),
                 "no-progress still respects an unfinished command")) return false;

    using namespace nb::score_words;
    const Score loss{-1,0}, drawLow{0,-TieLimit}, drawHigh{0,TieLimit}, gain{1,0};
    if (!require(loss<drawLow && drawLow<drawHigh && drawHigh<gain
                 && rank(loss)<rank(drawLow) && rank(drawHigh)<rank(gain)
                 && childThreshold(rank(drawHigh))==rank({0,-TieLimit})+1,
                 "all signed draw ties lie between ordinary loss and gain")) return false;
    board.setFen("k7/P7/K7/8/8/8/8/8 w - - 0 1");
    const chip_eval::Image scoreImage(board,EvalParams{});
    const int tie=chip_eval::positionalScore(board,scoreImage);
    Command pair;
    pair.depth=0;
    pair.orderedThreshold=draw(tie);
    if (!require(tie>0 && execute(board,scoreImage,pair).state==State::AtLeast,
                 "ROM draw accepts its positional tie")) return false;
    pair.orderedThreshold=draw(tie+1);
    if (!require(execute(board,scoreImage,pair).state==State::Below,
                 "one more point of draw tie rejects the same ROM bound")) return false;
    pair.orderedThreshold=ordinary(1);
    if (!require(execute(board,scoreImage,pair).state==State::Below,
                 "a positive draw tie never crosses into ordinary gain")) return false;
    board.setFen("8/8/4P3/4K3/8/8/8/7k w - - 0 1");
    const chip_eval::Image winningImage(board,EvalParams{});
    const int winTie=chip_eval::positionalScore(board,winningImage);
    pair.orderedThreshold=theoretical(1,winTie);
    const auto orderedWin=execute(board,winningImage,pair);
    if (!require(orderedWin.state==State::AtLeast && orderedWin.counts.romWins==1,
                 "ROM win accepts the theoretical word and the positional tie")) return false;
    ++*pair.orderedThreshold;
    if (!require(execute(board,winningImage,pair).state==State::Below,
                 "a higher positional tie rejects the same theoretical win")) return false;

    std::cout << "ASIC functional checks passed\n";
    return true;
}
} // namespace nb::asic
