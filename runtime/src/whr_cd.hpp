#pragma once
// WHR-Native 0.4.0: high-throughput Mode 2 Form 1 CD reader for Switch SD card.
// - Zero-copy shared state (std::function copies the functor without duplicating buffers).
// - Unbuffered FILE* (no libc double-buffering on large SD reads).
// - Tracks physical file position to skip redundant fseeko() calls on sequential reads.
// - 8-set x 8-way (64 pages) x 64-sector (128 KiB logical) LRU cache for interleaved
//   audio / voice / filesystem streams (~9.6 MiB total RAM).
// - Direct multi-sector streaming path (up to 256 sectors = 512 KiB logical) for large
//   level, transition, music, and FMV reads without evicting cached audio/voice streams.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace whr {

struct CD {
    static constexpr std::size_t physical = 2352;
    static constexpr std::size_t logical = 2048;
    static constexpr std::size_t prefix = 24;
    static constexpr std::size_t batch = 64;          // 128 KiB logical per cache page
    static constexpr std::size_t stream_max = 256;    // 512 KiB logical per direct stream read
    static constexpr std::size_t stream_thresh = 16;  // bypass cache for >= 32 KiB reads
    static constexpr std::size_t ways = 8;
    static constexpr std::size_t sets = 8;

    static bool matches(std::FILE *f, std::uint64_t n) {
        if (n % physical || n < 17 * physical) return false;
        unsigned char hdr[31]{};
        if (std::fseek(f, 16 * physical, SEEK_SET) || std::fread(hdr, 1, sizeof hdr, f) != sizeof hdr)
            return false;
        return hdr[15] == 2 && !(hdr[18] & 0x20) && std::memcmp(hdr + prefix, "\001CD001\001", 7) == 0;
    }

    struct Page {
        std::uint64_t first = 0;
        std::uint64_t used = 0;
        std::size_t cached = 0;
    };

    struct State {
        std::FILE *file = nullptr;
        std::uint64_t sectors = 0;
        std::uint64_t tick = 0;
        std::uint64_t reads = 0;
        std::uint64_t stream_reads = 0;
        std::uint64_t seeks = 0;
        std::uint64_t file_sector = ~std::uint64_t{0};  // unknown until first seek
        std::size_t current = 0;
        std::array<Page, sets * ways> pages{};
        std::vector<unsigned char> store;
        std::vector<unsigned char> stream_buf;

        State(std::FILE *f, std::uint64_t n)
            : file(f),
              sectors(n / physical),
              store(sets * ways * batch * physical),
              stream_buf(stream_max * physical) {
            if (file) std::setvbuf(file, nullptr, _IONBF, 0);
        }

        bool seek_to(std::uint64_t sector) {
            if (file_sector == sector) return true;
            const std::uint64_t byte_off = sector * physical;
#if defined(_POSIX_VERSION) || defined(__SWITCH__) || defined(__linux__)
            if (::fseeko(file, static_cast<off_t>(byte_off), SEEK_SET) != 0) {
                file_sector = ~std::uint64_t{0};
                return false;
            }
#else
            if (byte_off > 0x7fffffffULL || std::fseek(file, static_cast<long>(byte_off), SEEK_SET) != 0) {
                file_sector = ~std::uint64_t{0};
                return false;
            }
#endif
            file_sector = sector;
            ++seeks;
            return true;
        }

        bool find_cached(std::uint64_t sector, std::size_t &page_idx) {
            const auto first = (sector / batch) * batch;
            if (pages[current].cached && pages[current].first == first) {
                pages[current].used = ++tick;
                page_idx = current;
                return sector - first < pages[current].cached;
            }
            const std::size_t start = ((sector / batch) % sets) * ways;
            for (std::size_t j = start; j < start + ways; ++j) {
                if (pages[j].cached && pages[j].first == first) {
                    current = j;
                    pages[j].used = ++tick;
                    page_idx = j;
                    return sector - first < pages[j].cached;
                }
            }
            return false;
        }

        bool fetch(std::uint64_t sector) {
            const auto block = sector / batch;
            const auto first = block * batch;
            const std::size_t start = (block % sets) * ways;
            if (pages[current].cached && pages[current].first == first) {
                pages[current].used = ++tick;
                return sector - first < pages[current].cached;
            }
            std::size_t pick = start;
            for (std::size_t j = start; j < start + ways; ++j) {
                if (pages[j].cached && pages[j].first == first) {
                    current = j;
                    pages[j].used = ++tick;
                    return sector - first < pages[j].cached;
                }
                if (pages[j].used < pages[pick].used) pick = j;
            }
            Page &p = pages[pick];
            p = {};
            if (!seek_to(first)) return false;
            const auto want = std::min<std::uint64_t>(batch, sectors - first);
            ++reads;
            const std::size_t got = std::fread(store.data() + pick * batch * physical, physical, want, file);
            if (got == 0) {
                file_sector = ~std::uint64_t{0};
                return false;
            }
            file_sector = first + got;
            p.first = first;
            p.cached = got;
            p.used = ++tick;
            current = pick;
            return sector - first < got;
        }
    };

    std::shared_ptr<State> state;
    std::uint64_t sectors = 0;  // kept for compatibility with existing checks

    CD(std::FILE *f, std::uint64_t n) : state(std::make_shared<State>(f, n)), sectors(n / physical) {}

    std::uint64_t reads() const { return state ? state->reads : 0; }
    std::uint64_t stream_reads() const { return state ? state->stream_reads : 0; }
    std::uint64_t seeks() const { return state ? state->seeks : 0; }

    std::size_t operator()(std::uint64_t off, void *out, std::size_t requested) const {
        if (!state || !requested) return 0;
        State &s = *state;
        const std::uint64_t total_logical = s.sectors * logical;
        auto *dst = static_cast<unsigned char *>(out);
        std::size_t copied = 0;

        while (copied < requested && off < total_logical) {
            const auto sector = off / logical;
            const std::size_t skip = static_cast<std::size_t>(off % logical);
            const std::size_t remaining = requested - copied;

            // Serve from cache immediately if already resident.
            std::size_t cached_idx = 0;
            if (s.find_cached(sector, cached_idx)) {
                const Page &p = s.pages[cached_idx];
                const std::size_t avail_secs = p.cached - static_cast<std::size_t>(sector - p.first);
                const unsigned char *base = s.store.data() + (cached_idx * batch + static_cast<std::size_t>(sector - p.first)) * physical;
                if (skip == 0 && remaining >= logical) {
                    const std::size_t nsecs = std::min<std::size_t>(avail_secs, remaining / logical);
                    for (std::size_t i = 0; i < nsecs; ++i) {
                        std::memcpy(dst + copied + i * logical, base + i * physical + prefix, logical);
                    }
                    const std::size_t bytes = nsecs * logical;
                    copied += bytes;
                    off += bytes;
                    continue;
                }
                const std::size_t len = std::min(logical - skip, remaining);
                std::memcpy(dst + copied, base + prefix + skip, len);
                copied += len;
                off += len;
                continue;
            }

            // Fast contiguous streaming bypass for large uncached reads (level loads, transitions, music, FMVs).
            // Does not evict cached small audio/voice/FS pages.
            const std::size_t whole_secs_left = (skip == 0) ? (remaining / logical) : 0;
            if (whole_secs_left >= stream_thresh) {
                const std::size_t want = static_cast<std::size_t>(
                    std::min<std::uint64_t>(std::min<std::size_t>(whole_secs_left, stream_max), s.sectors - sector));
                if (!s.seek_to(sector)) break;
                ++s.stream_reads;
                const std::size_t got = std::fread(s.stream_buf.data(), physical, want, s.file);
                if (got == 0) {
                    s.file_sector = ~std::uint64_t{0};
                    break;
                }
                s.file_sector = sector + got;
                const unsigned char *src = s.stream_buf.data() + prefix;
                for (std::size_t i = 0; i < got; ++i) {
                    std::memcpy(dst + copied + i * logical, src + i * physical, logical);
                }
                const std::size_t bytes = got * logical;
                copied += bytes;
                off += bytes;
                continue;
            }

            // Standard cached page read (small/interleaved audio, voice, FS directory reads).
            if (!s.fetch(sector)) break;
            const Page &p = s.pages[s.current];
            const std::size_t len = std::min(logical - skip, remaining);
            std::memcpy(dst + copied,
                        s.store.data() + (s.current * batch + static_cast<std::size_t>(sector - p.first)) * physical + prefix + skip,
                        len);
            copied += len;
            off += len;
        }
        return copied;
    }
};

}  // namespace whr
