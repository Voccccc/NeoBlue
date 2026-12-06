#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <string_view>
#include <vector>
#include "chess_position.h"

namespace nb {

// One sorted index serves both the host's WDL lookup and the chip's narrower
// draw assertions. The third flag bit identifies entries visible to a chip.
class EndgameBook {
    std::vector<uint64_t> records;

    static uint64_t positionKey(const Board& board) {
        uint64_t best=~uint64_t(0);
        for (int flip : {0,7,56,63}) {
            const bool swap=bool(flip&56);
            std::array<unsigned,6> atoms{};
            size_t count=0;
            for (int rank=0;rank<8;++rank) for (int file=0;file<8;++file) {
                const int pc=board.sq[16*rank+file];
                if (!pc) continue;
                if (count==atoms.size()) return 0;
                const unsigned code=typeOf(pc)+6*((pc>0)==swap);
                atoms[count++]=(code<<6)|unsigned((8*rank+file)^flip);
            }
            std::sort(atoms.begin(),atoms.begin()+count);
            uint64_t key=0;
            while (count) key=(key<<10)|atoms[--count];
            best=std::min(best,(key<<1)|uint64_t((board.side>0)==swap));
        }
        return best;
    }

    unsigned flags(const Board& board) const {
        if (records.empty() || board.nonKingCount<2 || board.nonKingCount>4 || board.castle || board.ep>=0)
            return 0;
        const uint64_t key=positionKey(board);
        const auto hit=std::lower_bound(records.begin(),records.end(),key<<3);
        return hit!=records.end() && (*hit>>3)==key?unsigned(*hit&7):0;
    }

public:
    enum class Outcome { Unknown, Draw, Win, Loss };

    bool load(const std::string& path) {
        std::ifstream in(path,std::ios::binary);
        char header[8]{};
        if (!in.read(header,sizeof(header)) || std::string_view(header,sizeof(header))!="NBEND001") return false;
        std::vector<uint64_t> loaded;
        std::array<unsigned char,8> bytes{};
        while (in.read(reinterpret_cast<char*>(bytes.data()),bytes.size())) {
            uint64_t record=0;
            for (size_t i=bytes.size();i>0;--i) record=(record<<8)|bytes[i-1];
            const unsigned flag=record&7;
            if (!(flag==1 || flag==2 || flag==3 || flag==5) || !(record>>3)
                || (!loaded.empty() && loaded.back()>>3>=record>>3)) return false;
            loaded.push_back(record);
        }
        if (!in.eof() || in.bad() || in.gcount() || loaded.empty()) return false;
        records=std::move(loaded);
        return true;
    }

    size_t size() const { return records.size(); }

    Outcome probe(const Board& board) const {
        const auto kind=Outcome(flags(board)&3);
        // WDL alone proves a decisive result from a reset rule clock.
        return board.half && kind!=Outcome::Draw?Outcome::Unknown:kind;
    }

    bool chipDraw(const Board& board) const { return (flags(board)&4)!=0; }
};

} // namespace nb
