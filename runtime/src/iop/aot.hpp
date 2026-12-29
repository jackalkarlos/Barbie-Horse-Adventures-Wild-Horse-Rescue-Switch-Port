#pragma once
#include "ps2/iop_live.hpp"
#include <cstddef>
#include <cstring>
#include <unordered_map>

namespace ps2::iop::aot {
struct Entry {
    std::uint32_t p, count;
    const std::uint32_t *words;
    live::NativeFn fn;
};

// Only queried while building a block. The dispatcher's epoch checks handle
// code writes, JIT invalidation, resets and state loads after installation.
inline std::unordered_map<std::uint32_t, const Entry *> entries;
inline void add(const Entry *table, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) entries[table[i].p] = &table[i];
}
inline live::NativeFn lookup(std::uint32_t p, const std::uint32_t *words, unsigned n) {
    if (entries.empty()) return nullptr;
    const auto it = entries.find(p);
    if (it == entries.end()) return nullptr;
    const Entry &e = *it->second;
    if (e.count != n || std::memcmp(words, e.words, n * 4u)) return nullptr;
    return e.fn;
}
}
