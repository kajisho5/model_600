// Regression tests for bugs found by code review (Layer 1, headless).
// Each block names the user-visible symptom it guards against.
#include "dsp-core.hpp"
#include "shared-state.hpp"
#include "voice-command-multilingual.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace sw::model600;
using namespace sw::model600::dsp;

namespace {

int g_fails = 0;
void check(bool ok, const char* what, double got = 0.0) {
    std::printf("%s %s (%.3f)\n", ok ? "ok  " : "FAIL", what, got);
    if (!ok) ++g_fails;
}
void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

constexpr int kN = 480;
struct Feeder {
    std::vector<float> l = std::vector<float>(kN), r = std::vector<float>(kN);
    double phase = 0.0;
    // Runs `blocks` 10 ms blocks of a stereo sine; returns the peak of the last block.
    float run(Engine& e, int blocks, double hz, float amp) {
        float peak = 0.0f;
        for (int b = 0; b < blocks; ++b) {
            for (int i = 0; i < kN; ++i) {
                const float v = amp * static_cast<float>(std::sin(phase));
                phase += 2.0 * 3.14159265358979 * hz / 48000.0;
                l[static_cast<std::size_t>(i)] = v; r[static_cast<std::size_t>(i)] = v;
            }
            float* ch[2] = {l.data(), r.data()};
            e.process_block(ch, 2, kN);
            peak = 0.0f;
            for (float v : l) peak = std::max(peak, std::fabs(v));
        }
        return peak;
    }
};

void test_dsp() {
    {   // A saved GAME ceiling of -1 dB was ignored after loading a scene (stuck at -6 dB).
        auto e = std::make_unique<Engine>(MODE_GAME);
        e->prepare(48000.0f, 2);
        e->params().game_ceiling_db.store(-1.0f);
        Feeder f;
        const float pk = f.run(*e, 100, 1000.0, 0.8f);
        check(pk > 0.7f, "game ceiling loaded from settings is applied", static_cast<double>(pk));
    }
    {   // The COLLAB leveler measured its own output, so it only got half way to the target.
        auto e = std::make_unique<Engine>(MODE_COLLAB);
        e->prepare(48000.0f, 2);
        Feeder f;
        f.run(*e, 2000, 997.0, 0.105f);
        const float lufs = e->telemetry().lufs_s.load();
        check(std::fabs(lufs + 14.5f) < 0.7f, "collab leveler reaches the target loudness", static_cast<double>(lufs));
    }
    {   // HALL -> RADIO -> DRY replayed the old reverb tail.
        auto e = std::make_unique<Engine>(MODE_VOICE);
        e->prepare(48000.0f, 2);
        e->params().gate_enabled.store(0);
        e->params().space_fx.store(FX_HALL);
        Feeder f;
        f.run(*e, 200, 800.0, 0.3f);
        e->params().space_fx.store(FX_RADIO);
        f.run(*e, 300, 800.0, 0.0f);
        e->params().space_fx.store(FX_DRY);
        float pk = 0.0f;
        for (int i = 0; i < 20; ++i) pk = std::max(pk, f.run(*e, 1, 800.0, 0.0f));
        check(pk < 1.0e-4f, "no stale reverb tail after RADIO", static_cast<double>(pk));
    }
    {   // A calibration that clipped was applied anyway when started by voice.
        auto e = std::make_unique<Engine>(MODE_VOICE);
        e->prepare(48000.0f, 2);
        e->start_calibration(1.0f);
        Feeder f;
        f.run(*e, 130, 500.0, 1.2f);
        check(e->calibrator().done() && e->calibrator().result_clipped(), "clipped calibration is detected");
        check(!e->commit_calibration() && e->params().input_gain_db.load() == 0.0f, "clipped calibration is not applied");
    }
    {   // Voice "undo" after the ASMR scene left the gate and auto mono changed.
        Params p;
        const auto before = p.snapshot();
        p.apply_scene(SCENE_ASMR);
        const auto after = p.snapshot();
        p.game_ceiling_db.store(-2.0f);          // Moved by hand after the command.
        p.undo(before, after);
        check(p.gate_open_db.load() == before.f[2] && p.auto_mono.load() == before.i[4], "undo restores all a scene changed");
        check(p.game_ceiling_db.load() == -2.0f, "undo keeps later manual changes");
    }
    {   // Bypassing the voice unit mid-sentence kept ducking the other units, and froze the GR meter.
        SharedBus bus;
        bus.open(MODE_VOICE);
        auto e = std::make_unique<Engine>(MODE_VOICE);
        e->attach_bus(&bus);
        e->prepare(48000.0f, 2);
        Feeder f;
        f.run(*e, 100, 1100.0, 0.9f);
        float act = 0.0f;
        bus.read_voice_center(&act);
        check(act > 0.5f, "voice activity is published while talking", static_cast<double>(act));
        e->params().bypass.store(1);
        f.run(*e, 5, 1100.0, 0.9f);
        bus.read_voice_center(&act);
        check(act < 0.01f, "bypassed voice unit stops ducking others", static_cast<double>(act));
        check(e->telemetry().gr_db.load() > -0.01f, "GR meter returns to 0 in bypass", static_cast<double>(e->telemetry().gr_db.load()));
        // The source stopped delivering audio: meters / ducking stayed frozen forever.
        e->params().bypass.store(0);
        f.run(*e, 100, 1100.0, 0.9f);
        sleep_ms(400);
        bus.read_voice_center(&act);
        check(act < 0.01f, "ducking is released when the mic source stops", static_cast<double>(act));
        check(bus.my_slot().sample_peak_db.load() < -60.0f, "meters fall when the source stops",
              static_cast<double>(bus.my_slot().sample_peak_db.load()));
        check(bus.my_slot().signal_present.load() == 0, "signal lamp clears when the source stops");
    }
}

void test_audition() {
    AuditionRecorder a;
    a.prepare();
    a.start_record(8000.0f);
    for (int i = 0; i < 8000 * 3 + 2; ++i) a.capture(0.1f, 0.1f, 0.2f, 0.2f);
    check(a.playing(), "audition loops by itself after recording", a.state());
    a.stop();
    float fr[2] = {0.0f, 0.0f};
    a.capture(0.1f, 0.1f, 0.2f, 0.2f);
    a.playback(fr, 2);
    check(!a.playing() && !a.capturing(), "audition stays stopped");
}

void test_bus() {
    {   // After sleep / a long stall every slot looked dead, was freed, and never came back.
        SharedBus a, b;
        a.open(MODE_VOICE);
        b.open(MODE_BGM);
        const std::int64_t old = now_us() - 5'000'000;
        a.my_slot().heartbeat_us.store(old);
        b.my_slot().heartbeat_us.store(old);
        sleep_ms(100);
        check(a.my_slot().in_use.load() == 1 && a.my_slot().mode.load() == MODE_VOICE, "voice slot survives a system sleep");
        check(b.my_slot().in_use.load() == 1 && b.my_slot().mode.load() == MODE_BGM, "bgm slot survives a system sleep");
        check(a.my_index() != b.my_index(), "slots stay distinct");
    }
    {   // Guard release ran N times too fast with N units loaded.
        SharedBus u[5];
        for (int i = 0; i < 5; ++i) u[i].open(static_cast<Mode>(i));
        sleep_ms(20);
        u[0].raw()->summing_guard_scale.store(0.5f);
        const std::int64_t t0 = now_us();
        sleep_ms(60);
        const float s = u[0].raw()->summing_guard_scale.load();
        const double el = static_cast<double>(now_us() - t0) * 1.0e-6;
        const double want = 1.0 - 0.5 * std::exp(-el / 0.180);
        check(std::fabs(static_cast<double>(s) - want) < 0.08, "summing guard releases in 180 ms with 5 units", static_cast<double>(s));
    }
    {   // Many instances opening at once must never share a slot.
        bool distinct = true;
        for (int round = 0; round < 20; ++round) {
            SharedBus u[12];
            std::vector<std::thread> th;
            for (auto& x : u) th.emplace_back([&x] { x.open(MODE_GAME); });
            for (auto& t : th) t.join();
            sleep_ms(5);
            for (int i = 0; i < 12; ++i)
                for (int j = i + 1; j < 12; ++j)
                    if (u[i].my_index() == u[j].my_index()) distinct = false;
            for (auto& x : u) if (!x.valid() || x.my_slot().in_use.load() != 1) distinct = false;
        }
        check(distinct, "concurrent opens get distinct live slots");
    }
}

template <std::size_t N>
void expect_all(const voice::IntentParser& p, const voice::Phrase (&dict)[N], voice::Intent want, const char* name) {
    for (const auto& ph : dict) {
        const std::string text = std::string("ディレクター、") + ph.utf8;
        const auto c = p.parse(text);
        if (c.intent != want) {
            std::printf("FAIL %s \"%s\" -> %s\n", name, ph.utf8, voice::intent_name(c.intent));
            ++g_fails;
        }
    }
}

void test_voice() {
    using namespace voice;
    // "Turn it down" made a fader below -12 dB louder (and "up" lowered one above +6 dB).
    check(apply_voice_trim(-20.0f, -2.0f) <= -20.0f, "'down' never raises the level", static_cast<double>(apply_voice_trim(-20.0f, -2.0f)));
    check(apply_voice_trim(10.0f, 2.0f) >= 10.0f, "'up' never lowers the level", static_cast<double>(apply_voice_trim(10.0f, 2.0f)));
    check(apply_voice_trim(5.0f, 3.0f) == 6.0f && apply_voice_trim(-11.0f, -3.0f) == -12.0f, "voice trims still stop at -12 / +6 dB");
    IntentParser p;
    expect_all(p, kUnmute, Intent::UNMUTE_MIC, "unmute");
    expect_all(p, kUndo, Intent::UNDO, "undo");
    expect_all(p, kReset, Intent::RESET, "reset");
    expect_all(p, kCalibrate, Intent::CALIBRATE, "calibrate");
    expect_all(p, kFxOff, Intent::FX_OFF, "fx off");
    expect_all(p, kChapter, Intent::CHAPTER_MARK, "chapter");
    expect_all(p, kBleep, Intent::BLEEP, "bleep");
    expect_all(p, kCough, Intent::COUGH_MUTE, "cough");
    expect_all(p, kMute, Intent::MUTE_MIC, "mute");
    expect_all(p, kUp, Intent::TRIM_DELTA, "up");
    expect_all(p, kDown, Intent::TRIM_DELTA, "down");
    for (const auto& f : kFxOn) {
        const auto c = p.parse(std::string("ディレクター、") + f.utf8);
        if (c.intent != Intent::FX_SET || c.fx_mode != f.fx_mode) { std::printf("FAIL fx \"%s\" -> %s %d\n", f.utf8, intent_name(c.intent), c.fx_mode); ++g_fails; }
    }
    for (const auto& s : kScenes) {
        const auto c = p.parse(std::string("ディレクター、") + s.utf8);
        if (c.intent != Intent::SCENE_SET || c.scene != s.scene) { std::printf("FAIL scene \"%s\" -> %s %d\n", s.utf8, intent_name(c.intent), c.scene); ++g_fails; }
    }
}

// UI thread and audio thread hammer the same engine; run under TSan to be useful.
void test_threads() {
    auto e = std::make_unique<Engine>(MODE_VOICE);
    e->prepare(48000.0f, 2);
    std::atomic<bool> run{true};
    std::thread audio([&] { Feeder f; while (run.load()) f.run(*e, 1, 500.0, 0.3f); });
    for (int i = 0; i < 200; ++i) {
        e->start_calibration(0.05f);
        (void)e->calibrator().progress(); (void)e->calibrator().voice_ratio();
        e->bleep().trigger(0.02f); (void)e->bleep().active();
        e->cough().press(true); (void)e->cough().active(); e->cough().release();
        e->audition().start_record(8000.0f); (void)e->audition().playing();
        e->reset_meters(); (void)e->latency_samples();
        if (i % 3 == 0) e->audition().stop();
        if (i % 5 == 0) e->calibrator().reset();
        sleep_ms(1);
    }
    e->audition().stop();
    e->start_calibration(0.2f);
    for (int i = 0; i < 2000 && !e->calibrator().done(); ++i) sleep_ms(1);
    check(e->calibrator().done(), "calibration finishes after concurrent use");
    run.store(false);
    audio.join();
}

} // namespace

int main() {
    test_dsp();
    test_audition();
    test_bus();
    test_voice();
    test_threads();
    std::printf("%s (%d failures)\n", g_fails ? "FAILED" : "PASSED", g_fails);
    return g_fails ? 1 : 0;
}
