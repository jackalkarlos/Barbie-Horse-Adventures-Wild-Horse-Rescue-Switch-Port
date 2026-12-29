#include "ps2/iop_live.hpp"

#include "iop.hpp"

#if defined(__EMSCRIPTEN__) || defined(__SWITCH__)

namespace ps2::iop::live {
std::atomic<bool> g_ready{false};
void start(const std::string &) {}
bool active() { return false; }
std::uint32_t hot_threshold() { return 100; }
void note_hot(std::uint32_t, std::uint64_t, const std::uint32_t *, std::uint16_t) {}
std::vector<CompiledBlock> take() { return {}; }
std::vector<CompiledBlock> compile_now(const std::vector<BlockInput> &, const std::string &) { return {}; }
std::uint64_t block_hash(std::uint32_t p, const std::uint32_t *words, std::uint16_t n) {
    std::uint64_t h = 0xCBF29CE484222325ull;
    h = (h ^ p) * 0x100000001B3ull;
    h = (h ^ n) * 0x100000001B3ull;
    for (std::uint16_t i = 0; i < n; ++i) h = (h ^ words[i]) * 0x100000001B3ull;
    return h;
}
}  // namespace ps2::iop::live

#else

#include "../live_build.hpp"
#include "ps2/os.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;
namespace lb = ::ps2::live;

namespace ps2::iop::live {

std::atomic<bool> g_ready{false};

namespace {

using Clock = lb::Clock;

constexpr const char *kGeneratorVersion = "iop-live-v1";
constexpr std::size_t kFew = 8;  // blocks

struct ExportEntry {
    std::uint32_t p;
    std::uint64_t hash;
    NativeFn fn;
};

struct State {
    std::mutex mutex;
    std::condition_variable wake;
    std::vector<BlockInput> pending;
    std::vector<CompiledBlock> done;
    std::unordered_set<std::uint64_t> seen;  // deduplicates queued/compiled (p, hash)
    fs::path cache;
    fs::path compiler;
    std::uint64_t stamp = 0;
    std::vector<std::string> flags;
    // The compiler runs beside the game, so it is started seldom and for many blocks at once: a block has to be worth it (`hot` runs
    // in 4 seconds, about 8 a frame), and the worker waits until `chunk` blocks are there or the oldest one has waited `delay_ms`. Their libraries are in the cache at the next start.
    std::uint32_t hot = 2000;
    int delay_ms = 20000;
    std::size_t chunk = 128;
    bool stopping = false;
    bool end_asked = false;             // stop_at_run_end was called (the thread that ends the run)
    std::atomic<bool> working{false};   // the worker makes a library (set under mutex)
    std::atomic<bool> cancel{false};
    bool worker = false;
    bool active = false;
    bool keep_work = false;
    bool stats = false;
    int failures = 0;
    int libraries = 0;                  // these three are the worker's, for print_stats
    double compiler_seconds = 0, compiler_cpu = 0;
    Clock::time_point began = Clock::now();
};

State *g = nullptr;  // never freed: background worker may still be running at process exit

void say(const char *format, auto... args) {
    const double secs = g ? lb::seconds_since(g->began) : 0.0;
    std::fprintf(stderr, "[iop-live +%.1fs] ", secs);
    if constexpr (sizeof...(args) == 0) std::fputs(format, stderr);
    else std::fprintf(stderr, format, args...);
    std::fprintf(stderr, "\n");
}

std::uint64_t make_stamp(const std::vector<std::string> &flags) {
    std::uint64_t h = 0xCBF29CE484222325ull;
    h = lb::fnv(h, kGeneratorVersion, std::strlen(kGeneratorVersion));
    for (const std::string &f : flags) h = lb::fnv(h, f.data(), f.size() + 1);
    const std::size_t ctx_size = sizeof(NativeCtx);
    h = lb::fnv(h, &ctx_size, sizeof ctx_size);
    return h;
}

std::vector<std::string> compile_flags() {
    std::string opt = "-O2";
    if (const std::string v = ps2::os::env("PS2_IOP_LIVE_OPT"); !v.empty()) opt = v;
    return lb::compile_flags(opt);
}

bool is_cache_library(const fs::path &p, std::string &prefix) {
    const std::string name = ps2::os::utf8(p.filename());
    const std::size_t dash = name.find('-');
    if (dash != 8 || !name.ends_with(lb::kLibraryExtension)) return false;
    for (std::size_t i = 0; i < 8; ++i)
        if (!std::isxdigit(static_cast<unsigned char>(name[i]))) return false;
    prefix = name.substr(0, 8);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------- codegen

#include "block_emit.inc"

// ---------------------------------------------------------------------------------------------------------------- loading & building

bool load_library(const fs::path &path, std::uint64_t expected_stamp, std::vector<CompiledBlock> &out_list) {
    void *library = lb::open_library(path);
    if (!library) return false;
    using StampFn = std::uint64_t (*)();
    using InitFn = const ExportEntry *(*)(std::uint32_t *);
    const auto stamp = reinterpret_cast<StampFn>(lb::find_symbol(library, "ps2_iop_live_stamp"));
    const auto init = reinterpret_cast<InitFn>(lb::find_symbol(library, "ps2_iop_live_init"));
    if (!stamp || !init || stamp() != expected_stamp) return false;
    std::uint32_t n = 0;
    const ExportEntry *table = init(&n);
    for (std::uint32_t i = 0; i < n; ++i) {
        if (!table[i].fn) continue;
        out_list.push_back(CompiledBlock{table[i].p, table[i].hash, table[i].fn});
    }
    return true;
}

bool build_batch(const std::vector<BlockInput> &batch, const fs::path &cache_dir, const fs::path &compiler,
                 const std::vector<std::string> &flags, std::uint64_t stamp, bool below_normal, bool keep_work,
                 const std::atomic<bool> *cancel, std::vector<CompiledBlock> &loaded_out, lb::Timing &timing) {
    std::uint64_t bh = 0xCBF29CE484222325ull;
    for (const BlockInput &b : batch) bh = lb::fnv(bh, &b.hash, sizeof b.hash);
    const std::string id = lb::hex(stamp >> 32, 8) + "-" + lb::hex(bh, 16);
    const fs::path final_lib = cache_dir / (id + lb::kLibraryExtension);

    std::error_code error;
    fs::create_directories(cache_dir, error);
    if (lb::is_file(final_lib)) {
        return load_library(final_lib, stamp, loaded_out);
    }

    const fs::path work = cache_dir / ("work-" + id);
    fs::create_directories(work, error);
    const fs::path src = work / "cluster.cpp";
    auto t0 = Clock::now();
    const std::string code = generate_cluster_cpp(batch, stamp);
    {
        std::ofstream f(src, std::ios::binary | std::ios::trunc);
        f.write(code.data(), static_cast<std::streamsize>(code.size()));
        if (!f) {
            if (!keep_work) fs::remove_all(work, error);
            return false;
        }
    }
    timing.generate = lb::seconds_since(t0);

    const fs::path tmp_lib = work / ("out" + std::string(lb::kLibraryExtension));
    lb::Job job;
    job.sources = {src};
    job.include_dir = work;
    job.work = work;
    job.library = tmp_lib;
    job.compiler = compiler;
    job.flags = flags;
    job.jobs = 1;
    job.below_normal = below_normal;
    job.starve = false;  // the game never waits for these: they stay below normal however long that takes
    job.cancel = cancel;
    job.say = [cancel](const std::string &msg) {
        if (cancel && cancel->load(std::memory_order_acquire)) return;
        say("%s", msg.c_str());
    };
    if (!lb::compile_and_link(job, timing)) {
        if (!keep_work) fs::remove_all(work, error);
        return false;
    }
    fs::rename(tmp_lib, final_lib, error);
    if (error) {
        fs::copy_file(tmp_lib, final_lib, fs::copy_options::overwrite_existing, error);
    }
    if (!keep_work) fs::remove_all(work, error);
    return load_library(final_lib, stamp, loaded_out);
}

void worker_loop() {
    for (;;) {
        std::vector<BlockInput> batch;
        {
            std::unique_lock lock(g->mutex);
            g->wake.wait(lock, [] { return g->stopping || !g->pending.empty(); });
            if (g->stopping) return;
            // The blocks of a sound driver's loop cross the threshold close together and belong into one library, where they jump
            // straight to each other.
            if (g->delay_ms > 0) {
                g->wake.wait_for(lock, std::chrono::milliseconds(g->delay_ms), [] { return g->stopping || g->pending.size() >= g->chunk; });
                if (g->stopping) return;
                // A few latecomers are not worth a start of the compiler yet: they wait ten times as long for more.
                if (g->pending.size() < kFew)
                    g->wake.wait_for(lock, std::chrono::milliseconds(g->delay_ms) * 9, [] { return g->stopping || g->pending.size() >= kFew; });
                if (g->stopping) return;
            }
            const std::size_t n = std::min(g->pending.size(), g->chunk);
            batch.assign(std::make_move_iterator(g->pending.begin()), std::make_move_iterator(g->pending.begin() + static_cast<std::ptrdiff_t>(n)));
            g->pending.erase(g->pending.begin(), g->pending.begin() + static_cast<std::ptrdiff_t>(n));
            g->working = true;
        }

        std::vector<CompiledBlock> built;
        lb::Timing timing;
        if (build_batch(batch, g->cache, g->compiler, g->flags, g->stamp, true, g->keep_work, &g->cancel, built, timing)) {
            {
                std::lock_guard lock(g->mutex);
                for (const CompiledBlock &cb : built) {
                    g->seen.insert(cb.hash);
                    g->done.push_back(cb);
                }
                if (!built.empty()) g_ready.store(true, std::memory_order_release);
            }
            ++g->libraries;
            g->compiler_seconds += timing.generate + timing.compile + timing.link;
            g->compiler_cpu += timing.cpu;
            say("compiled %zu hot IOP blocks in %.2fs (gen %.2fs, cc %.2fs, ld %.2fs, processor time %.2fs)",
                built.size(), timing.generate + timing.compile + timing.link, timing.generate, timing.compile, timing.link, timing.cpu);
        } else {
            if (++g->failures >= 3) {
                say("stopping IOP live compilation after %d failures", g->failures);
                std::lock_guard lock(g->mutex);
                g->worker = false;
                g->working = false;
                return;
            }
        }
        g->working = false;
    }
}

void stop_worker() {
    if (!g) return;
    g->cancel.store(true, std::memory_order_release);
    lb::stop_all();
    std::lock_guard lock(g->mutex);
    g->stopping = true;
    g->wake.notify_all();
}

// PS2_IOP_LIVE_STATS=1: said once, when the run ends
void print_stats() {
    say("%llu instructions ran as native code; %d libraries made in %.1f s (%.1f s of processor time), %zu blocks known",
        static_cast<unsigned long long>(g_native_run), g->libraries, g->compiler_seconds, g->compiler_cpu, g->seen.size());
}

// os::at_run_end: true once the worker makes no library any more. One that only waits for blocks uses nothing that goes with the process.
bool stop_at_run_end() {
    if (!g->end_asked) {
        stop_worker();
        if (g->stats) print_stats();
    }
    g->end_asked = true;
    return !g->working.load();
}

}  // namespace

std::uint64_t block_hash(std::uint32_t p, const std::uint32_t *words, std::uint16_t n) {
    std::uint64_t h = 0xCBF29CE484222325ull;
    h = lb::fnv(h, &p, sizeof p);
    h = lb::fnv(h, &n, sizeof n);
    h = lb::fnv(h, words, static_cast<std::size_t>(n) * 4u);
    return h;
}

void start(const std::string &cache) {
    if (g || cache.empty()) return;
    g = new State;
    g->cache = ps2::os::path(cache);
    g->flags = compile_flags();
    g->keep_work = !ps2::os::env("PS2_IOP_LIVE_KEEP").empty();
    if (const std::string v = ps2::os::env("PS2_IOP_LIVE_HOT"); !v.empty())
        g->hot = std::clamp<std::uint32_t>(static_cast<std::uint32_t>(std::strtoul(v.c_str(), nullptr, 10)), 1u, 1000000u);
    if (const std::string v = ps2::os::env("PS2_IOP_LIVE_DELAY_MS"); !v.empty())
        g->delay_ms = std::clamp<int>(std::atoi(v.c_str()), 0, 600000);
    if (const std::string v = ps2::os::env("PS2_IOP_LIVE_CHUNK"); !v.empty())
        g->chunk = std::clamp<std::size_t>(std::strtoul(v.c_str(), nullptr, 10), 1, 2048);
    lb::use_environment();
    g->stamp = make_stamp(g->flags);

    g->stats = !ps2::os::env("PS2_IOP_LIVE_STATS").empty();

    // Load cached cluster libraries from earlier runs and clean up stale versions / unfinished work dirs.
    std::size_t loaded = 0, files = 0;
    std::error_code error;
    if (fs::is_directory(g->cache, error)) {
        const std::string mine = lb::hex(g->stamp >> 32, 8);
        std::vector<fs::path> libraries;
        for (const auto &e : fs::directory_iterator(g->cache, error)) {
            std::string prefix;
            if (e.is_regular_file() && is_cache_library(e.path(), prefix)) {
                if (prefix == mine) libraries.push_back(e.path());
                else fs::remove(e.path(), error);
            } else if (e.is_directory() && ps2::os::utf8(e.path().filename()).rfind("work-", 0) == 0) {
                fs::remove_all(e.path(), error);
            }
        }
        std::sort(libraries.begin(), libraries.end());
        for (const fs::path &p : libraries) {
            std::vector<CompiledBlock> entries;
            if (load_library(p, g->stamp, entries)) {
                std::lock_guard lock(g->mutex);
                for (const CompiledBlock &cb : entries) {
                    g->seen.insert(cb.hash);
                    g->done.push_back(cb);
                }
                loaded += entries.size();
                ++files;
            } else {
                fs::remove(p, error);
            }
        }
        if (loaded) g_ready.store(true, std::memory_order_release);
    }
    if (files) say("loaded %zu compiled IOP blocks from %zu files in %s", loaded, files, cache.c_str());

    g->compiler = lb::find_compiler();
    if (g->compiler.empty()) {
        g->active = loaded > 0;
        if (!g->active) say("no C++ compiler found: hot IOP blocks stay in the interpreter");
        return;
    }
    g->worker = true;
    g->active = true;
    say("compiling hot IOP blocks with %s, into %s", ps2::os::utf8(g->compiler).c_str(), cache.c_str());
    ps2::os::at_exit(stop_worker);
    ps2::os::at_run_end(stop_at_run_end);
    std::thread([] { worker_loop(); }).detach();
}

bool active() { return g && g->active; }

std::uint32_t hot_threshold() { return g ? g->hot : 100u; }

void note_hot(std::uint32_t p, std::uint64_t hash, const std::uint32_t *words, std::uint16_t n) {
    if (!g || !g->worker || n == 0) return;
    std::lock_guard lock(g->mutex);
    if (!g->worker || g->stopping) return;
    if (!g->seen.insert(hash).second) return;
    BlockInput in;
    in.p = p;
    in.hash = hash;
    in.words.assign(words, words + n);
    g->pending.push_back(std::move(in));
    g->wake.notify_one();
}

std::vector<CompiledBlock> take() {
    if (!g) return {};
    std::lock_guard lock(g->mutex);
    g_ready.store(false, std::memory_order_release);
    std::vector<CompiledBlock> out;
    out.swap(g->done);
    return out;
}

std::vector<CompiledBlock> compile_now(const std::vector<BlockInput> &blocks, const std::string &work_dir) {
    if (blocks.empty() || work_dir.empty()) return {};
    const fs::path compiler = lb::find_compiler();
    if (compiler.empty()) return {};
    const std::vector<std::string> flags = compile_flags();
    const std::uint64_t stamp = make_stamp(flags);
    std::vector<CompiledBlock> out;
    lb::Timing timing;
    if (!build_batch(blocks, ps2::os::path(work_dir), compiler, flags, stamp, false, false, nullptr, out, timing)) return {};
    if (!g) g = new State;
    {
        std::lock_guard lock(g->mutex);
        for (const CompiledBlock &cb : out) {
            g->seen.insert(cb.hash);
            g->done.push_back(cb);
        }
        if (!out.empty()) g_ready.store(true, std::memory_order_release);
    }
    return out;
}

}  // namespace ps2::iop::live

#endif
