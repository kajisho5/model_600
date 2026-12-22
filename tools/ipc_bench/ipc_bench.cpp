// OBS プラグインと別プロセスの本体の間で、音声を同期で往復させる時間を測る。
// 設計：sw-audio の docs/design/sw_audio_for_obs_model600.md §3。製品には含めない。
//   ipc_bench [1 条件の秒数]   親が OBS 役（通常の優先度）、子が本体役（通常／高い優先度）。
#include "dsp-core.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#if defined(_WIN32)
#  include <avrt.h>
#  include <mmsystem.h>
#else
#  include <sys/socket.h>
#  include <sys/wait.h>
#  if defined(__APPLE__)
#    include <mach/mach.h>
#    include <mach/mach_time.h>
#  endif
#endif

using namespace sw::model600;
using Clock = std::chrono::steady_clock;

constexpr int kFilters = 8, kFrames = 1024, kCh = 2, kRate = 48000;
constexpr std::size_t kFloats = std::size_t{kFrames} * kCh;
struct Shared {
    std::atomic<int> quit{0}, priority_ok{0};
    alignas(128) float audio[kFilters][kFloats];
};

[[noreturn]] static void die(const char* what) { std::fprintf(stderr, "failed: %s\n", what); std::exit(1); }

// 通知。to_engine が true なら OBS 役から本体役へ。
#if defined(_WIN32)
struct Link { HANDLE go = nullptr, done = nullptr; };
static void notify(Link& l, bool to_engine) { SetEvent(to_engine ? l.go : l.done); }
static bool wait_for(Link& l, bool to_engine) { return WaitForSingleObject(to_engine ? l.go : l.done, INFINITE) == WAIT_OBJECT_0; }
#else
struct Link { int obs = -1, engine = -1; };
static void notify(Link& l, bool to_engine) { const char b = 1; if (write(to_engine ? l.obs : l.engine, &b, 1) != 1) die("write"); }
static bool wait_for(Link& l, bool to_engine) { char b; return read(to_engine ? l.engine : l.obs, &b, 1) == 1; }
#endif

static bool raise_priority() {
#if defined(_WIN32)
    DWORD task = 0;
    return AvSetMmThreadCharacteristicsW(L"Pro Audio", &task) != nullptr;
#elif defined(__APPLE__)
    mach_timebase_info_data_t tb; mach_timebase_info(&tb);
    const auto ticks = [&](double ms) { return static_cast<std::uint32_t>(ms * 1e6 * tb.denom / tb.numer); };
    thread_time_constraint_policy_data_t p{ticks(1000.0 * kFrames / kRate), ticks(2.0), ticks(5.0), 1};
    return thread_policy_set(mach_thread_self(), THREAD_TIME_CONSTRAINT_POLICY, reinterpret_cast<thread_policy_t>(&p),
                             THREAD_TIME_CONSTRAINT_POLICY_COUNT) == KERN_SUCCESS;
#else
    sched_param p{}; p.sched_priority = 10;
    return pthread_setschedparam(pthread_self(), SCHED_FIFO, &p) == 0;
#endif
}

static int engine_main(Shared* sh, std::vector<Link> links, bool high) {
    std::vector<std::thread> threads;
    for (int i = 0; i < kFilters; ++i) threads.emplace_back([&, i] {
        if (high && raise_priority()) sh->priority_ok.fetch_add(1);
        auto e = std::make_unique<dsp::Engine>(static_cast<Mode>(i % kModeCount));
        e->prepare(static_cast<float>(kRate), kCh);
        float* ch[kCh] = {sh->audio[i], sh->audio[i] + kFrames};
        while (wait_for(links[i], true) && !sh->quit.load()) { e->process_block(ch, kCh, kFrames); notify(links[i], false); }
    });
    for (auto& t : threads) t.join();
    return 0;
}

static void print_row(const char* name, bool load, std::vector<double> all) {
    std::sort(all.begin(), all.end());
    const auto q = [&](double f) { return all[static_cast<std::size_t>(f * static_cast<double>(all.size() - 1))]; };
    const auto over = [&](double lim) { return 100.0 * static_cast<double>(all.end() - std::upper_bound(all.begin(), all.end(), lim)) / static_cast<double>(all.size()); };
    std::printf("| %s | %s | %zu | %.2f | %.2f | %.2f | %.2f | %.3f %% | %.3f %% |\n", name, load ? "all cores busy" : "idle", all.size(),
                q(.5), q(.99), q(.999), all.back(), over(10.0), over(1000.0 * kFrames / kRate));
    std::fflush(stdout);
}

static void measure(const char* self, int secs, bool high, bool load) {
    std::vector<Link> links(kFilters);
#if defined(_WIN32)
    const std::string id = std::to_string(GetCurrentProcessId()) + (high ? "h" : "n") + (load ? "l" : "i");
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), ("m600b_" + id).c_str());
    auto* sh = map ? static_cast<Shared*>(MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 0)) : nullptr;
    if (!sh) die("shared memory");
    for (int i = 0; i < kFilters; ++i) {
        links[i].go = CreateEventA(nullptr, FALSE, FALSE, ("m600b_g" + id + std::to_string(i)).c_str());
        links[i].done = CreateEventA(nullptr, FALSE, FALSE, ("m600b_d" + id + std::to_string(i)).c_str());
        if (!links[i].go || !links[i].done) die("event");
    }
    std::string cmd = std::string("\"") + self + "\" --engine " + id + (high ? " 1" : " 0");
    STARTUPINFOA si{}; si.cb = sizeof si; PROCESS_INFORMATION pi{};
    if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) die("CreateProcess");
#else
    (void)self;
    void* mem = mmap(nullptr, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
    if (mem == MAP_FAILED) die("mmap");
    auto* sh = static_cast<Shared*>(mem);
    for (auto& l : links) { int s[2]; if (socketpair(AF_UNIX, SOCK_STREAM, 0, s) != 0) die("socketpair"); l = {s[0], s[1]}; }
    const pid_t child = fork();   // この時点で親のスレッドは 1 本だけ
    if (child < 0) die("fork");
    if (child == 0) _exit(engine_main(sh, links, high));
#endif
    std::atomic<bool> stop{false};
    std::vector<std::thread> burners;
    if (load) for (unsigned i = 0; i < std::thread::hardware_concurrency(); ++i) burners.emplace_back([&] { while (!stop.load(std::memory_order_relaxed)) {} });

    const int blocks = secs * kRate / kFrames, warmup = 20;
    std::vector<std::vector<double>> ms(kFilters);
    std::vector<std::thread> threads;
    for (int i = 0; i < kFilters; ++i) threads.emplace_back([&, i] {
        std::vector<float> in(kFloats), out(kFloats);
        for (std::size_t k = 0; k < kFloats; ++k) in[k] = 0.1f * std::sin(static_cast<float>(k) * 0.05f);
        ms[i].reserve(blocks);
        auto next = Clock::now();
        for (int b = 0; b < blocks + warmup; ++b) {
            next += std::chrono::nanoseconds(1000000000LL * kFrames / kRate);
            std::this_thread::sleep_until(next);
            const auto t0 = Clock::now();
            std::copy(in.begin(), in.end(), sh->audio[i]);
            notify(links[i], true);
            if (!wait_for(links[i], false)) die("engine stopped");
            std::copy(sh->audio[i], sh->audio[i] + kFloats, out.begin());
            const double t = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            if (b >= warmup) ms[i].push_back(t);
        }
    });
    for (auto& t : threads) t.join();
    stop = true;
    for (auto& t : burners) t.join();
    sh->quit = 1;
    for (auto& l : links) notify(l, true);
#if defined(_WIN32)
    WaitForSingleObject(pi.hProcess, 10000);
#else
    int st = 0; waitpid(child, &st, 0);
#endif
    std::vector<double> all;
    for (const auto& v : ms) all.insert(all.end(), v.begin(), v.end());
    print_row(high ? (sh->priority_ok.load() == kFilters ? "high" : "high (refused)") : "normal", load, std::move(all));
}

// 比較用：今の MODEL 600 と同じく、OBS のスレッドの中で処理する。
static void measure_in_process(int secs, bool load) {
    std::atomic<bool> stop{false};
    std::vector<std::thread> burners;
    if (load) for (unsigned i = 0; i < std::thread::hardware_concurrency(); ++i) burners.emplace_back([&] { while (!stop.load(std::memory_order_relaxed)) {} });
    const int blocks = secs * kRate / kFrames, warmup = 20;
    std::vector<std::vector<double>> ms(kFilters);
    std::vector<std::thread> threads;
    for (int i = 0; i < kFilters; ++i) threads.emplace_back([&, i] {
        auto e = std::make_unique<dsp::Engine>(static_cast<Mode>(i % kModeCount));
        e->prepare(static_cast<float>(kRate), kCh);
        std::vector<float> in(kFloats), buf(kFloats);
        for (std::size_t k = 0; k < kFloats; ++k) in[k] = 0.1f * std::sin(static_cast<float>(k) * 0.05f);
        float* ch[kCh] = {buf.data(), buf.data() + kFrames};
        auto next = Clock::now();
        for (int b = 0; b < blocks + warmup; ++b) {
            next += std::chrono::nanoseconds(1000000000LL * kFrames / kRate);
            std::this_thread::sleep_until(next);
            const auto t0 = Clock::now();
            std::copy(in.begin(), in.end(), buf.begin());
            e->process_block(ch, kCh, kFrames);
            const double t = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            if (b >= warmup) ms[i].push_back(t);
        }
    });
    for (auto& t : threads) t.join();
    stop = true;
    for (auto& t : burners) t.join();
    std::vector<double> all;
    for (const auto& v : ms) all.insert(all.end(), v.begin(), v.end());
    print_row("(in process, as today)", load, std::move(all));
}

int main(int argc, char** argv) {
#if defined(_WIN32)
    timeBeginPeriod(1);
    if (argc == 4 && std::string(argv[1]) == "--engine") {
        const std::string id = argv[2];
        HANDLE map = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, ("m600b_" + id).c_str());
        auto* sh = map ? static_cast<Shared*>(MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 0)) : nullptr;
        if (!sh) die("engine: shared memory");
        std::vector<Link> links(kFilters);
        for (int i = 0; i < kFilters; ++i) {
            links[i].go = OpenEventA(EVENT_ALL_ACCESS, FALSE, ("m600b_g" + id + std::to_string(i)).c_str());
            links[i].done = OpenEventA(EVENT_ALL_ACCESS, FALSE, ("m600b_d" + id + std::to_string(i)).c_str());
            if (!links[i].go || !links[i].done) die("engine: event");
        }
        return engine_main(sh, links, argv[3][0] == '1');
    }
#endif
    const int secs = argc > 1 ? std::max(1, std::atoi(argv[1])) : 20;
    std::printf("%d filters, %d frames (%.1f ms), %u hardware threads, %d s each\n\n", kFilters, kFrames, 1000.0 * kFrames / kRate, std::thread::hardware_concurrency(), secs);
    std::printf("| engine priority | CPU | blocks | median ms | 99 %% | 99.9 %% | max | over 10 ms | over 1 block |\n|---|---|---|---|---|---|---|---|---|\n");
    for (int round = 0; round < 2; ++round) {   // 2 回測り、たまたまの揺れと区別する
        for (bool load : {false, true}) {
            measure_in_process(secs, load);
            for (bool high : {false, true}) measure(argv[0], secs, high, load);
        }
    }
    return 0;
}
