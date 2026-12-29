// WHR-ARM only. Walk the ELF's MPG-backed overlays and the slots used by
// WHR's VU1 loader. No recordings, save states or examples as input.
#include "vu_ovly.hpp"
#include <algorithm>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
using Image = std::vector<std::uint8_t>;
static std::uint32_t word(const Image &v, unsigned i) {
    std::uint32_t x;
    std::memcpy(&x, v.data() + i, 4);
    return x;
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    std::ifstream elf(argv[1], std::ios::binary);
    Image data{std::istreambuf_iterator<char>(elf), {}};
    std::vector<ps2::vu_ovly::Overlay> overlays;
    const auto tables = ps2::vu_ovly::extract_from_bytes(data, 1, &overlays);
    if (!tables.ok || tables.rows_matched != 72 || tables.groups != 52)
        throw std::runtime_error("Expected WHR SLUS_206.64, 72 verified MPG chunks and 52 images");
    std::map<unsigned, const Image *> parts;
    std::set<unsigned> constants;
    for (const auto &o : overlays) {
        parts[o.row] = &o.bytes;
        for (unsigned pc = 0; pc < o.bytes.size(); pc += 8) {
            auto lo = word(o.bytes, pc), hi = word(o.bytes, pc+4);
            if (!(hi & 0x80000000u) && (lo >> 25) == 8 && ((lo >> 11) & 15) == 0)
                constants.insert((lo & 2047) * 8); // IADDIU viX,vi00,addr
        }
    }
    // WHR assigns slots by the longest member of each bank. The first
    // overlay's last pair is padding reused by the small startup routine.
    std::map<unsigned, unsigned> moved;
    unsigned tail = 0;
    auto bank = [&](std::initializer_list<unsigned> rows, unsigned trim = 0) {
        unsigned size = 0;
        for (auto row : rows) {
            moved[row] = tail;
            size = std::max(size, static_cast<unsigned>(parts.at(row)->size()));
        }
        if (size <= trim || tail + size > 16384) throw std::runtime_error("bad VU1 bank");
        tail += size - trim;
    };
    bank({70}, 8);
    bank({39});
    bank({21,23,24,25,28,31,34,37,38,40,41,42,43,45,47});
    bank({13,14,15,16,17,18});
    bank({19});
    bank({12});
    bank({9});
    bank({71});
    if (moved.at(21) != 0xb8 || moved.at(13) != 0x1260 || moved.at(71) != 0x3070)
        throw std::runtime_error("WHR bank layout mismatch");

    std::set<std::uint64_t> keys;
    const fs::path out = argv[2];
    fs::create_directories(out);
    for (const auto &o : overlays) {
        unsigned start = moved.contains(o.row) ? moved.at(o.row) : o.addr;
        unsigned end = start + o.bytes.size();
        if (end > 16384) return 1;
        Image image(16384, 0);
        std::copy(o.bytes.begin(),o.bytes.end(),image.begin()+start);
        std::set<unsigned> entries{start};
        for (unsigned pc = start; pc < end; pc += 8) {
            const auto lo = word(image,pc), hi = word(image,pc+4);
            // WHR's loader uses the pair after the ITOP prologue.
            if (lo == 0x800e06bdu && hi == 0x000002ffu) entries.insert(pc+8);
            if (hi & 0x40000000u) entries.insert(pc+16);
            if (hi & 0x80000000u) continue;
            const unsigned op = lo >> 25;
            if (op == 0x20 || op == 0x21 || op == 0x24 || op == 0x25) entries.insert(pc+16);
            // A drained pipeline may resume at the head or final pair
            // of a backward conditional loop in a relocated overlay.
            if (moved.contains(o.row) && op >= 0x28 && ps2::vu::is_branch(lo)) {
                auto target = ps2::vu::branch_target(lo,pc,16383u);
                if (target < pc) {
                    entries.insert(target);
                    entries.insert(pc+8);
                }
            }
        }
        if (moved.contains(o.row)) entries.insert(constants.begin(),constants.end());
        for (unsigned pc : entries) {
            if (pc < start || pc >= end || (!word(image,pc) && !word(image,pc+4))) continue;
            if (ps2::vu::branch_in_delay_slot(image.data(),16383u,pc)) continue;
            auto code = ps2::vu::reachable(image.data(),16383u,pc);
            // Don't guess bytes of a neighbouring overlay or stale RAM.
            if (code.empty() || code.front() < start || code.back() >= end) continue;
            auto key = ps2::vu::program_key_moved(image.data(),code,pc,16383u);
            if (!keys.insert(key).second) continue;
            char name[48];
            std::snprintf(name,sizeof name,"%016llX_%04X.bin",static_cast<unsigned long long>(key),pc);
            std::ofstream file(out/name,std::ios::binary);
            file.write(reinterpret_cast<const char *>(image.data()),image.size());
            file.close();
            if (!file) return 1;
            std::printf("%s %u %04X %zu\n",name,o.row,start,code.size());
        }
    }
    std::fprintf(stderr,"%zu verified MPG rows, %zu groups, %zu unique WHR entry keys\n",tables.rows_matched,tables.groups,keys.size());
}
