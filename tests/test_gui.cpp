// =============================================================================
//  MODEL 600  -  headless checks of the console (GUI v3).
// =============================================================================
#include "custom-ui-dialog.hpp"

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>

#include <cmath>
#include <cstdio>
#include <vector>

using namespace sw::model600;
using namespace sw::model600::dsp;
using namespace sw::model600::ui;

namespace {

int g_failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_failed;
}

void mouse(QWidget* w, QEvent::Type type, QPointF at, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    const Qt::MouseButton button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
    QMouseEvent e(type, at, w->mapToGlobal(at), button, type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, mods);
    QApplication::sendEvent(w, &e);
}
void click(QWidget* w, QPointF at) { mouse(w, QEvent::MouseButtonPress, at); mouse(w, QEvent::MouseButtonRelease, at); }
void key(QWidget* w, int k) { QKeyEvent e(QEvent::KeyPress, k, Qt::NoModifier); QApplication::sendEvent(w, &e); }

void history() {
    flow::History h;
    for (qint64 t = 0; t <= 20000; t += 33) h.feed(t, -20.0f);
    check(h.at(0) == -20.0f && h.at(flow::History::kPoints - 1) == -20.0f, "history: 20 s at 30 fps leaves no holes");
    h.feed(20010, -3.0f);
    h.feed(20020, -40.0f);
    check(h.at(flow::History::kPoints - 1) == -3.0f, "history: a point keeps its loudest value");
    h.feed(30000, -10.0f);   // The window was hidden for 10 s.
    check(h.at(flow::History::kPoints - 1) == -10.0f && h.at(flow::History::kPoints - 5) == -120.0f && h.at(2) == -20.0f,
          "history: time without readings stays empty");
}

void slider() {
    QWidget host;
    auto* s = flow::Slider::bare(&host, 100, 50, 240);   // 10 px per dB.
    s->set_range(-12, 12, 0, 0);
    int released = 0;
    QObject::connect(s, &flow::Slider::released, [&] { ++released; });
    const auto at = [](double v) { return QPointF(8 + (v + 12) * 10, 16); };
    click(s, at(9));
    check(std::abs(s->value() - 1.0) < 1e-6, "slider: a click beside the handle moves 1 dB, never jumps");
    mouse(s, QEvent::MouseButtonPress, at(1));
    mouse(s, QEvent::MouseMove, at(5));
    mouse(s, QEvent::MouseButtonRelease, at(5));
    check(std::abs(s->value() - 5.0) < 1e-6, "slider: dragging the handle follows the mouse");
    mouse(s, QEvent::MouseButtonPress, at(5));
    mouse(s, QEvent::MouseMove, at(5) + QPointF(50, 0), Qt::ShiftModifier);
    mouse(s, QEvent::MouseButtonRelease, at(5));
    check(std::abs(s->value() - 6.0) < 1e-6, "slider: Shift moves five times finer");
    key(s, Qt::Key_Left);
    check(std::abs(s->value() - 5.5) < 1e-6, "slider: arrow keys move 0.5 dB");
    mouse(s, QEvent::MouseButtonDblClick, at(5.5));
    check(std::abs(s->value()) < 1e-6, "slider: double-click on the handle returns to the default");
    QWheelEvent w(at(0), s->mapToGlobal(at(0)), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(s, &w);
    check(std::abs(s->value() - 0.5) < 1e-6, "slider: the wheel moves 0.5 dB");
    check(released == 6, "slider: every change is reported once for saving");
}

// Runs a vocal unit and its console on one clock; returns the message shown.
struct Mic {
    SharedBus bus;
    Engine e{MODE_VOICE};
    StudioConsole con;
    qint64 now = 0;
    double ph = 0;
    Mic() : con((e.attach_bus(&bus), e.prepare(48000.0f, 2), &e), &bus, false, false) {
        bus.open(MODE_VOICE);
        con.set_language(UiLang::EN);
    }
    void run(double seconds, double amp, bool audio = true) {
        std::vector<float> l(480), r(480);
        for (int b = 0; b < static_cast<int>(seconds * 100); ++b, now += 10) {
            for (std::size_t i = 0; i < 480; ++i) {
                ph += 2 * 3.141592653589793 * 180.0 / 48000.0;
                l[i] = r[i] = static_cast<float>(amp * (std::sin(ph) + 0.6 * std::sin(4 * ph) + 0.5 * std::sin(7 * ph)));
            }
            float* p[2] = {l.data(), r.data()};
            if (audio) e.process_block(p, 2, 480);
            if (b % 3 == 0) con.refresh_at(now);
        }
    }
    QString message() { return con.findChild<QWidget*>(QStringLiteral("stage"))->accessibleDescription(); }
};

void messages() {
    const QString silent = QStringLiteral("No sound from the mic"), loud = QStringLiteral("Too loud. Turn the mic down.");
    {
        Mic m;
        m.run(4.5, 0.0);
        check(m.message().isEmpty(), "mic: 4.5 s of silence after opening is not reported yet");
        m.run(1.0, 0.0);
        check(m.message() == silent, "mic: never heard for 5 s -> no sound");
        m.run(0.2, 0.1);
        check(m.message().isEmpty(), "mic: the message goes away with the first sound");
        m.run(18.0, 0.0);
        check(m.message().isEmpty(), "mic: a long pause is not reported as a fault");
        m.run(3.0, 0.0);
        check(m.message() == silent, "mic: 20 s without any sound -> no sound");
    }
    {
        Mic m;
        m.run(3.0, 0.1);
        m.run(6.0, 0.0, false);   // OBS stopped sending audio: the last reading must not freeze on screen.
        check(m.message().isEmpty(), "mic: a stopped source is a pause at first");
        m.run(16.0, 0.0, false);
        check(m.message() == silent, "mic: a stopped source -> no sound");
    }
    {
        Mic m;
        m.run(4.0, 0.1);
        m.run(0.3, 1.0);
        check(m.message().isEmpty(), "mic: one short shout is not 'too loud'");
        m.run(2.0, 1.0);
        check(m.message() == loud, "mic: staying at the limit is 'too loud'");
        m.run(4.0, 0.05);
        check(m.message().isEmpty(), "mic: 'too loud' ends after speaking normally");
    }
}

// Every control must change the engine it belongs to, and ask for saving.
void wiring() {
    struct Case { Mode mode; const char* name; std::atomic<float> Params::* param; };
    const Case cases[] = {{MODE_VOICE, "knob_input", &Params::input_gain_db}, {MODE_VOICE, "knob_output", &Params::output_trim_db},
                          {MODE_COLLAB, "knob_target", &Params::collab_target_lufs}, {MODE_COLLAB, "knob_duck", &Params::collab_duck_db},
                          {MODE_COLLAB, "knob_output", &Params::output_trim_db}, {MODE_GAME, "knob_ceiling", &Params::game_ceiling_db},
                          {MODE_GAME, "knob_scoop", &Params::game_scoop_db}, {MODE_GAME, "knob_output", &Params::output_trim_db},
                          {MODE_BGM, "knob_pocket", &Params::bgm_pocket_db}, {MODE_BGM, "knob_output", &Params::output_trim_db}};
    bool all = true;
    for (const Case& c : cases) {
        SharedBus bus;
        Engine e(c.mode);
        StudioConsole con(&e, &bus, false, true);
        int saved = 0;
        con.on_params_changed = [&] { ++saved; };
        auto* s = con.findChild<flow::Slider*>(QString::fromLatin1(c.name));
        const float before = (e.params().*c.param).load();
        if (s) key(s, Qt::Key_Left);
        const bool ok = s && std::abs((e.params().*c.param).load() - (before - 0.5f)) < 1e-4f && saved == 1;
        if (!ok) std::printf("      %s in mode %d\n", c.name, static_cast<int>(c.mode));
        all = all && ok;
    }
    check(all, "every slider starts at the engine's default, changes it and asks for saving");

    SharedBus bus;
    Engine e(MODE_BGM);
    StudioConsole con(&e, &bus, false, true);
    con.findChild<QAbstractButton*>(QStringLiteral("toggle_safe"))->click();
    check(e.params().bgm_safe_mode.load() == 1 && !con.findChild<QWidget*>(QStringLiteral("knob_pocket"))->isEnabled(),
          "BGM: 'Singing' fixes the amount, so its slider is off");
    con.findChild<QAbstractButton*>(QStringLiteral("toggle_swell"))->click();
    check(e.params().bgm_auto_swell.load() == 0, "BGM: 'Bring music back' switches off");
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    history();
    slider();
    messages();
    wiring();
    std::printf("%s\n", g_failed ? "FAILED" : "All GUI checks passed");
    return g_failed ? 1 : 0;
}
