// =============================================================================
//  MODEL 600 // BROADCAST SUITE  -  SEVENTHWELL
//  custom-ui-dialog.hpp  [Layer 2]  Studio console, UNIT 05 mixer, calibration.
//
//  Implements the approved GUI v3 "flow" (docs/design/v3/DESIGN_V3.md): the last
//  20 seconds of sound are the screen, and what a unit is doing is said in words.
//  A 30 fps timer refreshes only while the window is visible.
//
//  All audio-facing reads are atomic (dsp::Telemetry / SharedBus). No OBS types
//  appear here, so the console links unchanged into the standalone VC edition.
// =============================================================================
#ifndef SEVENTHWELL_MODEL600_CUSTOM_UI_DIALOG_HPP
#define SEVENTHWELL_MODEL600_CUSTOM_UI_DIALOG_HPP

#include "dsp-core.hpp"
#include "flow-ui.hpp"
#include "shared-state.hpp"

#include <array>
#include <atomic>
#include <functional>
#include <vector>

#include <QDialog>
#include <QElapsedTimer>
#include <QHash>
#include <QString>
#include <QVector>

class QContextMenuEvent;
class QMouseEvent;
class QTimer;

namespace sw::model600::ui {

enum class UiLang : int { EN = 0, JA = 1 };

// -----------------------------------------------------------------------------
//  10-second automatic input calibration (DESIGN_V3.md section 6).
// -----------------------------------------------------------------------------
class CalibrationDialog : public QDialog {
    Q_OBJECT
public:
    CalibrationDialog(dsp::Engine* engine, UiLang lang, QWidget* parent = nullptr);
    enum class State { Measuring, Success, Clipped, NoVoice };
    State state() const noexcept { return state_; }
protected:
    void showEvent(QShowEvent*) override;
    void paintEvent(QPaintEvent*) override;
    void reject() override;
private slots:
    void tick();
private:
    static constexpr int kPoints = 270;
    void start();
    void show_result();
    QString tr2(const char* en, const char* ja) const;

    dsp::Engine* engine_;
    UiLang lang_;
    State state_ = State::Measuring;
    bool started_ = false;
    QTimer* timer_ = nullptr;
    QElapsedTimer clock_;
    qint64 last_ms_ = 0;
    flow::PeakHold peak_;
    std::vector<float> take_;   // Input level over the 10 seconds.
    int filled_ = 0;

    flow::Button* cancel_ = nullptr;
    flow::Button* secondary_ = nullptr;
    flow::Button* primary_ = nullptr;
};

// -----------------------------------------------------------------------------
//  The studio console. Language, always-on-top, compact view, reset and licence
//  are on the right-click menu.
// -----------------------------------------------------------------------------
class StudioConsole : public QDialog {
    Q_OBJECT
public:
    // `director` builds the UNIT 05 mixer (Pro + MODE_DIRECTOR).
    StudioConsole(dsp::Engine* engine, SharedBus* bus, bool director, bool pro,
                  QWidget* parent = nullptr);
    ~StudioConsole() override;

    void set_language(UiLang lang);
    UiLang language() const noexcept { return lang_; }
    void set_update_available(const QString& version);
    void set_pinned(bool on) { toggle_pin(on); }
    void set_compact(bool on) { toggle_mini(on); }

    // A dialog or menu of this console is running its own event loop, so the
    // console is on the call stack and must not be deleted yet. The host calls
    // abort_modals() and tries again once the stack has unwound.
    bool in_modal() const noexcept { return modal_depth_ > 0; }
    void abort_modals();

    // Host hooks.
    std::function<void()> on_request_chapter;
    std::function<void(int /*scene*/)> on_scene_macro;
    std::function<void()> on_export_karte;
    std::function<void()> on_deactivate_pc;
    std::function<void()> on_params_changed;   // Persist params into the OBS scene.

    // Reads the meters at a given time. The timer calls it; tests and the sample
    // renderer drive it directly.
    void refresh_at(qint64 now_ms);

signals:
    void chapterRequested();

protected:
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;

private slots:
    void refresh();              // 30 fps meter tick.
    void toggle_pin(bool on);
    void toggle_mini(bool on);
    void panic_reset();
    void run_calibration();
    void toggle_audition();

private:
    enum class Link { None, Silent, On };

    // Everything the screen shows that is not a control value or a history.
    struct View {
        std::array<Link, 5> link{};
        std::array<int, 5> count{};
        float lufs_s = -120, lufs_i = -120, gr = 0, duck = 0, ride = 0, limit = -6;
        bool talking = false, limiting = false, ducking = false, swelling = false, cough_lift = false;
        bool too_loud = false, no_sound = false, misplug = false, guard = false;
        bool peak_hot = false, out_of_phase = false;
        std::array<float, 4> lane_peak{-120, -120, -120, -120};
        QString status;
    };

    int unit() const;            // 0..4 = UNIT 01..05.
    void build_ui();
    flow::Slider* add_slider(const QString& id, flow::Slider* s, double lo, double hi, double def, double base,
                             const QString& unit, std::atomic<float>* param);
    flow::Button* add_button(const QString& id, const QRect& r, int px, bool strong = false);
    flow::Switch* add_switch(const QString& id, double x, double y, std::atomic<int>* param);
    void build_voice();
    void build_levels();         // UNIT 02..04.
    void build_master();
    void relabel();
    void sync_from_params();

    void read_links();
    void read_unit(qint64 now, float dt);
    void read_status();
    void paint_header(QPainter& p);
    void paint_voice(QPainter& p, const QRect& dirty);
    void paint_levels(QPainter& p, const QRect& dirty);
    void paint_mini(QPainter& p);
    void paint_readout(QPainter& p, const QString& value, const QString (&rows)[2][2], bool bad);
    void paint_talking(QPainter& p, const QRectF& band, const QColor& base);
    void paint_axis(QPainter& p, const QRectF& band, const QString& note);
#if defined(MODEL600_PRO_EDITION)
    void read_master(qint64 now, float dt);   // UNIT 05 is compiled into the Pro binary only.
    void paint_master(QPainter& p, const QRect& dirty);
#endif

    void clear_peaks();
    void open_download();
    void show_menu(const QPoint& global);
    void clamp_to_screen();
    void changed();              // Fires on_params_changed.
    QString tr2(const char* en, const char* ja) const;

    dsp::Engine* engine_;
    SharedBus*   bus_;
    bool director_, pro_;
    UiLang lang_ = UiLang::JA;
    QTimer* timer_ = nullptr;
    int  modal_depth_ = 0;
    bool mini_ = false;
    bool pinned_ = false;
    QString update_version_;
    QElapsedTimer clock_;
    qint64 last_ms_ = -1, drawn_bin_ = -1;

    flow::Stage* stage_ = nullptr;
    flow::Stage* mini_bar_ = nullptr;
    struct Bound { flow::Slider* slider; std::atomic<float>* param; };
    QHash<QString, Bound> sliders_;
    QHash<QString, flow::Segmented*> selectors_;
    struct BoundSwitch { flow::Switch* sw; std::atomic<int>* param; };
    QHash<QString, BoundSwitch> switches_;
    QHash<QString, flow::Button*> buttons_;
    flow::Choice* look_ahead_ = nullptr;
    QVector<flow::Slider*> trims_;             // UNIT 05 channel volumes (01..04).

    View view_;
    std::array<flow::PeakHold, 5> peaks_{};    // 0..3 unit / channels, 4 master.
    flow::History out_, talk_{0.0f};
    flow::History gr_{0.0f, flow::History::Keep::Min}, duck_{0.0f, flow::History::Keep::Min}, ride_{0.0f};
    std::array<flow::History, 4> lanes_{};
    flow::Latch talk_latch_, limit_latch_, duck_latch_, guard_latch_, phase_latch_;
    std::uint32_t blocks_seen_ = 0;
    qint64 block_ms_ = 0, sound_ms_ = 0;       // Last processed block, last input above the floor.
    bool heard_ = false;                       // Any input since the window opened.
    qint64 flash_chapter_until_ = 0, flash_report_until_ = 0;
};

// Golden zone for YouTube Live: -12.0 +/- 1.5 LUFS integrated.
inline bool in_youtube_golden_zone(float lufs_i) noexcept { return lufs_i >= -13.5f && lufs_i <= -10.5f; }

} // namespace sw::model600::ui

#endif // SEVENTHWELL_MODEL600_CUSTOM_UI_DIALOG_HPP
