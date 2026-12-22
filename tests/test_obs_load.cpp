// =============================================================================
//  MODEL 600 // BROADCAST SUITE  -  SEVENTHWELL
//  test_obs_load.cpp - loads the built plugin into a real libobs, like OBS does.
//
//    m600_test_obs_load <path/to/model600.so> <data dir> <config dir> <expected filters>
//
//  QApplication (headless) -> obs_startup -> obs_reset_audio -> obs_open_module /
//  obs_init_module -> every MODEL 600 filter type: defaults, create, properties,
//  update, release -> obs_shutdown (runs obs_module_unload). Fails on a load
//  error, a missing filter, a null source / properties, or an error-level log
//  line from the plugin.
// =============================================================================
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <QAbstractButton>
#include <QApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include "shared-state.hpp"

#include <obs.h>
#include <obs-module.h>
#include <obs-nix-platform.h>

#include <X11/Xlib.h>   // After Qt: Xlib's macros (None, Bool, ...) clash with Qt headers.
#undef KeyPress          // X11 macros that shadow QEvent::KeyPress / KeyRelease.
#undef KeyRelease

namespace {

int g_plugin_errors = 0;

void log_handler(int level, const char* fmt, va_list args, void*) {
    char buf[4096];
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    const char* tag = level <= LOG_ERROR ? "error" : level == LOG_WARNING ? "warn " : level == LOG_INFO ? "info " : "debug";
    std::printf("[%s] %s\n", tag, buf);
    if (level <= LOG_ERROR && std::strstr(buf, "MODEL 600")) ++g_plugin_errors;
}

void pump(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

// --- Behaviour checks against live filters ----------------------------------
int g_checks_failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_checks_failed;
}

// Minimal audio input so the filters run inside a real libobs audio path.
const char* tone_name(void*) { return "m600 test tone"; }
void* tone_create(obs_data_t*, obs_source_t* src) { return src; }
void tone_destroy(void*) {}

void feed(obs_source_t* parent, int blocks) {
    static std::uint64_t ts = 1000000000ull;
    std::vector<float> l(480, 0.1f), r(480, 0.1f);
    for (int b = 0; b < blocks; ++b) {
        obs_source_audio a = {};
        a.data[0] = reinterpret_cast<const std::uint8_t*>(l.data());
        a.data[1] = reinterpret_cast<const std::uint8_t*>(r.data());
        a.frames = 480;
        a.speakers = SPEAKERS_STEREO;
        a.format = AUDIO_FORMAT_FLOAT_PLANAR;
        a.samples_per_sec = 48000;
        a.timestamp = ts;
        ts += 10000000ull;
        obs_source_output_audio(parent, &a);
    }
}

// Presses the filter's "open console" property button and returns the window.
QWidget* open_console(obs_source_t* filter) {
    const QWidgetList before = QApplication::topLevelWidgets();
    obs_properties_t* props = obs_source_properties(filter);
    obs_property_button_clicked(obs_properties_get(props, "open_console"), filter);
    obs_properties_destroy(props);
    pump(200);
    for (QWidget* w : QApplication::topLevelWidgets())
        if (!before.contains(w) && w->isVisible() && w->inherits("QDialog")) return w;
    return nullptr;
}

void key(QWidget* w, int k) {
    QKeyEvent down(QEvent::KeyPress, k, Qt::NoModifier), up(QEvent::KeyRelease, k, Qt::NoModifier);
    QApplication::sendEvent(w, &down);
    QApplication::sendEvent(w, &up);
}

double saved_double(obs_source_t* s, const char* k) {
    obs_data_t* d = obs_source_get_settings(s);
    const double v = obs_data_get_double(d, k);
    obs_data_release(d);
    return v;
}
bool saved_bool(obs_source_t* s, const char* k) {
    obs_data_t* d = obs_source_get_settings(s);
    const bool v = obs_data_get_bool(d, k);
    obs_data_release(d);
    return v;
}

void behaviour_checks() {
    using namespace sw::model600;
    static obs_source_info tone = {};
    tone.id = "m600_test_tone";
    tone.type = OBS_SOURCE_TYPE_INPUT;
    tone.output_flags = OBS_SOURCE_AUDIO;
    tone.get_name = tone_name;
    tone.create = tone_create;
    tone.destroy = tone_destroy;
    obs_register_source(&tone);
    obs_source_t* parent = obs_source_create_private("m600_test_tone", "tone", nullptr);

    {   // Console-only controls must reach the saved scene.
        obs_source_t* f = obs_source_create_private("model600_collab_rider", "collab", nullptr);
        QWidget* con = open_console(f);
        QWidget* knob = con ? con->findChild<QWidget*>(QStringLiteral("knob_target")) : nullptr;
        const double before = saved_double(f, "collab_target_lufs");
        if (knob) key(knob, Qt::Key_Up);
        pump(600);
        check(knob && saved_double(f, "collab_target_lufs") != before, "console: target loudness is saved");
        QPointer<QWidget> alive(con);
        obs_source_release(f);                      // Removed while its console is open.
        pump(500);
        check(alive.isNull(), "console closes when its filter is removed");
    }
    {
        obs_source_t* f = obs_source_create_private("model600_vocal_master", "voice", nullptr);
        QWidget* con = open_console(f);
        auto* lat = con ? con->findChild<QAbstractButton*>(QStringLiteral("toggle_latency")) : nullptr;
        if (lat) lat->click();
        pump(600);
        check(lat && saved_bool(f, "zero_latency"), "console: zero latency is saved");

        // Removed while the modal calibration dialog runs its nested event loop.
        auto* cal = con ? con->findChild<QAbstractButton*>(QStringLiteral("button_cal")) : nullptr;
        QTimer::singleShot(300, qApp, [f] { obs_source_release(f); });
        QPointer<QWidget> alive(con);
        if (cal) cal->click();                      // Returns once the dialog is gone.
        pump(800);
        check(alive.isNull(), "filter removed during calibration: windows close, no crash");
    }
    for (const char* id : {"model600_game_impact", "model600_bgm_pocket", "model600_stream_director"}) {
        obs_source_t* f = obs_source_create_private(id, id, nullptr);
        if (!f || !obs_source_get_display_name(id)) { obs_source_release(f); continue; }   // UNIT 05 is Pro only.
        QPointer<QWidget> con(open_console(f));
        check(!con.isNull(), id);
        if (con && qEnvironmentVariableIsSet("M600_SHOTS"))
            con->grab().save(qEnvironmentVariable("M600_SHOTS") + QLatin1Char('/') + QLatin1String(id) + QStringLiteral(".png"));
        obs_source_release(f);
        pump(200);
        check(con.isNull(), "  and closes with its filter");
    }
    if (obs_source_get_display_name("model600_stream_director")) {   // SCENE on UNIT 05 did nothing to the other units.
        obs_source_t* voice = obs_source_create_private("model600_vocal_master", "voice2", nullptr);
        obs_source_t* dir = obs_source_create_private("model600_stream_director", "director", nullptr);
        QWidget* con = open_console(dir);
        QWidget* sel = con ? con->findChild<QWidget*>(QStringLiteral("selector_scene")) : nullptr;
        if (sel) key(sel, Qt::Key_Right);           // TALK -> SINGING.
        pump(600);
        obs_data_t* d = obs_source_get_settings(voice);
        check(sel && obs_data_get_int(d, "space_fx") == 3, "UNIT 05 scene reaches the vocal unit (HALL)");
        obs_data_release(d);
        obs_source_release(dir);
        obs_source_release(voice);
        pump(300);
    }
    {   // A trim left on the bus by an earlier session must not override the saved one.
        SharedBus remote;
        remote.open(MODE_DIRECTOR);
        remote.push_trim(MODE_BGM, -9.0f);
        obs_data_t* d = obs_data_create();
        obs_data_set_double(d, "output_trim", -3.0);
        obs_source_t* f = obs_source_create_private("model600_bgm_pocket", "bgm", d);
        obs_data_release(d);
        obs_source_filter_add(parent, f);
        feed(parent, 5);
        pump(600);
        check(std::abs(saved_double(f, "output_trim") + 3.0) < 0.01, "saved trim survives a stale bus value");
        check(std::abs(remote.raw()->trim_value_db[MODE_BGM].load() + 3.0f) < 0.01f, "unit trim is shown on the bus for UNIT 05");
        remote.push_trim(MODE_BGM, -5.0f);
        feed(parent, 5);
        pump(600);
        check(std::abs(saved_double(f, "output_trim") + 5.0) < 0.01, "UNIT 05 fader still moves the unit");
        obs_source_filter_remove(parent, f);
        obs_source_release(f);
        pump(100);
    }
    obs_source_release(parent);
    pump(200);
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 5) {
        std::fprintf(stderr, "usage: %s <model600 module> <data dir> <config dir> <expected filters>\n", argv[0]);
        return 2;
    }
    const std::string module_path = argv[1], data_dir = argv[2], config_dir = argv[3];
    const int expected = std::atoi(argv[4]);

    QApplication app(argc, argv);                 // OBS's frontend owns one; the plugin uses Qt timers/network.
    base_set_log_handler(log_handler, nullptr);

    // OBS's Linux frontend hands libobs its X11 connection before obs_startup
    // (run under Xvfb in CI).
    Display* x11 = XOpenDisplay(nullptr);
    if (!x11) {
        std::printf("FAIL no X display (run under xvfb-run)\n");
        return 1;
    }
    obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);
    obs_set_nix_platform_display(x11);

    int fails = 0;
    if (!obs_startup("en-US", config_dir.c_str(), nullptr)) {
        std::printf("FAIL obs_startup\n");
        return 1;
    }
    obs_audio_info ai = {};
    ai.samples_per_sec = 48000;
    ai.speakers = SPEAKERS_STEREO;
    if (!obs_reset_audio(&ai)) { std::printf("FAIL obs_reset_audio\n"); ++fails; }

    obs_module_t* module = nullptr;
    const int rc = obs_open_module(&module, module_path.c_str(), data_dir.c_str());
    if (rc != MODULE_SUCCESS || !module) {
        std::printf("FAIL obs_open_module rc=%d\n", rc);
        obs_shutdown();
        return 1;
    }
    if (!obs_init_module(module)) {
        std::printf("FAIL obs_init_module (obs_module_load returned false)\n");
        obs_shutdown();
        return 1;
    }
    std::printf("ok   module loaded: %s\n", obs_get_module_name(module) ? obs_get_module_name(module) : "?");

    std::vector<std::string> ids;
    const char* id = nullptr;
    for (size_t i = 0; obs_enum_filter_types(i, &id); ++i)
        if (id && std::strncmp(id, "model600_", 9) == 0) ids.emplace_back(id);
    if (static_cast<int>(ids.size()) != expected) {
        std::printf("FAIL %zu MODEL 600 filters registered, expected %d\n", ids.size(), expected);
        ++fails;
    } else {
        std::printf("ok   %zu filters registered\n", ids.size());
    }

    for (const std::string& fid : ids) {
        obs_data_t* defaults = obs_get_source_defaults(fid.c_str());
        obs_source_t* src = obs_source_create_private(fid.c_str(), fid.c_str(), defaults);
        if (!src) {
            std::printf("FAIL %s: create returned null\n", fid.c_str());
            ++fails;
            obs_data_release(defaults);
            continue;
        }
        const char* display = obs_source_get_display_name(fid.c_str());
        obs_properties_t* props = obs_source_properties(src);
        int nprops = 0;
        for (obs_property_t* p = props ? obs_properties_first(props) : nullptr; p; obs_property_next(&p)) ++nprops;
        obs_source_update(src, defaults);
        pump(150);                                  // Let timers / queued Qt work run against the live filter.
        const bool ok = props != nullptr && display != nullptr;
        if (!ok) ++fails;
        std::printf("%s %s \"%s\": %d properties\n", ok ? "ok  " : "FAIL", fid.c_str(), display ? display : "(null)", nprops);
        obs_properties_destroy(props);
        obs_source_release(src);
        obs_data_release(defaults);
    }

    behaviour_checks();
    fails += g_checks_failed;

    pump(300);
    obs_shutdown();                                 // Unloads the module (obs_module_unload).
    std::printf("%s shutdown clean\n", obs_initialized() ? "FAIL" : "ok  ");
    if (obs_initialized()) ++fails;
    XCloseDisplay(x11);

    if (g_plugin_errors) {
        std::printf("FAIL %d error-level log line(s) from the plugin\n", g_plugin_errors);
        ++fails;
    }
    std::printf("%s (%d failure%s)\n", fails ? "FAILED" : "PASSED", fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}
