// =============================================================================
//  MODEL 600 // BROADCAST SUITE  -  SEVENTHWELL
//  audio-filter.cpp  [Layer 3]  OBS filter adapters for the 5 units.
//
//  This is the ~5% adapter layer. It owns no DSP maths of its own: it maps OBS
//  audio buffers onto dsp::Engine, exposes OBS properties, registers the
//  filters, wires global hotkeys, persists the remote-fader trim both ways, and
//  opens the Qt studio console. Everything portable lives in Layers 1-2.
// =============================================================================
#include <obs-module.h>
#include <obs-frontend-api.h>
#include <util/platform.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <vector>

#include <QApplication>
#include <QMessageBox>
#include <QMetaObject>
#include <QString>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include "dsp-core.hpp"
#include "shared-state.hpp"
#include "custom-ui-dialog.hpp"
#include "license-manager.hpp"
#include "voice-command-multilingual.hpp"
#if defined(MODEL600_VOICE_WHISPER)
#include "voice-whisper.hpp"
#endif

using namespace sw::model600;

// Implemented in plugin-main.cpp.
QString m600_write_chapter(const QString& label);
QString m600_export_karte();

// -----------------------------------------------------------------------------
//  Setting keys (stable; part of the saved scene data).
// -----------------------------------------------------------------------------
namespace keys {
constexpr const char* input_gain   = "input_gain_db";
constexpr const char* output_trim  = "output_trim";
constexpr const char* ceiling      = "ceiling_db";
constexpr const char* zero_latency = "zero_latency";
constexpr const char* bypass       = "bypass";
constexpr const char* character    = "character";
constexpr const char* space_fx     = "space_fx";
constexpr const char* auto_mono    = "auto_mono";
constexpr const char* denoiser     = "upstream_denoiser";
constexpr const char* gate_db      = "gate_open_db";
constexpr const char* gate_on      = "gate_enabled";
constexpr const char* hpf_hz       = "hpf_hz";
constexpr const char* whisper      = "whisper_comp";
constexpr const char* presence     = "presence_eq";
constexpr const char* deess        = "deesser_depth_db";
constexpr const char* mic_muted    = "mic_muted";
constexpr const char* collab_lufs  = "collab_target_lufs";
constexpr const char* collab_duck  = "collab_duck_db";
constexpr const char* game_ceiling = "game_ceiling_db";
constexpr const char* game_scoop   = "game_scoop_db";
constexpr const char* bgm_pocket   = "bgm_pocket_db";
constexpr const char* bgm_safe     = "bgm_safe_mode";
constexpr const char* bgm_swell    = "bgm_auto_swell";
constexpr const char* scene        = "scene";   // Selector position only; its values are saved one by one.
} // namespace keys

// -----------------------------------------------------------------------------
//  Per-instance state.
// -----------------------------------------------------------------------------
struct FilterInstance {
    Mode mode;
    obs_source_t* source = nullptr;          // The filter source (weak-held below).
    obs_weak_source_t* weak = nullptr;       // Avoids a strong cycle with the parent.
    dsp::Engine engine;
    SharedBus bus;
    const std::uint64_t uid;                 // Never reused, unlike the address (voice undo).
    std::uint32_t trim_rev_seen = 0;
    float trim_reported = 0.0f;              // Last trim put on the bus (audio thread).
    std::atomic<bool> console_opened{false}; // A console may exist: tear down on the UI thread.
    std::atomic<bool> settings_dirty{false};   // Main thread writes params -> scene data.
    std::atomic<bool> calib_autocommit{false}; // Voice-started calibration commits itself.
    int cached_channels = 2;
    float cached_rate = 48000.0f;
    QPointer<ui::StudioConsole> console;       // UI thread only.

    explicit FilterInstance(Mode m) : mode(m), engine(m), uid(next_uid()) {}
    static std::uint64_t next_uid() { static std::atomic<std::uint64_t> n{0}; return ++n; }
};

// Global registry so the main-thread persistence sweep can reach every live
// instance. The audio thread never walks this list.
static std::mutex g_registry_mutex;
static std::vector<FilterInstance*> g_instances;

// Receiver of every call posted to the UI thread. Deleted at module unload,
// which drops calls still queued, so none can run code that is already gone.
static QObject* g_ui = nullptr;
// Filters whose console still has to close before they can be freed (UI thread
// and the thread that destroys sources).
static std::mutex g_closing_mutex;
static std::vector<FilterInstance*> g_closing;

// Global licence (shared by all instances; decides Pro availability).
static license::LicenseManager* g_license = nullptr;

// Latest update version announced by the update checker (UI thread only).
static QString g_update_version;

static void start_voice_bridge(FilterInstance* f);
static void stop_voice_bridge(FilterInstance* f);

static void register_instance(FilterInstance* f) {
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    g_instances.push_back(f);
}
static void unregister_instance(FilterInstance* f) {
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    g_instances.erase(std::remove(g_instances.begin(), g_instances.end(), f), g_instances.end());
}

// -----------------------------------------------------------------------------
//  Display names (number + purpose, so beginners never mis-insert).
// -----------------------------------------------------------------------------
static const char* name_voice(void*)    { return "MODEL 600 - [01] マイク・声用 (VOCAL MASTER)"; }
static const char* name_collab(void*)   { return "MODEL 600 - [02] コラボ・通話用 (COLLAB RIDER)"; }
static const char* name_game(void*)     { return "MODEL 600 - [03] ゲーム音用 (GAME IMPACT)"; }
static const char* name_bgm(void*)      { return "MODEL 600 - [04] BGM・音楽用 (BGM POCKET)"; }
[[maybe_unused]] static const char* name_director(void*) { return "MODEL 600 - [05] 統合ミキサー＆声ディレクター (STREAM DIRECTOR)"; }

// -----------------------------------------------------------------------------
//  Settings <-> engine params
// -----------------------------------------------------------------------------
static void apply_settings(FilterInstance* f, obs_data_t* s) {
    auto& p = f->engine.params();
    p.input_gain_db.store(static_cast<float>(obs_data_get_double(s, keys::input_gain)));
    p.output_trim_db.store(static_cast<float>(obs_data_get_double(s, keys::output_trim)));
    p.ceiling_db.store(static_cast<float>(obs_data_get_double(s, keys::ceiling)));
    p.zero_latency.store(obs_data_get_bool(s, keys::zero_latency) ? 1 : 0);
    p.bypass.store(obs_data_get_bool(s, keys::bypass) ? 1 : 0);
    p.character.store(static_cast<int>(obs_data_get_int(s, keys::character)));
    p.space_fx.store(static_cast<int>(obs_data_get_int(s, keys::space_fx)));
    p.auto_mono.store(obs_data_get_bool(s, keys::auto_mono) ? 1 : 0);
    p.upstream_denoiser.store(obs_data_get_bool(s, keys::denoiser) ? 1 : 0);
    p.gate_open_db.store(static_cast<float>(obs_data_get_double(s, keys::gate_db)));
    p.gate_enabled.store(obs_data_get_bool(s, keys::gate_on) ? 1 : 0);
    p.hpf_hz.store(static_cast<float>(obs_data_get_double(s, keys::hpf_hz)));
    p.whisper_comp.store(obs_data_get_bool(s, keys::whisper) ? 1 : 0);
    p.presence_eq.store(obs_data_get_bool(s, keys::presence) ? 1 : 0);
    p.deesser_depth_db.store(static_cast<float>(obs_data_get_double(s, keys::deess)));
    p.mic_muted.store(obs_data_get_bool(s, keys::mic_muted) ? 1 : 0);
    p.collab_target_lufs.store(static_cast<float>(obs_data_get_double(s, keys::collab_lufs)));
    p.collab_duck_db.store(static_cast<float>(obs_data_get_double(s, keys::collab_duck)));
    p.game_ceiling_db.store(static_cast<float>(obs_data_get_double(s, keys::game_ceiling)));
    p.game_scoop_db.store(static_cast<float>(obs_data_get_double(s, keys::game_scoop)));
    p.bgm_pocket_db.store(static_cast<float>(obs_data_get_double(s, keys::bgm_pocket)));
    p.bgm_safe_mode.store(obs_data_get_bool(s, keys::bgm_safe) ? 1 : 0);
    p.bgm_auto_swell.store(obs_data_get_bool(s, keys::bgm_swell) ? 1 : 0);
    p.scene.store(static_cast<int>(obs_data_get_int(s, keys::scene)));
    p.pro_scale.store(g_license && g_license->is_pro() ? 1.0f : (f->mode == MODE_VOICE ? 1.0f : 1.0f));
    // Standard-tier units 01-04 still run fully; pro_scale only truly gates the
    // Pro-only DIRECTOR behaviours, so keep DSP identical and let the physical
    // binary split (MODEL600_PRO_EDITION) remove Pro code entirely.
}

static void defaults(obs_data_t* s) {
    obs_data_set_default_double(s, keys::input_gain, 0.0);
    obs_data_set_default_double(s, keys::output_trim, 0.0);
    obs_data_set_default_double(s, keys::ceiling, -1.0);
    obs_data_set_default_bool(s, keys::zero_latency, false);
    obs_data_set_default_bool(s, keys::bypass, false);
    obs_data_set_default_int(s, keys::character, dsp::CHAR_BROADCAST);
    obs_data_set_default_int(s, keys::space_fx, dsp::FX_DRY);
    obs_data_set_default_bool(s, keys::auto_mono, true);
    obs_data_set_default_bool(s, keys::denoiser, false);
    obs_data_set_default_double(s, keys::gate_db, -42.0);
    obs_data_set_default_bool(s, keys::gate_on, true);
    obs_data_set_default_double(s, keys::hpf_hz, 100.0);
    obs_data_set_default_bool(s, keys::whisper, true);
    obs_data_set_default_bool(s, keys::presence, true);
    obs_data_set_default_double(s, keys::deess, 8.0);
    obs_data_set_default_bool(s, keys::mic_muted, false);
    obs_data_set_default_double(s, keys::collab_lufs, -14.5);
    obs_data_set_default_double(s, keys::collab_duck, -3.5);
    obs_data_set_default_double(s, keys::game_ceiling, -6.0);
    obs_data_set_default_double(s, keys::game_scoop, -5.0);
    obs_data_set_default_double(s, keys::bgm_pocket, -8.5);
    obs_data_set_default_bool(s, keys::bgm_safe, false);
    obs_data_set_default_bool(s, keys::bgm_swell, true);
    obs_data_set_default_int(s, keys::scene, dsp::SCENE_TALK);
}

// -----------------------------------------------------------------------------
//  Lifecycle
// -----------------------------------------------------------------------------
static void* create(obs_data_t* settings, obs_source_t* source) {
    const char* id = obs_source_get_id(source);
    Mode mode = MODE_VOICE;
    if (id) {
        const std::string sid = id;
        if (sid.find("collab") != std::string::npos) mode = MODE_COLLAB;
        else if (sid.find("game") != std::string::npos) mode = MODE_GAME;
        else if (sid.find("bgm") != std::string::npos) mode = MODE_BGM;
        else if (sid.find("director") != std::string::npos) mode = MODE_DIRECTOR;
    }
    auto* f = new FilterInstance(mode);
    f->source = source;
    f->weak = obs_source_get_weak_source(source);

    audio_t* audio = obs_get_audio();
    f->cached_rate = audio ? static_cast<float>(audio_output_get_sample_rate(audio)) : 48000.0f;
    f->cached_channels = audio ? static_cast<int>(audio_output_get_channels(audio)) : 2;

    f->engine.attach_bus(&f->bus);
    f->bus.open(mode);
    f->engine.prepare(f->cached_rate, f->cached_channels);
    apply_settings(f, settings);
    // Follow UNIT 05 from here on. A trim that an earlier session left on the
    // bus must not replace the value saved with this scene.
    f->trim_rev_seen = f->bus.trim_revision(mode);
    f->trim_reported = f->engine.params().output_trim_db.load();
    f->bus.report_trim(mode, f->trim_reported);

    register_instance(f);
    start_voice_bridge(f);
    blog(LOG_INFO, "[MODEL 600] created unit %d @ %.0f Hz / %d ch", static_cast<int>(mode), static_cast<double>(f->cached_rate), f->cached_channels);
    return f;
}

static void free_instance(FilterInstance* f) {
    f->bus.shutdown();
    delete f;
}

// UI thread. The console reads the engine and the bus from its timer, so it has
// to be gone before they are.
static void close_console_and_free(FilterInstance* f) {
    if (ui::StudioConsole* con = f->console.data()) {
        if (con->in_modal()) {
            con->abort_modals();
            QTimer::singleShot(20, g_ui, [f]() { close_console_and_free(f); });
            return;
        }
        delete con;
    }
    {
        std::lock_guard<std::mutex> lk(g_closing_mutex);
        g_closing.erase(std::remove(g_closing.begin(), g_closing.end(), f), g_closing.end());
    }
    free_instance(f);
}

static void destroy(void* data) {
    auto* f = static_cast<FilterInstance*>(data);
    unregister_instance(f);            // First: nobody finds it from here on.
    stop_voice_bridge(f);              // Must stop before the tap it reads is freed.
    if (f->weak) { obs_weak_source_release(f->weak); f->weak = nullptr; }
    f->source = nullptr;
    if (!f->console_opened.load() || !g_ui) { free_instance(f); return; }
    // Not a blocking call: the UI thread may itself be waiting for this one.
    {
        std::lock_guard<std::mutex> lk(g_closing_mutex);
        g_closing.push_back(f);
    }
    QMetaObject::invokeMethod(g_ui, [f]() { close_console_and_free(f); }, Qt::QueuedConnection);
}

void m600_ui_init() {
    if (!g_ui) g_ui = new QObject();
}

// Module unload (UI thread): finish what is still queued, then drop the queue.
void m600_ui_shutdown() {
    delete g_ui;
    g_ui = nullptr;
    std::vector<FilterInstance*> rest;
    {
        std::lock_guard<std::mutex> lk(g_closing_mutex);
        rest.swap(g_closing);
    }
    for (FilterInstance* f : rest) {
        delete f->console.data();
        free_instance(f);
    }
}

static void update(void* data, obs_data_t* settings) {
    auto* f = static_cast<FilterInstance*>(data);
    apply_settings(f, settings);
}

// -----------------------------------------------------------------------------
//  Audio processing (RT thread).
// -----------------------------------------------------------------------------
static struct obs_audio_data* filter_audio(void* data, struct obs_audio_data* audio) {
    auto* f = static_cast<FilterInstance*>(data);

    // Follow host rate / channel changes.
    audio_t* ao = obs_get_audio();
    if (ao) {
        const float rate = static_cast<float>(audio_output_get_sample_rate(ao));
        if (rate > 0.0f && rate != f->cached_rate) { f->cached_rate = rate; f->engine.notify_sample_rate(rate); }
    }
    int nch = 0;
    for (int c = 0; c < MAX_AV_PLANES; ++c) if (audio->data[c]) ++nch; else break;
    if (nch < 1) nch = 1;
    f->cached_channels = nch;

    // Pull a bus-driven remote trim (UNIT 05 fader) into the engine instantly.
    float trim_db = 0.0f;
    if (f->bus.poll_trim(f->mode, f->trim_rev_seen, trim_db)) {
        f->engine.params().output_trim_db.store(trim_db);
        f->trim_reported = trim_db;
        f->settings_dirty.store(true);   // Main thread persists to scene data.
    }
    // A trim changed on this side is shown on the UNIT 05 fader.
    const float trim_now = f->engine.params().output_trim_db.load();
    if (trim_now != f->trim_reported) { f->trim_reported = trim_now; f->bus.report_trim(f->mode, trim_now); }

    float* planar[dsp::kMaxChannels] = {nullptr};
    for (int c = 0; c < nch && c < dsp::kMaxChannels; ++c)
        planar[c] = reinterpret_cast<float*>(audio->data[c]);
    f->engine.process_block(planar, nch, static_cast<int>(audio->frames));
    return audio;
}

// -----------------------------------------------------------------------------
//  Studio console button
// -----------------------------------------------------------------------------
static bool open_console_clicked(obs_properties_t*, obs_property_t*, void* data) {
    auto* f = static_cast<FilterInstance*>(data);
    if (!g_ui) return false;
    // Must build/show Qt widgets on the UI thread. The flag makes destroy() free
    // the filter through the same queue, so `f` outlives this call.
    f->console_opened.store(true);
    QMetaObject::invokeMethod(g_ui, [f]() {
        {
            std::lock_guard<std::mutex> lk(g_registry_mutex);
            if (std::find(g_instances.begin(), g_instances.end(), f) == g_instances.end()) return;   // Removed meanwhile.
        }
        if (f->console) { f->console->show(); f->console->raise(); f->console->activateWindow(); return; }
        auto* parent = static_cast<QWidget*>(obs_frontend_get_main_window());
        const bool pro = g_license && g_license->is_pro();
        const bool director = (f->mode == MODE_DIRECTOR) && pro;
        auto* con = new ui::StudioConsole(&f->engine, &f->bus, director, pro, parent);
        con->setAttribute(Qt::WA_DeleteOnClose, true);
        f->console = con;
        con->on_params_changed = [f]() { f->settings_dirty.store(true); };
        con->on_scene_macro = [f](int scene) {
            // The SCENE selector of UNIT 05 sets up the whole rack, like the voice command.
            if (f->mode != MODE_DIRECTOR) return;
            std::lock_guard<std::mutex> lk(g_registry_mutex);
            for (FilterInstance* o : g_instances) {
                o->engine.params().apply_scene(scene);
                o->settings_dirty.store(true);
            }
        };
        con->on_request_chapter = []() { m600_write_chapter(QString()); };
        con->on_export_karte = [con]() {
            const QString path = m600_export_karte();
            if (path.isEmpty())
                QMessageBox::warning(con, QStringLiteral("MODEL 600"),
                    QStringLiteral("\u30AB\u30EB\u30C6\u3092\u66F8\u304D\u51FA\u305B\u307E\u305B\u3093\u3067\u3057\u305F\u3002 / Could not write the karte."));
            else
                QMessageBox::information(con, QStringLiteral("MODEL 600"),
                    QStringLiteral("\u30AB\u30EB\u30C6\u3092\u4FDD\u5B58\u3057\u307E\u3057\u305F / Karte saved:\n%1").arg(path));
        };
        if (!g_update_version.isEmpty()) con->set_update_available(g_update_version);
        con->show();
    }, Qt::QueuedConnection);
    return false;
}

// -----------------------------------------------------------------------------
//  Properties (compact OBS panel: status + big console button + quick presets).
// -----------------------------------------------------------------------------
static obs_properties_t* get_properties(void* data) {
    auto* f = static_cast<FilterInstance*>(data);
    obs_properties_t* props = obs_properties_create();

    obs_properties_add_button(props, "open_console",
        "OPEN STUDIO CONSOLE  (専用コンソール画面を開く)",
        open_console_clicked);

    obs_properties_add_bool(props, keys::bypass, "Bypass (バイパス)");
    obs_properties_add_bool(props, keys::zero_latency, "0.0ms ZERO-LATENCY MODE");
    obs_properties_add_float_slider(props, keys::input_gain, "Input Gain (dB)", -18.0, 24.0, 0.1);
    obs_properties_add_float_slider(props, keys::output_trim, "Output Trim (dB)", -24.0, 24.0, 0.1);

    switch (f->mode) {
        case MODE_VOICE: {
            obs_property_t* ch = obs_properties_add_list(props, keys::character, "Character",
                OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
            obs_property_list_add_int(ch, "SOFT / ASMR", dsp::CHAR_SOFT_ASMR);
            obs_property_list_add_int(ch, "BROADCAST", dsp::CHAR_BROADCAST);
            obs_property_list_add_int(ch, "FPS / LOUD", dsp::CHAR_FPS_LOUD);
            obs_property_t* fx = obs_properties_add_list(props, keys::space_fx, "Space FX",
                OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
            obs_property_list_add_int(fx, "DRY", dsp::FX_DRY);
            obs_property_list_add_int(fx, "KARAOKE", dsp::FX_KARAOKE);
            obs_property_list_add_int(fx, "BATH", dsp::FX_BATH);
            obs_property_list_add_int(fx, "HALL", dsp::FX_HALL);
            obs_property_list_add_int(fx, "CAVE", dsp::FX_CAVE);
            obs_property_list_add_int(fx, "RADIO", dsp::FX_RADIO);
            obs_properties_add_bool(props, keys::auto_mono, "Auto Mono (片耳マイク救済)");
            obs_properties_add_bool(props, keys::denoiser, "Upstream RNNoise present");
            obs_properties_add_bool(props, keys::gate_on, "Noise Gate");
            obs_properties_add_float_slider(props, keys::gate_db, "Gate Threshold (dB)", -70.0, -20.0, 0.5);
            obs_properties_add_float_slider(props, keys::hpf_hz, "De-Plosive HPF (Hz)", 85.0, 130.0, 1.0);
            obs_properties_add_bool(props, keys::whisper, "Whisper Comp (小声救済)");
            obs_properties_add_bool(props, keys::presence, "Presence EQ");
            obs_properties_add_float_slider(props, keys::deess, "De-Esser Depth (dB)", 0.0, 12.0, 0.5);
            obs_properties_add_bool(props, keys::mic_muted, "Mic Mute");
            obs_properties_add_float_slider(props, keys::ceiling, "Limiter Ceiling (dB)", -6.0, 0.0, 0.1);
            break;
        }
        case MODE_COLLAB:
            obs_properties_add_float_slider(props, keys::collab_lufs, "Target Loudness (LUFS)", -24.0, -8.0, 0.5);
            obs_properties_add_float_slider(props, keys::collab_duck, "Duck When I Talk (dB)", -12.0, 0.0, 0.5);
            obs_properties_add_float_slider(props, keys::ceiling, "Limiter Ceiling (dB)", -6.0, 0.0, 0.1);
            break;
        case MODE_GAME:
            obs_properties_add_float_slider(props, keys::game_ceiling, "Impact Ceiling (dB)", -12.0, 0.0, 0.1);
            obs_properties_add_float_slider(props, keys::game_scoop, "Voice Scoop (dB)", -12.0, 0.0, 0.5);
            break;
        case MODE_BGM:
            obs_properties_add_float_slider(props, keys::bgm_pocket, "M/S Pocket Depth (dB)", -12.0, 0.0, 0.5);
            obs_properties_add_bool(props, keys::bgm_safe, "Singing / Recording Safe (-3dB)");
            obs_properties_add_bool(props, keys::bgm_swell, "Auto Swell when AFK");
            obs_properties_add_float_slider(props, keys::ceiling, "Limiter Ceiling (dB)", -6.0, 0.0, 0.1);
            break;
        case MODE_DIRECTOR:
            obs_properties_add_float_slider(props, keys::ceiling, "Master Ceiling (dB)", -6.0, 0.0, 0.1);
            break;
    }
    return props;
}

// -----------------------------------------------------------------------------
//  Main-thread sweep: persist bus-driven trims into scene data (called by the
//  plugin's frontend timer, never from the audio thread).
// -----------------------------------------------------------------------------
// Write the engine's user-facing params back into the source settings so a
// change made from the console, a voice command or UNIT 05 survives a restart.
// Mirror of apply_settings(): every key it reads is written here.
static void write_params(const dsp::Params& p, obs_data_t* s) {
    obs_data_set_double(s, keys::input_gain, static_cast<double>(p.input_gain_db.load()));
    obs_data_set_double(s, keys::output_trim, static_cast<double>(p.output_trim_db.load()));
    obs_data_set_double(s, keys::ceiling, static_cast<double>(p.ceiling_db.load()));
    obs_data_set_bool(s, keys::zero_latency, p.zero_latency.load() != 0);
    obs_data_set_bool(s, keys::bypass, p.bypass.load() != 0);
    obs_data_set_int(s, keys::character, p.character.load());
    obs_data_set_int(s, keys::space_fx, p.space_fx.load());
    obs_data_set_bool(s, keys::auto_mono, p.auto_mono.load() != 0);
    obs_data_set_bool(s, keys::denoiser, p.upstream_denoiser.load() != 0);
    obs_data_set_double(s, keys::gate_db, static_cast<double>(p.gate_open_db.load()));
    obs_data_set_bool(s, keys::gate_on, p.gate_enabled.load() != 0);
    obs_data_set_double(s, keys::hpf_hz, static_cast<double>(p.hpf_hz.load()));
    obs_data_set_bool(s, keys::whisper, p.whisper_comp.load() != 0);
    obs_data_set_bool(s, keys::presence, p.presence_eq.load() != 0);
    obs_data_set_double(s, keys::deess, static_cast<double>(p.deesser_depth_db.load()));
    obs_data_set_bool(s, keys::mic_muted, p.mic_muted.load() != 0);
    obs_data_set_double(s, keys::collab_lufs, static_cast<double>(p.collab_target_lufs.load()));
    obs_data_set_double(s, keys::collab_duck, static_cast<double>(p.collab_duck_db.load()));
    obs_data_set_double(s, keys::game_ceiling, static_cast<double>(p.game_ceiling_db.load()));
    obs_data_set_double(s, keys::game_scoop, static_cast<double>(p.game_scoop_db.load()));
    obs_data_set_double(s, keys::bgm_pocket, static_cast<double>(p.bgm_pocket_db.load()));
    obs_data_set_bool(s, keys::bgm_safe, p.bgm_safe_mode.load() != 0);
    obs_data_set_bool(s, keys::bgm_swell, p.bgm_auto_swell.load() != 0);
    obs_data_set_int(s, keys::scene, p.scene.load());
}

static void write_params_to_settings(FilterInstance* f) {
    if (!f->source) return;
    obs_data_t* s = obs_source_get_settings(f->source);
    if (!s) return;
    write_params(f->engine.params(), s);
    obs_data_release(s);
}

// OBS is about to save the scene: do not wait for the next 4 Hz sweep.
static void save(void* data, obs_data_t* settings) {
    auto* f = static_cast<FilterInstance*>(data);
    if (f->settings_dirty.exchange(false)) write_params(f->engine.params(), settings);
}

extern "C" void m600_persist_trims() {
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    for (FilterInstance* f : g_instances) {
        // A calibration started by voice has no modal to commit it.
        if (f->calib_autocommit.load() && f->engine.calibrator().done()) {
            f->calib_autocommit.store(false);
            if (f->engine.commit_calibration()) {
                f->settings_dirty.store(true);
                blog(LOG_INFO, "[MODEL 600] voice calibration committed: %.1f dB",
                     static_cast<double>(f->engine.calibrator().result_gain_db()));
            } else {
                blog(LOG_WARNING, "[MODEL 600] voice calibration not applied (silent=%d clipped=%d)",
                     f->engine.calibrator().result_silent() ? 1 : 0, f->engine.calibrator().result_clipped() ? 1 : 0);
            }
        }
        if (f->calib_autocommit.load() && f->engine.calibrator().aborted() && !f->engine.calibrator().running()) {
            f->calib_autocommit.store(false);
            blog(LOG_WARNING, "[MODEL 600] voice calibration stopped: the sample rate changed");
        }
        if (f->settings_dirty.exchange(false)) write_params_to_settings(f);
    }
}

// Update checker -> amber header lamp on every open console (UI thread).
void m600_notify_update(const QString& version) {
    g_update_version = version;
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    for (FilterInstance* f : g_instances)
        if (f->console) f->console->set_update_available(version);
}

// Per-unit session stats for the audio karte (main thread).
QString m600_collect_karte_body() {
    static const char* names[5] = {"[01] VOCAL MASTER", "[02] COLLAB RIDER", "[03] GAME IMPACT",
                                   "[04] BGM POCKET", "[05] STREAM DIRECTOR"};
    auto fmt = [](float db) {
        return db <= -119.0f ? QStringLiteral("-inf") : QString::number(static_cast<double>(db), 'f', 1);
    };
    QString out;
    float master_lufs = -120.0f;
    std::uint32_t screams = 0;
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    for (FilterInstance* f : g_instances) {
        const auto& t = f->engine.telemetry();
        const int m = static_cast<int>(f->mode);
        const float li = t.lufs_i.load();
        const float pk = t.session_peak_db.load();
        const std::uint32_t sc = t.scream_defense_count.load();
        out += QStringLiteral("%1\n  \u5E73\u5747\u30E9\u30A6\u30C9\u30CD\u30B9 / Integrated : %2 LUFS\n"
                              "  \u6700\u5927\u30D4\u30FC\u30AF / Max peak     : %3 dBTP\n"
                              "  \u7D76\u53EB\u9632\u885B / Scream saves  : %4\n")
                   .arg(QString::fromLatin1(names[(m >= 0 && m < 5) ? m : 0]), fmt(li), fmt(pk))
                   .arg(sc);
        if (f->mode == MODE_DIRECTOR || (f->mode == MODE_VOICE && master_lufs <= -119.0f)) master_lufs = li;
        if (f->mode == MODE_VOICE) screams += sc;
    }
    if (out.isEmpty()) return QStringLiteral("(\u7A3C\u50CD\u4E2D\u306E\u30E6\u30CB\u30C3\u30C8\u304C\u3042\u308A\u307E\u305B\u3093 / no active units)\n");
    const bool golden = master_lufs >= -13.5f && master_lufs <= -10.5f;
    out += QStringLiteral("\n\u7DCF\u5408 / Summary: %1 LUFS%2, \u7D76\u53EB\u9632\u885B %3 \u56DE\n")
               .arg(fmt(master_lufs),
                    golden ? QStringLiteral("  (YouTube Live 目標帯 -12.0 ±1.5 LUFS 内)") : QString())
               .arg(screams);
    return out;
}

// Set the shared licence pointer (owned by plugin-main).
extern "C" void m600_set_license(void* lic) {
    g_license = static_cast<license::LicenseManager*>(lic);
}

// -----------------------------------------------------------------------------
//  Emergency / chapter hotkeys fire on whichever UNIT 01 instance is live.
// -----------------------------------------------------------------------------
extern "C" void m600_hotkey_bleep() {
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    for (FilterInstance* f : g_instances) if (f->mode == MODE_VOICE) f->engine.bleep().trigger(3.0f);
}
extern "C" void m600_hotkey_cough(bool pressed) {
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    for (FilterInstance* f : g_instances) if (f->mode == MODE_VOICE) { if (pressed) f->engine.cough().press(true); else f->engine.cough().release(); }
}
extern "C" void m600_hotkey_echo_toggle() {
    std::lock_guard<std::mutex> lk(g_registry_mutex);
    for (FilterInstance* f : g_instances) if (f->mode == MODE_VOICE) {
        auto& p = f->engine.params();
        p.space_fx.store(p.space_fx.load() == dsp::FX_DRY ? dsp::FX_BATH : dsp::FX_DRY);
        f->settings_dirty.store(true);
    }
}


// -----------------------------------------------------------------------------
//  Voice director (Pro). The platform bridge recognises speech from UNIT 01's
//  pre-FX tap on its own thread and calls m600_apply_voice_command(); every
//  change is then applied on the UI thread under the registry lock.
// -----------------------------------------------------------------------------
#if defined(MODEL600_PRO_EDITION)
namespace {

// Exact undo: every parameter of every unit, before and after a command.
struct UndoStep {
    struct Unit { std::uint64_t uid; dsp::Params::Snapshot before, after; };
    std::vector<Unit> units;
};
constexpr std::size_t kUndoDepth = 8;
std::vector<UndoStep> g_undo;   // Newest last. UI thread.

UndoStep begin_undo_step() {
    UndoStep step;
    for (FilterInstance* f : g_instances) {
        const auto snap = f->engine.params().snapshot();
        step.units.push_back({f->uid, snap, snap});
    }
    return step;
}

void commit_undo_step(UndoStep step) {
    for (auto& u : step.units)
        for (FilterInstance* f : g_instances)
            if (f->uid == u.uid) u.after = f->engine.params().snapshot();
    if (g_undo.size() == kUndoDepth) g_undo.erase(g_undo.begin());
    g_undo.push_back(std::move(step));
}

bool pop_undo() {
    if (g_undo.empty()) return false;
    const UndoStep step = std::move(g_undo.back());
    g_undo.pop_back();
    for (const auto& u : step.units)
        for (FilterInstance* f : g_instances) {
            if (f->uid != u.uid) continue;
            f->engine.params().undo(u.before, u.after);
            f->settings_dirty.store(true);
        }
    return true;
}

bool target_matches(voice::Target t, Mode m) {
    switch (t) {
        case voice::Target::VOICE:  return m == MODE_VOICE;
        case voice::Target::COLLAB: return m == MODE_COLLAB;
        case voice::Target::GAME:   return m == MODE_GAME;
        case voice::Target::BGM:    return m == MODE_BGM;
        case voice::Target::MASTER: return m != MODE_DIRECTOR; // Every audio unit.
        default: return false;
    }
}

// UI thread. Caller does not hold the registry lock.
void apply_command_main(const voice::Command& c) {
    bool want_chapter = false;
    {
        std::lock_guard<std::mutex> lk(g_registry_mutex);
        const bool mutates = c.intent != voice::Intent::UNDO && c.intent != voice::Intent::CHAPTER_MARK &&
                             c.intent != voice::Intent::BLEEP && c.intent != voice::Intent::COUGH_MUTE &&
                             c.intent != voice::Intent::CALIBRATE;
        UndoStep step;
        if (mutates) step = begin_undo_step();

        switch (c.intent) {
            case voice::Intent::TRIM_DELTA:
                for (FilterInstance* f : g_instances) {
                    if (!target_matches(c.target, f->mode)) continue;
                    auto& p = f->engine.params();
                    p.output_trim_db.store(voice::apply_voice_trim(p.output_trim_db.load(), c.value_db));
                    f->settings_dirty.store(true);
                }
                break;
            case voice::Intent::MUTE_MIC:
            case voice::Intent::UNMUTE_MIC:
                for (FilterInstance* f : g_instances) if (f->mode == MODE_VOICE) {
                    f->engine.params().mic_muted.store(c.intent == voice::Intent::MUTE_MIC ? 1 : 0);
                    f->settings_dirty.store(true);
                }
                break;
            case voice::Intent::BLEEP:
                for (FilterInstance* f : g_instances) if (f->mode == MODE_VOICE) f->engine.bleep().trigger(1.0f);
                break;
            case voice::Intent::COUGH_MUTE:
                for (FilterInstance* f : g_instances) if (f->mode == MODE_VOICE) f->engine.cough().press(false, 3.0f);
                break;
            case voice::Intent::CHAPTER_MARK:
                want_chapter = true;
                break;
            case voice::Intent::FX_SET:
            case voice::Intent::FX_OFF:
                for (FilterInstance* f : g_instances) if (f->mode == MODE_VOICE) {
                    f->engine.params().space_fx.store(c.intent == voice::Intent::FX_OFF ? dsp::FX_DRY : c.fx_mode);
                    f->settings_dirty.store(true);
                }
                break;
            case voice::Intent::SCENE_SET:
                for (FilterInstance* f : g_instances) {
                    f->engine.params().apply_scene(c.scene);
                    f->settings_dirty.store(true);
                }
                break;
            case voice::Intent::UNDO:
                if (!pop_undo()) blog(LOG_INFO, "[MODEL 600] voice undo: nothing to undo");
                break;
            case voice::Intent::RESET:
                for (FilterInstance* f : g_instances) {
                    f->engine.params().factory_reset_keep_calibration();
                    f->settings_dirty.store(true);
                }
                break;
            case voice::Intent::CALIBRATE:
                for (FilterInstance* f : g_instances) if (f->mode == MODE_VOICE && !f->engine.calibrator().running()) {
                    f->engine.start_calibration(10.0f);
                    f->calib_autocommit.store(true);
                }
                break;
            case voice::Intent::NONE:
                break;
        }
        if (mutates) commit_undo_step(std::move(step));
    }
    // Outside the lock: the chapter writer does file I/O.
    if (want_chapter) m600_write_chapter(QStringLiteral("見どころ"));
    blog(LOG_INFO, "[MODEL 600] voice command: %s target=%s value=%.1f conf=%.2f",
         voice::intent_name(c.intent), voice::target_name(c.target),
         static_cast<double>(c.value_db), static_cast<double>(c.confidence));
}

std::mutex g_voice_mutex;   // Taken before g_registry_mutex, never after it.
void* g_voice_bridge = nullptr;
FilterInstance* g_voice_bridge_owner = nullptr;

} // namespace

// Called by the platform bridge on its recognizer thread.
extern "C" void m600_apply_voice_command(const voice::Command* c) {
    if (!c || !c->fires()) return;
    const voice::Command copy = *c;
    if (!g_ui) return;
    QMetaObject::invokeMethod(g_ui, [copy]() { apply_command_main(copy); }, Qt::QueuedConnection);
}

#if defined(MODEL600_VOICE_WHISPER)
// Embedded recognizer: model from the module data dir (macOS: bundle Resources).
static void* m600_whisper_voice_start(dsp::PreFxTap* tap, float rate) {
    char* model = obs_module_file(voice::kWhisperModelFile);
    if (!model) {
        blog(LOG_WARNING, "[MODEL 600] voice director unavailable: %s not found in the plugin data folder",
             voice::kWhisperModelFile);
        return nullptr;
    }
    voice::WhisperEngine::set_log_sink([](const char* line) { blog(LOG_WARNING, "[MODEL 600] whisper: %s", line); });
    auto* bridge = new voice::WhisperVoiceBridge(
        model, static_cast<double>(rate), voice::Lang::AUTO,
        [tap](float* out, int max) { return tap->pop(out, max); },
        [](const voice::Command& c) { m600_apply_voice_command(&c); });
    blog(LOG_INFO, "[MODEL 600] voice director: embedded recognizer, model %s", model);
    bfree(model);
    bridge->start();
    return bridge;
}
static void m600_whisper_voice_stop(void* bridge) {
    delete static_cast<voice::WhisperVoiceBridge*>(bridge);   // Joins both threads.
}
#elif defined(_WIN32)
extern "C" void* m600_win_voice_start(void* tap, float rate, void (*cb)(const voice::Command*));
extern "C" void m600_win_voice_stop(void* bridge);
#endif

// Caller holds g_voice_mutex.
static void start_voice_bridge_locked(FilterInstance* f) {
    if (g_voice_bridge || f->mode != MODE_VOICE) return;
    float old[512];
    while (f->engine.prefx_tap().pop(old, 512) > 0) {}   // Never act on speech from before.
#if defined(MODEL600_VOICE_WHISPER)
    g_voice_bridge = m600_whisper_voice_start(&f->engine.prefx_tap(), f->cached_rate);
#elif defined(_WIN32)
    g_voice_bridge = m600_win_voice_start(&f->engine.prefx_tap(), f->cached_rate, m600_apply_voice_command);
#endif
    if (g_voice_bridge) g_voice_bridge_owner = f;
}

static void start_voice_bridge(FilterInstance* f) {
    std::lock_guard<std::mutex> lk(g_voice_mutex);
    start_voice_bridge_locked(f);
}

// `f` is already unregistered. Another VOCAL MASTER takes the listener over; it
// cannot be freed meanwhile, because its own destroy() has to pass here first.
static void stop_voice_bridge(FilterInstance* f) {
    std::lock_guard<std::mutex> lk(g_voice_mutex);
    if (!g_voice_bridge || g_voice_bridge_owner != f) return;
#if defined(MODEL600_VOICE_WHISPER)
    m600_whisper_voice_stop(g_voice_bridge);
#elif defined(_WIN32)
    m600_win_voice_stop(g_voice_bridge);
#endif
    g_voice_bridge = nullptr;
    g_voice_bridge_owner = nullptr;
    FilterInstance* next = nullptr;
    {
        std::lock_guard<std::mutex> reg(g_registry_mutex);
        for (FilterInstance* o : g_instances) if (o->mode == MODE_VOICE) { next = o; break; }
    }
    if (next) start_voice_bridge_locked(next);
}
#else
static void start_voice_bridge(FilterInstance*) {}
static void stop_voice_bridge(FilterInstance*) {}
#endif

// -----------------------------------------------------------------------------
//  obs_source_info builders
// -----------------------------------------------------------------------------
static obs_source_info make_info(const char* id, const char* (*namer)(void*)) {
    obs_source_info info = {};
    info.id = id;
    info.type = OBS_SOURCE_TYPE_FILTER;
    info.output_flags = OBS_SOURCE_AUDIO;
    info.get_name = namer;
    info.create = create;
    info.destroy = destroy;
    info.update = update;
    info.save = save;
    info.get_defaults = defaults;
    info.get_properties = get_properties;
    info.filter_audio = filter_audio;
    return info;
}

extern "C" void m600_register_filters(bool pro_edition) {
    static obs_source_info voice  = make_info("model600_vocal_master", name_voice);
    static obs_source_info collab = make_info("model600_collab_rider", name_collab);
    static obs_source_info game   = make_info("model600_game_impact", name_game);
    static obs_source_info bgm    = make_info("model600_bgm_pocket", name_bgm);
    obs_register_source(&voice);
    obs_register_source(&collab);
    obs_register_source(&game);
    obs_register_source(&bgm);
#if defined(MODEL600_PRO_EDITION)
    if (pro_edition) {
        static obs_source_info director = make_info("model600_stream_director", name_director);
        obs_register_source(&director);
    }
#else
    (void)pro_edition;
#endif
}
