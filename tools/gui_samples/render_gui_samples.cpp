// =============================================================================
//  MODEL 600 // BROADCAST SUITE  -  SEVENTHWELL
//  tools/gui_samples/render_gui_samples.cpp
//
//  Renders every GUI screen of the real StudioConsole / CalibrationDialog code
//  to PNG, with live meter data produced by running the actual DSP engines.
//  Runs headless (QT_QPA_PLATFORM=offscreen). Dev tool only; not shipped.
//
//    render_gui_samples <output-dir>
// =============================================================================
#include "custom-ui-dialog.hpp"
#include "dsp-core.hpp"
#include "shared-state.hpp"
#include "ui-theme.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPixmap>
#include <QPushButton>
#include <QSlider>
#include <QThread>
#include <QVBoxLayout>

#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <random>
#include <vector>

using namespace sw::model600;
using namespace sw::model600::dsp;
using namespace sw::model600::ui;

namespace {

QString g_out;
int g_count = 0;
constexpr int kExpected = 23;

void pump(int ms = 80) {
    for (int i = 0; i < ms / 10; ++i) { QApplication::processEvents(); QThread::msleep(10); }
    QApplication::processEvents();
}

void save(QWidget* w, const QString& name) {
    pump();
    const QPixmap px = w->grab();
    const QString path = QDir(g_out).filePath(name);
    if (px.save(path)) { ++g_count; std::printf("  wrote %s (%dx%d)\n", path.toUtf8().constData(), px.width(), px.height()); }
    else std::printf("  FAILED %s\n", path.toUtf8().constData());
}

struct Gen {
    std::mt19937 rng{7};
    std::normal_distribution<float> nd{0.0f, 1.0f};
    float ph = 0.0f;
    float voice(float amp) {   // Vowel-like: 160 Hz harmonics weighted into the formant band.
        float s = 0.0f;
        for (int h = 1; h <= 16; ++h) {
            const float w = (h >= 3 && h <= 12) ? 2.5f : 1.0f;
            s += w * std::sin(ph * static_cast<float>(h)) / static_cast<float>(h);
        }
        ph += kTwoPi * 160.0f / 48000.0f;
        if (ph > kTwoPi) ph -= kTwoPi;
        return s * amp + nd(rng) * amp * 0.08f;
    }
    float noise(float amp) { return nd(rng) * amp; }
};

template <typename Fn>
void run(Engine& e, int nch, float seconds, Fn fn) {
    const int N = 480;
    std::vector<std::vector<float>> buf(static_cast<std::size_t>(nch), std::vector<float>(N));
    std::vector<float*> ptr(static_cast<std::size_t>(nch));
    for (int c = 0; c < nch; ++c) ptr[static_cast<std::size_t>(c)] = buf[static_cast<std::size_t>(c)].data();
    const int blocks = static_cast<int>(seconds * 48000.0f / N);
    for (int b = 0; b < blocks; ++b) {
        for (int i = 0; i < N; ++i) {
            float l = 0.0f, r = 0.0f;
            fn(b * N + i, l, r);
            buf[0][static_cast<std::size_t>(i)] = l;
            if (nch > 1) buf[1][static_cast<std::size_t>(i)] = r;
        }
        e.process_block(ptr.data(), nch, N);
    }
}

// Speaking comes in phrases with pauses; syllables make the level move.
float phrase(float t, float offset) {
    static const float gaps[][2] = {{3.6f, 4.6f}, {8.9f, 9.7f}, {13.4f, 14.9f}, {18.6f, 19.3f}};
    const float u = std::fmod(t + offset, 21.0f);
    for (const auto& g : gaps) if (u > g[0] && u < g[1]) return 0.0f;
    const float syllable = 0.55f + 0.45f * std::sin(kTwoPi * 3.7f * t) * std::sin(kTwoPi * 0.9f * t + offset);
    return syllable * (0.8f + 0.2f * std::sin(kTwoPi * 0.31f * t + offset));
}

// All five units on the shared bus, fed for a little more than the 20 seconds
// the consoles show. Consoles are read on the same clock as the sound.
struct World {
    SharedBus bus[5];
    std::unique_ptr<Engine> e[5];
    Gen mic, call, rnd;
    bool shout = false, silent = false, no_bgm = false, out_of_phase = false;
    std::vector<StudioConsole*> watch;

    World() {
        const Mode modes[5] = {MODE_VOICE, MODE_COLLAB, MODE_GAME, MODE_BGM, MODE_DIRECTOR};
        for (int k = 0; k < 5; ++k) {
            e[k] = std::make_unique<Engine>(modes[k]);
            e[k]->attach_bus(&bus[k]);
            e[k]->prepare(48000.0f, 2);
        }
        e[0]->params().input_gain_db.store(6.0f);
    }
    void play(float seconds) {
        const Mode modes[5] = {MODE_VOICE, MODE_COLLAB, MODE_GAME, MODE_BGM, MODE_DIRECTOR};
        for (int k = 0; k < 5; ++k) if (!(no_bgm && k == 3)) { bus[k].open(modes[k]); if (k < 4) bus[k].push_trim(modes[k], 0.0f); }
        constexpr int N = 480;
        std::vector<float> l(N), r(N), ml(N), mr(N);
        for (int b = 0; b < static_cast<int>(seconds * 100.0f); ++b) {
            std::fill(ml.begin(), ml.end(), 0.0f);
            std::fill(mr.begin(), mr.end(), 0.0f);
            for (int k = 0; k < 5; ++k) {
                if (no_bgm && k == 3) continue;
                for (int i = 0; i < N; ++i) {
                    const float t = static_cast<float>(b * N + i) / 48000.0f;
                    auto& x = l[static_cast<std::size_t>(i)];
                    auto& y = r[static_cast<std::size_t>(i)];
                    if (k == 0) {
                        const float amp = shout && t > seconds * 0.55f ? 0.5f : 0.075f;
                        x = y = silent ? 0.0f : mic.voice(amp) * phrase(t, 0.0f) + mic.noise(0.0004f);
                    } else if (k == 1) {
                        x = y = call.voice(0.06f) * phrase(t, 9.0f) + call.noise(0.0004f);
                    } else if (k == 2) {
                        const float since = std::fmod(t, 4.3f);
                        const float level = 0.035f + 0.55f * std::exp(-since * 3.2f);
                        x = rnd.noise(level); y = rnd.noise(level);
                    } else if (k == 3) {
                        const float beat = 0.75f + 0.25f * std::sin(kTwoPi * 1.9f * t);
                        x = beat * (0.10f * std::sin(kTwoPi * 220.0f * t) + 0.07f * std::sin(kTwoPi * 1330.0f * t));
                        y = beat * (0.10f * std::sin(kTwoPi * 220.0f * t + 0.6f) + 0.07f * std::sin(kTwoPi * 1330.0f * t));
                    } else {
                        x = ml[static_cast<std::size_t>(i)];
                        y = out_of_phase ? -x : mr[static_cast<std::size_t>(i)];
                    }
                }
                float* ptr[2] = {l.data(), r.data()};
                e[k]->process_block(ptr, 2, N);
                for (int i = 0; i < N; ++i) {
                    ml[static_cast<std::size_t>(i)] += l[static_cast<std::size_t>(i)] * (out_of_phase ? 1.6f : 0.8f);
                    mr[static_cast<std::size_t>(i)] += r[static_cast<std::size_t>(i)] * 0.8f;
                }
            }
            if (b % 3 == 0) for (auto* c : watch) c->refresh_at(b * 10);
        }
    }
};

struct Shot { const char* name; int unit; UiLang lang; std::function<void(StudioConsole&)> prep; };

void shoot(World& w, const std::vector<Shot>& shots, float seconds = 26.0f) {
    std::vector<std::unique_ptr<StudioConsole>> cons;
    for (const Shot& s : shots) {
        cons.push_back(std::make_unique<StudioConsole>(w.e[s.unit].get(), &w.bus[s.unit], s.unit == 4, true));
        cons.back()->set_language(s.lang);
        if (s.prep) s.prep(*cons.back());
        w.watch.push_back(cons.back().get());
    }
    w.play(seconds);
    for (std::size_t i = 0; i < shots.size(); ++i) save(cons[i].get(), QString::fromLatin1(shots[i].name));
    w.watch.clear();
}

// OBS draws its own filter dialog; this is an approximation for documentation.
QWidget* make_obs_filter_panel() {
    auto* w = new QWidget();
    w->setFixedSize(980, 600);
    w->setStyleSheet(QStringLiteral(
        "QWidget{background:#1e1e1e;color:#e0e0e0;font-size:12px;}"
        "QListWidget{background:#272727;border:1px solid #3a3a3a;}"
        "QListWidget::item{padding:6px;}"
        "QListWidget::item:selected{background:#3c4f73;}"
        "QPushButton{background:#3a3a3a;border:1px solid #4a4a4a;border-radius:3px;padding:6px;}"
        "QSlider::groove:horizontal{height:4px;background:#4a4a4a;}"
        "QSlider::handle:horizontal{width:12px;margin:-5px 0;background:#d0d0d0;border-radius:6px;}"
        "QComboBox{background:#2c2c2c;border:1px solid #4a4a4a;padding:3px;}"));
    auto* root = new QVBoxLayout(w);
    auto* caption = new QLabel(QStringLiteral(
        "※ OBS側が描画するフィルタ画面の再現（近似）。"
        "実際の配色はOBSのテーマに依存します。"));
    caption->setStyleSheet(QStringLiteral("color:#ffb020;"));
    root->addWidget(caption);
    auto* body = new QHBoxLayout();
    auto* list = new QListWidget();
    list->setFixedWidth(330);
    list->setWordWrap(true);
    const QStringList names = {
        QStringLiteral("[01] マイク・声用 (VOCAL MASTER)"),
        QStringLiteral("[02] コラボ・通話用 (COLLAB RIDER)"),
        QStringLiteral("[03] ゲーム音用 (GAME IMPACT)"),
        QStringLiteral("[04] BGM・音楽用 (BGM POCKET)"),
        QStringLiteral("[05] 統合ミキサー＆声ディレクター (STREAM DIRECTOR)")};
    for (const QString& n : names) list->addItem(QStringLiteral("MODEL 600 - ") + n);
    list->setCurrentRow(0);
    body->addWidget(list);
    auto* props = new QVBoxLayout();
    auto* open = new QPushButton(QStringLiteral("OPEN STUDIO CONSOLE  (専用コンソール画面を開く)"));
    open->setMinimumHeight(44);
    props->addWidget(open);
    auto add_check = [&](const QString& t, bool on) { auto* c = new QCheckBox(t); c->setChecked(on); props->addWidget(c); };
    auto add_slider = [&](const QString& t, int lo, int hi, int v, const QString& val) {
        auto* row = new QHBoxLayout();
        auto* l = new QLabel(t); l->setFixedWidth(170); row->addWidget(l);
        auto* s = new QSlider(Qt::Horizontal); s->setRange(lo, hi); s->setValue(v); row->addWidget(s, 1);
        auto* vl = new QLabel(val); vl->setFixedWidth(52); row->addWidget(vl);
        props->addLayout(row);
    };
    auto add_combo = [&](const QString& t, const QStringList& items) {
        auto* row = new QHBoxLayout();
        auto* l = new QLabel(t); l->setFixedWidth(170); row->addWidget(l);
        auto* c = new QComboBox(); c->addItems(items); c->setCurrentIndex(1); row->addWidget(c, 1);
        props->addLayout(row);
    };
    add_check(QStringLiteral("Bypass (バイパス)"), false);
    add_check(QStringLiteral("0.0ms ZERO-LATENCY MODE"), false);
    add_slider(QStringLiteral("Input Gain (dB)"), -180, 240, 35, QStringLiteral("3.5"));
    add_slider(QStringLiteral("Output Trim (dB)"), -240, 240, 0, QStringLiteral("0.0"));
    add_combo(QStringLiteral("Character"), {QStringLiteral("SOFT / ASMR"), QStringLiteral("BROADCAST"), QStringLiteral("FPS / LOUD")});
    add_combo(QStringLiteral("Space FX"), {QStringLiteral("DRY"), QStringLiteral("KARAOKE"), QStringLiteral("BATH"), QStringLiteral("HALL"), QStringLiteral("CAVE"), QStringLiteral("RADIO")});
    add_check(QStringLiteral("Auto Mono (片耳マイク救済)"), true);
    add_check(QStringLiteral("Noise Gate"), true);
    add_slider(QStringLiteral("Gate Threshold (dB)"), -140, -40, -84, QStringLiteral("-42.0"));
    add_slider(QStringLiteral("De-Plosive HPF (Hz)"), 85, 130, 100, QStringLiteral("100"));
    add_check(QStringLiteral("Whisper Comp (小声救済)"), true);
    add_check(QStringLiteral("Presence EQ"), true);
    add_slider(QStringLiteral("De-Esser Depth (dB)"), 0, 24, 16, QStringLiteral("8.0"));
    add_slider(QStringLiteral("Limiter Ceiling (dB)"), -60, 0, -10, QStringLiteral("-1.0"));
    props->addStretch(1);
    body->addLayout(props, 1);
    root->addLayout(body, 1);
    return w;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    install_fonts();
    g_out = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("gui-samples");
    QDir().mkpath(g_out);
    Gen gen;

    std::printf("Rendering GUI samples into %s\n", g_out.toUtf8().constData());
    const auto compact = [](StudioConsole& c) { c.set_compact(true); };
    const UiLang JA = UiLang::JA, EN = UiLang::EN;
    {
        World w;
        w.bus[4].open(MODE_DIRECTOR);
        shoot(w, {{"01_console_unit01_ja.png", 0, JA, {}}, {"02_console_unit01_en.png", 0, EN, {}},
                  {"04_console_unit02_collab.png", 1, JA, {}}, {"05_console_unit03_game.png", 2, JA, {}},
                  {"06_console_unit04_bgm.png", 3, JA, {}}, {"07_console_director_ja.png", 4, JA, {}},
                  {"08_console_director_en.png", 4, EN, {}}, {"09_mini_unit01.png", 0, JA, compact},
                  {"10_mini_director.png", 4, JA, compact}, {"18_console_unit02_en.png", 1, EN, {}},
                  {"19_console_unit03_en.png", 2, EN, {}}, {"20_console_unit04_en.png", 3, EN, {}}});
    }
    {   // Too loud, not connected, out of phase.
        World w;
        w.shout = w.no_bgm = w.out_of_phase = true;
        w.e[0]->params().input_gain_db.store(12.0f);
        shoot(w, {{"16_console_unit01_too_loud.png", 0, JA, {}}, {"21_console_director_trouble.png", 4, JA, {}},
                  {"23_mini_too_loud.png", 0, JA, compact}});
    }
    {
        World w;
        w.silent = true;
        w.e[3]->params().bgm_safe_mode.store(1);
        shoot(w, {{"17_console_unit01_no_sound.png", 0, JA, {}}, {"22_console_unit04_singing.png", 3, JA, {}}});
    }
    {   // Music plugged into the voice unit, and an update.
        World w;
        StudioConsole con(w.e[0].get(), &w.bus[0], false, true);
        con.set_update_available(QStringLiteral("1.1.0"));
        w.watch.push_back(&con);
        w.play(26.0f);
        w.e[0]->telemetry().hint_bgm_misplug.store(1);
        con.refresh_at(26000);
        save(&con, QStringLiteral("03_console_unit01_states.png"));
        w.watch.clear();
    }

    // Calibration modal states (driven by real calibrator runs).
    auto calib_shot = [&](const QString& name, float seconds, auto signal) {
        Engine e(MODE_VOICE);
        e.prepare(48000.0f, 2);
        CalibrationDialog dlg(&e, UiLang::JA);
        dlg.show();                                  // Starts the 10 s measurement.
        pump();
        for (int step = 0; step < static_cast<int>(seconds * 25.0f); ++step) {   // The dialog reads the level as it goes.
            run(e, 2, 0.04f, [&](int i, float& l, float& r) { signal(step * 1920 + i, l, r); });
            QMetaObject::invokeMethod(&dlg, "tick");
        }
        save(&dlg, name);
        dlg.hide();
    };
    calib_shot(QStringLiteral("11_calibration_measuring.png"), 4.0f,
               [&](int i, float& l, float& r) { l = gen.voice(0.05f) * phrase(static_cast<float>(i) / 48000.0f, 0.0f); r = l; });
    calib_shot(QStringLiteral("12_calibration_success.png"), 10.2f,
               [&](int i, float& l, float& r) { l = gen.voice(0.05f) * phrase(static_cast<float>(i) / 48000.0f, 0.0f); r = l; });
    calib_shot(QStringLiteral("13_calibration_clip_warning.png"), 10.2f,
               [&](int i, float& l, float& r) { l = ((i / 40) % 2) ? 1.0f : -1.0f; r = l; });
    calib_shot(QStringLiteral("14_calibration_no_voice.png"), 10.2f,
               [&](int, float& l, float& r) { l = gen.noise(0.0005f); r = l; });

    {
        QWidget* panel = make_obs_filter_panel();
        panel->show();
        save(panel, QStringLiteral("15_obs_filter_panel_approx.png"));
        delete panel;
    }

    std::printf("Done: %d images.\n", g_count);
    return g_count == kExpected ? 0 : 1;
}
