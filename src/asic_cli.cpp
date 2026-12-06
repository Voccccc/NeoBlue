#include <charconv>
#include <iostream>
#include "asic.h"
#include "chip_model.h"
#include "endgame_book.h"

namespace nb::asic { bool selfTest(); }

namespace {
using namespace nb;
constexpr const char* Start="rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

template<typename Number>
bool decimal(const std::string& text, Number& value) {
    const auto converted=std::from_chars(text.data(),text.data()+text.size(),value);
    return converted.ec==std::errc{} && converted.ptr==text.data()+text.size();
}

bool readPosition(std::istream& in, Board& board, Move& previous) {
    std::string mode;
    if (!(in>>mode)) return false;
    if (mode=="startpos") {
        if (!board.setFen(Start)) return false;
    } else if (mode=="fen") {
        std::string fen;
        for (int field=0; field<6; ++field) {
            if (!(in>>mode)) return false;
            if (field) fen+=' ';
            fen+=mode;
        }
        if (!board.setFen(fen)) return false;
    } else return false;
    if (!(in>>mode)) return true;
    if (mode!="moves") return false;
    while (in>>mode) {
        Move move;
        if (!parseMove(board,mode,move) || captureKind(board,move)==KING) return false;
        board.make(move);
        previous=move;
    }
    return true;
}

bool readProbe(std::istream& in, asic::Command& request) {
    auto& c=request.controls;
    const std::pair<const char*,int*> numbers[] = {
        {"depth",&request.depth},{"threshold",&request.threshold},{"ply",&request.plyBase},
        {"fast_window",&c.fastWindow},{"stack",&c.stackLimit},{"attacks",&c.attackPlies},
        {"root_extensions",&c.rootExtensions},{"offset_depth",&c.offsetDepth},{"local_extensions",&c.extensionMask},
        {"repeat_matches",&c.repeatMatches},{"mating_white",&c.matingChecks[0]},{"mating_black",&c.matingChecks[1]},
        {"singular_white",&c.singularChecks[0]},{"singular_black",&c.singularChecks[1]}
    };
    const std::pair<const char*,bool*> flags[] = {{"rules",&c.rules},{"rom",&c.rom},
        {"near_repetition",&c.nearRepetition},{"ignore_stalemate",&c.ignoreStalemate},{"no_progress",&c.noProgress},{"draw_ties",&c.drawTies}};
    std::string key,text;
    std::optional<int> primary,tie;
    while (in>>key) {
        if (!(in>>text)) return false;
        if (key=="nodes") {
            if (!decimal(text,request.nodeLimit)) return false;
            continue;
        }
        int value;
        if (!decimal(text,value)) return false;
        if (key=="ordered_threshold") { request.orderedThreshold=value; continue; }
        if (key=="threshold_primary") { primary=value; continue; }
        if (key=="threshold_secondary") { tie=value; continue; }
        if (key=="offset_threshold") { request.offsetThreshold=value; continue; }
        auto number=std::find_if(std::begin(numbers),std::end(numbers),[&](auto pair) { return key==pair.first; });
        if (number!=std::end(numbers)) { *number->second=value; continue; }
        auto flag=std::find_if(std::begin(flags),std::end(flags),[&](auto pair) { return key==pair.first; });
        if (flag==std::end(flags) || (value!=0 && value!=1)) return false;
        *flag->second=value!=0;
    }
    if (primary || tie) {
        if (request.orderedThreshold || !primary || *primary<asic::ScoreMin || *primary>asic::ScoreMax
            || tie.value_or(0)<asic::ScoreMin || tie.value_or(0)>asic::ScoreMax) return false;
        const score_words::Score words{int16_t(*primary),int16_t(tie.value_or(0))};
        if (!score_words::supported(words)) return false;
        request.orderedThreshold=score_words::rank(words);
    }
    return true;
}

void report(const asic::Result& result) {
    const auto& c=result.counts;
    std::cout << "result status=" << asic::name(result.state) << " threshold=" << result.threshold
              << " nodes=" << c.nodes() << " full=" << c.full << " q=" << c.quiescence
              << " max_ply=" << c.maximumPly << " fast=" << c.fast << " slow=" << c.slow
              << " fast_decisions=" << c.fastDecisions << " cutoffs=" << c.cutoffs
              << " mating=" << c.mating << " singular=" << c.singular << " repetitions=" << c.exactRepeats
              << " near=" << c.nearRepeats << " no_progress=" << c.noProgress << " capture_mode=" << c.captureMode << " attack_mode=" << c.attackMode
              << " pawn_ext=" << c.pawnExtensions << " hung_ext=" << c.hungExtensions
              << " offsets=" << c.offsetTests << " root_ext=" << c.rootExtensions << " rom=" << c.romHits
              << " rom_wins=" << c.romWins;
    if (c.fortressDraws) std::cout<<" fortress_draws="<<c.fortressDraws;
    if (result.ordered) {
        const auto words=score_words::words(result.threshold);
        std::cout << " threshold_primary=" << words.primary << " threshold_secondary=" << words.secondary;
    }
    std::cout << " witness=";
    if (result.witness.empty()) std::cout << '-';
    for (size_t i=0; i<result.witness.size(); ++i)
        std::cout << (i?",":"") << moveUci(result.witness[i]);
    std::cout << std::endl;
}
} // namespace

int main(int argc, char** argv) {
    if (argc==2 && std::string(argv[1])=="--self-test") return nb::asic::selfTest()?0:1;
    if (argc!=1) return 2;
    Board board;
    board.setFen(Start);
    Move previous;
    std::optional<chip_eval::Image> image(std::in_place,board,EvalParams{});
    EndgameBook endgames;
    std::string line;
    while (std::getline(std::cin,line)) {
        std::istringstream in(line);
        std::string op,token;
        if (!(in>>op)) continue;
        if (op=="quit") break;
        if (op=="version") {
            std::cout << "asic protocol=1 data_bits=" << asic::DataBits << " address_bits=" << asic::BusAddressBits
                      << " move_bits=" << asic::MoveBusBits << " repetition=" << asic::RepetitionPlies
                      << " stack=" << asic::StackSlots << std::endl;
        } else if (op=="position" || op=="board") {
            Board next;
            Move last;
            if (!readPosition(in,next,last)) { std::cout << "error invalid_position" << std::endl; continue; }
            board=std::move(next);
            previous=last;
            if (op=="position") image.emplace(board,EvalParams{});
            std::cout << "ok checksum=" << image->checksum << std::endl;
        } else if (op=="config") {
            image->dump(std::cout);
        } else if (op=="endgames") {
            std::string path;
            std::getline(in>>std::ws,path);
            if (path.empty()) endgames=EndgameBook{};
            else if (!endgames.load(path)) { std::cout<<"error invalid_endgames"<<std::endl; continue; }
            std::cout<<"ok endgames="<<endgames.size()<<std::endl;
        } else if (op=="reg" || op=="ram") {
            std::string family,bankText,indexText,valueText,extra;
            int bank,index=0;
            uint32_t value;
            if (!(in>>family>>bankText) || (op=="ram" && !(in>>indexText)) || !(in>>valueText) || in>>extra
                || !decimal(bankText,bank) || (op=="ram" && !decimal(indexText,index)) || !decimal(valueText,value)) {
                std::cout << "error invalid_write" << std::endl;
                continue;
            }
            const bool ok=op=="ram"?image->writeTable(family,bank,index,value):image->writeRegister(family,bank,value);
            if (ok) std::cout << "ok checksum=" << image->checksum << std::endl;
            else std::cout << "error invalid_write" << std::endl;
        } else if (op=="moves") {
            using M=asic::MoveMode;
            const std::pair<const char*,M> modes[] = {{"all",M::All},{"captures",M::Captures},
                {"checks",M::Checks},{"evasions",M::Evasions},{"attacks",M::Attacks}};
            in>>token;
            auto mode=std::find_if(std::begin(modes),std::end(modes),[&](auto pair) { return token==pair.first; });
            if (mode==std::end(modes)) { std::cout << "error invalid_mode" << std::endl; continue; }
            std::cout << "moves";
            for (Move move : asic::generate(board,mode->second)) std::cout << ' ' << moveUci(move);
            std::cout << std::endl;
        } else if (op=="probe") {
            asic::Command request;
            request.previous=previous;
            request.endgames=endgames.size()?&endgames:nullptr;
            if (!readProbe(in,request)) { std::cout << "error invalid_probe" << std::endl; continue; }
            report(asic::execute(board,*image,request));
        } else std::cout << "error unknown_command" << std::endl;
    }
}
