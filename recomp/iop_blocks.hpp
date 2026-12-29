#pragma once
#include "iop/block_decode.hpp"
#include "ps2/iop_live.hpp"
#include <cstdio>
#include <fstream>
#include <set>
#include <unordered_map>

namespace ps2::iop::offline {
using live::BlockInput;
#include "iop/block_emit.inc"

// Include callback code unreachable from _start. Match cpu.cpp's block
// boundaries and delay slots so the native dispatcher can compare every word.
inline int generate(int argc, char **argv) {
    if (argc != 7) {
        std::fprintf(stderr, "usage: ioprecomp --blocks snapshot.bin base text_bytes entry_offset output_prefix (hex numbers)\n");
        return 2;
    }
    using namespace block;
    try {
        const auto base = std::stoul(argv[3], nullptr, 16);
        const auto bytes = std::stoul(argv[4], nullptr, 16);
        const auto entry = std::stoul(argv[5], nullptr, 16);
        std::string prefix(argv[6]);
        if (base >= kRamSize || bytes > kRamSize - base || entry >= bytes || ((base | bytes | entry) & 3))
            throw std::runtime_error("invalid module range");
        const std::string name = prefix.substr(prefix.find_last_of("/\\") + 1);
        if (name.empty() || name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos)
            throw std::runtime_error("invalid output prefix");
        std::ifstream in(argv[2], std::ios::binary);
        std::vector<std::uint32_t> w(bytes / 4);
        if (!in.read(reinterpret_cast<char *>(w.data()), bytes)) throw std::runtime_error("short snapshot");
        std::set<unsigned> starts{0, static_cast<unsigned>(entry / 4)};
        for (unsigned i = 0; i < w.size(); ++i) {
            const auto d = decode(w[i]);
            if (!in_block(d.op)) starts.insert(i + 1);
            if (!ends_block(d.op)) continue;
            starts.insert(i + 2);
            if (d.op == kJ || d.op == kJal) starts.insert((w[i] & 0x03ffffffu) - base / 4);
            else if (d.op != kJr && d.op != kJalr) starts.insert(i + 1 + simm(w[i]));
        }
        std::vector<BlockInput> batch;
        unsigned part = 0, total = 0;
        auto flush = [&] {
            if (batch.empty()) return;
            const auto suffix = "_" + std::to_string(part++);
            std::ofstream out(prefix + suffix + ".cpp");
            out << generate_cluster_cpp(batch, 0, "register_" + name + suffix);
            if (!out.flush()) throw std::runtime_error("cannot write block cluster");
            total += batch.size();
            batch.clear();
        };
        for (unsigned i : starts) {
            if (i >= w.size()) continue;
            unsigned n = 0;
            while (n < kMaxBlock && i + n < w.size()) {
                const auto op = decode(w[i + n]).op;
                if (!in_block(op)) break;
                if (ends_block(op)) {
                    if (n + 1 < kMaxBlock && i + n + 1 < w.size()) {
                        const auto slot = decode(w[i + n + 1]).op;
                        if (in_block(slot) && !ends_block(slot)) n += 2;
                    }
                    break;
                }
                ++n;
            }
            if (!n) continue;
            if (n >= kMaxBlock - 1) starts.insert(i + n);
            batch.push_back({static_cast<std::uint32_t>(base + i * 4), 0, {w.begin() + i, w.begin() + i + n}});
            if (batch.size() == 96) flush();
        }
        flush();
        if (!total) throw std::runtime_error("no blocks");
        std::printf("%s %u %u\n", name.c_str(), part, total);
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "ioprecomp: %s\n", e.what());
        return 1;
    }
}
}
