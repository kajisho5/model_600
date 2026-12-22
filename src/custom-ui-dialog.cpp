// =============================================================================
//  MODEL 600 // BROADCAST SUITE  -  SEVENTHWELL
//  custom-ui-dialog.cpp  [Layer 2]  Studio console, UNIT 05 mixer, calibration.
//
//  Geometry and wording follow docs/design/v3/make_a_screens.py.
// =============================================================================
#include "custom-ui-dialog.hpp"
#include "ui-theme.hpp"

#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QHideEvent>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QScreen>
#include <QShowEvent>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <utility>

namespace sw::model600::ui {

using flow::Align;
using flow::Col;
using flow::History;
using flow::num;
using flow::num_signed;
using flow::text;
using flow::text_width;

namespace {

const char* const kDownloadUrl = "https://www.seventhwell.com/model600/download";

// The band ("last 20 seconds") and the read-out column on its right.
constexpr double X0 = 72, X1 = 820, Y0 = 62, Y1 = 292, YB = 330, RX = 852, RR = 1068;
constexpr double LX0 = 148;                        // UNIT 05 lanes start here.
constexpr double kLaneTop = 66, kLaneGap = 14, kLaneBottom = kLaneTop + 122 + 78 * 3 + kLaneGap * 3;
// "Just right" for a voice, dBFS peak. The 10-second set-up aims the loudest
// syllables at -6 to -9 dBFS (Calibrator::target_peak_db), so its result has to fit.
constexpr double kGoodTop = -6, kGoodBottom = -20;

// Palette so native children (message boxes, menus) match the console.
QPalette studio_palette() {
    QPalette pal;
    pal.setColor(QPalette::Window, Col::ground);
    pal.setColor(QPalette::WindowText, Col::ink);
    pal.setColor(QPalette::Base, Col::ground);
    pal.setColor(QPalette::AlternateBase, Col::face);
    pal.setColor(QPalette::Text, Col::ink);
    pal.setColor(QPalette::Button, Col::face);
    pal.setColor(QPalette::ButtonText, Col::ink);
    pal.setColor(QPalette::Highlight, Col::ink);
    pal.setColor(QPalette::HighlightedText, Col::ground);
    pal.setColor(QPalette::ToolTipBase, Col::face);
    pal.setColor(QPalette::ToolTipText, Col::ink);
    pal.setColor(QPalette::PlaceholderText, Col::sub);
    return pal;
}

struct ModalScope {
    explicit ModalScope(int& depth) : depth_(depth) { ++depth_; }
    ~ModalScope() { --depth_; }
    ModalScope(const ModalScope&) = delete;
    ModalScope& operator=(const ModalScope&) = delete;
    int& depth_;
};

QString db(double v) { return num(v) + QStringLiteral(" dB"); }
QString lufs(double v) { return num(v) + QStringLiteral(" LUFS"); }

void hline(QPainter& p, double x0, double x1, double y, const QColor& c, double w = 1.0) {
    p.setPen(QPen(c, w));
    p.drawLine(QPointF(x0, y), QPointF(x1, y));
}

void now_line(QPainter& p, double x, double y0, double y1) {
    p.setPen(QPen(Col::ink, 2));
    p.drawLine(QPointF(x, y0), QPointF(x, y1));
}

void level_marks(QPainter& p, const QRectF& band, std::initializer_list<int> marks, int px = 13) {
    for (int d : marks) {
        const double y = flow::level_y(d, band.top(), band.bottom());
        hline(p, band.left(), band.right(), y, Col::rule);
        text(p, band.left() - 10, y + 4.5, num(d).section(QLatin1Char('.'), 0, 0), px, Col::sub, 500, Align::Right);
    }
}

QRectF good_zone(const QRectF& band) {
    const double a = flow::level_y(kGoodTop, band.top(), band.bottom()), b = flow::level_y(kGoodBottom, band.top(), band.bottom());
    return {band.left(), a, band.width(), b - a};
}

} // namespace

// =============================================================================
//  CalibrationDialog
// =============================================================================
CalibrationDialog::CalibrationDialog(dsp::Engine* engine, UiLang lang, QWidget* parent)
    : QDialog(parent), engine_(engine), lang_(lang), take_(kPoints, -120.0f) {
    install_fonts();
    setPalette(studio_palette());
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setModal(true);
    setWindowTitle(tr2("MODEL 600  -  Set up in 10 seconds", "MODEL 600  -  10秒で自動調整"));
    setFixedSize(640, 450);

    cancel_ = new flow::Button(this, QRect(484, 370, 124, 40), 14);
    secondary_ = new flow::Button(this, QRect(384, 370, 100, 40), 14);
    primary_ = new flow::Button(this, QRect(492, 370, 116, 40), 14, true);
    cancel_->set_texts(tr2("Cancel", "中止"));
    connect(cancel_, &QAbstractButton::clicked, this, &CalibrationDialog::reject);
    connect(secondary_, &QAbstractButton::clicked, this, [this] {
        if (state_ == State::Success) start(); else reject();
    });
    connect(primary_, &QAbstractButton::clicked, this, [this] {
        if (state_ == State::Success) accept(); else start();
    });

    timer_ = new QTimer(this);
    timer_->setInterval(33);
    connect(timer_, &QTimer::timeout, this, &CalibrationDialog::tick);
    clock_.start();
}

QString CalibrationDialog::tr2(const char* en, const char* ja) const {
    return lang_ == UiLang::JA ? QString::fromUtf8(ja) : QString::fromUtf8(en);
}

void CalibrationDialog::showEvent(QShowEvent* e) {
    QDialog::showEvent(e);
    if (!started_) start();
}

void CalibrationDialog::start() {
    started_ = true;
    state_ = State::Measuring;
    engine_->start_calibration(10.0f);
    engine_->telemetry().reset_holds();
    peak_.reset();
    std::fill(take_.begin(), take_.end(), -120.0f);
    filled_ = 0;
    last_ms_ = 0;
    cancel_->setVisible(true);
    secondary_->setVisible(false);
    primary_->setVisible(false);
    timer_->start();
    tick();
}

void CalibrationDialog::reject() {
    if (state_ == State::Measuring && engine_->calibrator().running()) engine_->calibrator().reset();
    timer_->stop();
    QDialog::reject();
}

void CalibrationDialog::tick() {
    auto& c = engine_->calibrator();
    const qint64 now = clock_.elapsed();
    const float dt = last_ms_ > 0 ? std::clamp(static_cast<float>(now - last_ms_) / 1000.0f, 0.0f, 0.25f) : 0.033f;
    last_ms_ = now;
    const float in = engine_->telemetry().input_peak_db.load();
    peak_.feed(in, now, dt);
    const int upto = std::clamp(static_cast<int>(std::ceil(c.progress() * kPoints)), 0, kPoints);
    if (upto > filled_) {
        for (int i = filled_; i < upto; ++i) take_[static_cast<std::size_t>(i)] = in;
        filled_ = upto;
    } else if (filled_ > 0) {
        float& last = take_[static_cast<std::size_t>(filled_ - 1)];
        last = std::max(last, in);
    }
    if (c.done()) { timer_->stop(); show_result(); }
    else if (c.aborted() && !c.running()) start();   // The sample rate changed: measure again from zero.
    update();
}

void CalibrationDialog::show_result() {
    auto& c = engine_->calibrator();
    if (c.result_clipped()) state_ = State::Clipped;
    else if (c.result_silent() || !c.result_ok()) state_ = State::NoVoice;
    else {
        state_ = State::Success;
        engine_->commit_calibration();
    }
    const bool ok = state_ == State::Success;
    secondary_->set_texts(ok ? tr2("Again", "もう一度") : tr2("Close", "閉じる"));
    primary_->set_texts(ok ? tr2("Done", "完了") : tr2("Try again", "もう一度測る"));
    cancel_->setVisible(false);
    secondary_->setVisible(true);
    primary_->setVisible(true);
    primary_->setFocus(Qt::OtherFocusReason);   // Enter takes the suggested step.
}

void CalibrationDialog::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), Col::ground);
    auto& c = engine_->calibrator();
    const bool measuring = state_ == State::Measuring;
    text(p, 32, 40, tr2("Set up in 10 seconds", "10秒で自動調整"), 18, Col::ink, 700);

    QString head, body[2];
    QColor col = Col::ink;
    switch (state_) {
        case State::Measuring:
            head = tr2("Keep reading this in your normal voice", "この文を、いつもの声で読み続けてください");
            body[0] = tr2("“Hello everyone, welcome back to the stream.", "「みなさんこんばんは、配信へようこそ。");
            body[1] = tr2("  Let's make today a great one.”", "　今日も楽しい時間にしていきましょう。」");
            break;
        case State::Success:
            head = tr2("All set", "調整できました");
            body[0] = tr2("Mic input is now %1 dB.", "マイクの入力を %1 dB にしました。").arg(num_signed(c.result_gain_db()));
            body[1] = tr2("You are ready to go live.", "このまま配信を始められます。");
            break;
        case State::Clipped:
            col = Col::stop;
            head = tr2("Your voice is distorting", "声が大きすぎて、割れています");
            body[0] = tr2("Turn the GAIN knob on your audio interface to the left,", "オーディオインターフェースの GAIN を左へ回して下げ、");
            body[1] = tr2("then try again. Nothing was changed.", "もう一度測ってください。設定は変えていません。");
            break;
        case State::NoVoice:
            col = Col::warn;
            head = tr2("We could not hear you", "声が聞こえませんでした");
            body[0] = tr2("Check the mic mute and the input selected in OBS,", "マイクのミュートと、OBS で選んだ入力を確認して、");
            body[1] = tr2("then try again. Nothing was changed.", "もう一度測ってください。設定は変えていません。");
            break;
    }
    text(p, 32, 88, head, measuring ? 15 : 24, measuring ? Col::sub : col, measuring ? 600 : 700);
    const int body_px = !measuring ? 15 : lang_ == UiLang::JA ? 22 : 20;
    for (int i = 0; i < 2; ++i)
        text(p, 32, (measuring ? 122 : 120) + i * (measuring ? 32 : 24), body[i], body_px, Col::ink, measuring ? 700 : 500);

    // The take. After a success it is shown the way it will sound from now on.
    const QRectF band(66, 186, 542, 132);
    p.fillRect(good_zone(band), Col::band);
    level_marks(p, band, {0, -6, -20, -40}, 12);
    const double shift = state_ == State::Success ? static_cast<double>(c.result_gain_db()) : 0.0;
    const double nx = band.left() + band.width() * std::max(0, filled_ - 1) / (kPoints - 1);
    if (filled_ > 1) {
        const QRectF part(band.left(), band.top(), nx - band.left(), band.height());
        const auto v = [&](int i) { return static_cast<double>(take_[static_cast<std::size_t>(i)]) + shift; };
        flow::mountain(p, part, filled_, v, Col::wave);
        if (state_ == State::Clipped) {
            p.save();
            p.setClipRect(QRectF(band.left(), band.top() - 1, band.width(), flow::level_y(-3, band.top(), band.bottom()) - band.top() + 1));
            flow::mountain(p, part, filled_, v, Col::stop);
            p.restore();
        }
    }
    const double secs = static_cast<double>(c.progress()) * 10.0;
    const QString s_unit = tr2(" s", " 秒");
    if (!measuring || secs > 0.9) text(p, band.left(), band.bottom() + 20, tr2("0 s", "0秒"), 12, Col::sub);
    if (!measuring || secs < 8.9) text(p, band.right(), band.bottom() + 20, tr2("10 s", "10秒"), 12, Col::sub, 500, Align::Right);
    if (measuring) {
        now_line(p, nx, band.top() - 4, band.bottom() + 4);
        text(p, nx, band.bottom() + 20, num(secs) + tr2(" s", "秒"), 12, Col::ink, 700, Align::Center);
    }

    const QString voice = QString::number(static_cast<int>(std::lround(c.voice_ratio() * 100.0f))) + QStringLiteral(" %");
    const QString unchanged = tr2("Unchanged", "変更なし");
    QVector<QPair<QString, QString>> facts;
    switch (state_) {
        case State::Measuring:
            facts = {{tr2("Left", "あと"), num(10.0 - secs) + s_unit},
                     {tr2("Voice now", "いまの声"), db(peak_.hold)},
                     {tr2("Voice heard", "声の割合"), voice}};
            break;
        case State::Success:
            facts = {{tr2("Your voice", "声の大きさ"), db(c.result_reference_db())},
                     {tr2("Set to", "そろえた大きさ"), db(c.target_peak_db())},
                     {tr2("Voice heard", "声の割合"), voice}};
            break;
        case State::Clipped:
            facts = {{tr2("Distorted for", "割れた時間"), num(c.clipped_seconds()) + s_unit}, {tr2("Mic input", "マイクの入力"), unchanged}};
            break;
        case State::NoVoice:
            facts = {{tr2("Voice heard", "声の割合"), voice}, {tr2("Needed", "必要な割合"), QStringLiteral("20 %")}, {tr2("Mic input", "マイクの入力"), unchanged}};
            break;
    }
    for (int i = 0; i < facts.size(); ++i) {
        text(p, 32 + i * 116, 378, facts[i].first, 13, Col::sub);
        text(p, 32 + i * 116, 402, facts[i].second, 17, Col::ink, 700);
    }
    if (state_ == State::Success)
        text(p, 32, 432, c.result_gain_db() > 12.0f
                 ? tr2("Your input is low. Turn GAIN up a little (about 1 to 2 o'clock).", "入力が小さめです。GAIN を少し右へ回すと安定します（1〜2 時の向きが目安）")
                 : tr2("On your audio interface, set GAIN to about 1 to 2 o'clock", "オーディオインターフェースの GAIN は、1〜2 時の向きが目安です"), 12, Col::sub);
}

// =============================================================================
//  StudioConsole: construction
// =============================================================================
StudioConsole::StudioConsole(dsp::Engine* engine, SharedBus* bus, bool director, bool pro, QWidget* parent)
    : QDialog(parent), engine_(engine), bus_(bus), director_(director && pro), pro_(pro) {
#if !defined(MODEL600_PRO_EDITION)
    director_ = false;   // The Standard binary has no UNIT 05.
#endif
    install_fonts();
    setPalette(studio_palette());
    setFont(make_font(13));
    build_ui();
    clock_.start();
    timer_ = new QTimer(this);
    timer_->setInterval(33);   // ~30 fps, only while visible.
    connect(timer_, &QTimer::timeout, this, &StudioConsole::refresh);
}

StudioConsole::~StudioConsole() = default;

void StudioConsole::abort_modals() {
    const auto dialogs = findChildren<QDialog*>();
    for (QDialog* d : dialogs) d->reject();
    const auto menus = findChildren<QMenu*>();
    for (QMenu* m : menus) m->close();
}

int StudioConsole::unit() const {
    switch (engine_->mode()) {
        case MODE_COLLAB: return 1;
        case MODE_GAME: return 2;
        case MODE_BGM: return 3;
        case MODE_DIRECTOR: return 4;
        default: return 0;
    }
}

QString StudioConsole::tr2(const char* en, const char* ja) const {
    return lang_ == UiLang::JA ? QString::fromUtf8(ja) : QString::fromUtf8(en);
}

void StudioConsole::changed() { if (on_params_changed) on_params_changed(); }

void StudioConsole::build_ui() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    stage_ = new flow::Stage(this, QSize(1100, unit() == 4 ? 660 : 480));
    stage_->setObjectName(QStringLiteral("stage"));
    mini_bar_ = new flow::Stage(this, QSize(1100, 76));
    mini_bar_->setVisible(false);
    root->addWidget(stage_);
    root->addWidget(mini_bar_);
    setFixedSize(stage_->size());

    if (unit() == 0) build_voice();
    else if (unit() < 4) build_levels();
    else build_master();

    stage_->on_paint = [this](QPainter& p, const QRect& dirty) {
        if (dirty.top() < 56) paint_header(p);
        if (unit() == 0) paint_voice(p, dirty);
        else if (unit() < 4) paint_levels(p, dirty);
#if defined(MODEL600_PRO_EDITION)
        else paint_master(p, dirty);
#endif
    };
    stage_->on_press = [this](QPointF at) {
        if (!update_version_.isEmpty() && at.y() > height() - 36 && at.x() > RX - 120) { open_download(); return true; }
        const bool level = unit() == 4 ? at.y() < kLaneBottom || (at.y() > 524 && at.y() < 572) : at.y() > Y0 - 6 && at.y() < YB;
        if (level && at.y() > 56) { clear_peaks(); return true; }   // A click on the levels clears the held peak.
        return false;
    };
    mini_bar_->on_paint = [this](QPainter& p, const QRect&) { paint_mini(p); };
    relabel();
    sync_from_params();
}

flow::Slider* StudioConsole::add_slider(const QString& id, flow::Slider* s, double lo, double hi, double def, double base,
                                        const QString& unit, std::atomic<float>* param) {
    s->set_range(lo, hi, def, base);
    s->set_unit(unit, unit == QLatin1String("dB"), this->unit() != 0);
    s->setObjectName(QStringLiteral("knob_") + id);
    sliders_.insert(id, {s, param});
    connect(s, &flow::Slider::valueChanged, this, [this, param](double d) {
        param->store(static_cast<float>(d));
        stage_->update();
    });
    connect(s, &flow::Slider::released, this, &StudioConsole::changed);
    return s;
}

flow::Button* StudioConsole::add_button(const QString& id, const QRect& r, int px, bool strong) {
    auto* b = new flow::Button(stage_, r, px, strong);
    b->setObjectName(QStringLiteral("button_") + id);
    buttons_.insert(id, b);
    return b;
}

flow::Switch* StudioConsole::add_switch(const QString& id, double x, double y, std::atomic<int>* param) {
    auto* s = new flow::Switch(stage_, x, y);
    s->setObjectName(QStringLiteral("toggle_") + id);
    switches_.insert(id, {s, param});
    connect(s, &QAbstractButton::clicked, this, [this, param](bool on) {
        param->store(on ? 1 : 0);
        changed();
        refresh();
    });
    return s;
}

void StudioConsole::build_voice() {
    auto& P = engine_->params();
    auto* bleep = add_button(QStringLiteral("bleep"), QRect(852, 218, 104, 74), 16);
    connect(bleep, &QAbstractButton::pressed, this, [this] { engine_->bleep().trigger(3.0f); });
    connect(bleep, &QAbstractButton::released, this, [this] { engine_->bleep().stop(); });
    auto* cough = add_button(QStringLiteral("cough"), QRect(964, 218, 104, 74), 16);
    connect(cough, &QAbstractButton::pressed, this, [this] { engine_->cough().press(true); });
    connect(cough, &QAbstractButton::released, this, [this] { engine_->cough().release(); });

    add_slider(QStringLiteral("input"), flow::Slider::inline_row(stage_, 32, 346, 140, 230, 436), -18, 24, 0, 0, QStringLiteral("dB"), &P.input_gain_db);
    add_slider(QStringLiteral("output"), flow::Slider::inline_row(stage_, 472, 346, 530, 226, 804), -24, 24, 0, 0, QStringLiteral("dB"), &P.output_trim_db);
    connect(add_button(QStringLiteral("cal"), QRect(852, 326, 216, 40), 14, true), &QAbstractButton::clicked, this, &StudioConsole::run_calibration);

    auto* character = new flow::Segmented(stage_, 140, 385, 34, 13);
    character->setObjectName(QStringLiteral("selector_character"));
    selectors_.insert(QStringLiteral("character"), character);
    connect(character, &flow::Segmented::indexChanged, this, [this](int i) { engine_->params().character.store(i); changed(); });
    auto* space = new flow::Segmented(stage_, 432, 385, 34, 13);
    space->setObjectName(QStringLiteral("selector_space"));
    selectors_.insert(QStringLiteral("space"), space);
    connect(space, &flow::Segmented::indexChanged, this, [this](int i) { engine_->params().space_fx.store(i); changed(); });
    connect(add_button(QStringLiteral("ab"), QRect(852, 385, 216, 34), 13), &QAbstractButton::clicked, this, &StudioConsole::toggle_audition);

    add_switch(QStringLiteral("mono"), 32, 453, &P.auto_mono);
    look_ahead_ = new flow::Choice(stage_, QStringLiteral("1.5 ms"), QStringLiteral("0 ms"));
    look_ahead_->setObjectName(QStringLiteral("toggle_latency"));
    connect(look_ahead_, &QAbstractButton::clicked, this, [this](bool on) {
        engine_->params().zero_latency.store(on ? 0 : 1);
        changed();
        refresh();
    });
}

void StudioConsole::build_levels() {
    auto& P = engine_->params();
    const auto at = [this](double x) { return flow::Slider::stacked(stage_, x, 392, 320); };
    const QString dB = QStringLiteral("dB");
    if (unit() == 1) {
        add_slider(QStringLiteral("target"), at(32), -24, -8, -14.5, -14.5, QStringLiteral("LUFS"), &P.collab_target_lufs);
        add_slider(QStringLiteral("duck"), at(390), -12, 0, -3.5, 0, dB, &P.collab_duck_db);
        add_slider(QStringLiteral("output"), at(748), -24, 24, 0, 0, dB, &P.output_trim_db);
    } else if (unit() == 2) {
        add_slider(QStringLiteral("ceiling"), at(32), -12, 0, -6, 0, dB, &P.game_ceiling_db);
        add_slider(QStringLiteral("scoop"), at(390), -12, 0, -5, 0, dB, &P.game_scoop_db);
        add_slider(QStringLiteral("output"), at(748), -24, 24, 0, 0, dB, &P.output_trim_db);
    } else {
        add_slider(QStringLiteral("pocket"), at(32), -12, 0, -8.5, 0, dB, &P.bgm_pocket_db);
        add_slider(QStringLiteral("output"), at(390), -24, 24, 0, 0, dB, &P.output_trim_db);
        add_switch(QStringLiteral("safe"), 748, 388, &P.bgm_safe_mode);
        add_switch(QStringLiteral("swell"), 748, 422, &P.bgm_auto_swell);
    }
}

void StudioConsole::build_master() {
    double y = kLaneTop;
    for (int k = 0; k < 4; ++k) {
        const double h = k == 0 ? 122 : 78;
        auto* s = flow::Slider::bare(stage_, RX + 4, y + h / 2 + 12, 208);
        s->set_range(-12, 12, 0, 0);
        s->setObjectName(QStringLiteral("knob_trim%1").arg(k + 1));
        const Mode m = static_cast<Mode>(k);
        connect(s, &flow::Slider::valueChanged, this, [this, m](double d) {   // To UNIT 01-04 over the shared bus.
            if (bus_) bus_->push_trim(m, static_cast<float>(d));
            stage_->update();
        });
        trims_.push_back(s);
        y += h + kLaneGap;
    }
    auto* scene = new flow::Segmented(stage_, 82, 588, 36, 13);
    scene->setObjectName(QStringLiteral("selector_scene"));
    selectors_.insert(QStringLiteral("scene"), scene);
    connect(scene, &flow::Segmented::indexChanged, this, [this](int i) {
        engine_->params().apply_scene(i);
        if (on_scene_macro) on_scene_macro(i);
        changed();
    });
    connect(add_button(QStringLiteral("chapter"), QRect(444, 588, 152, 36), 13, true), &QAbstractButton::clicked, this, [this] {
        flash_chapter_until_ = clock_.elapsed() + 1500;
        emit chapterRequested();
        if (on_request_chapter) on_request_chapter();
    });
    connect(add_button(QStringLiteral("report"), QRect(604, 588, 144, 36), 13), &QAbstractButton::clicked, this, [this] {
        flash_report_until_ = clock_.elapsed() + 1500;
        const ModalScope modal(modal_depth_);   // The hook shows a message box.
        if (on_export_karte) on_export_karte();
    });
    connect(add_button(QStringLiteral("mono"), QRect(756, 588, 148, 36), 13), &QAbstractButton::clicked, this, [this] {
        auto& p = engine_->params();
        p.mono_check.store(p.mono_check.load() ? 0 : 1);
        refresh();
    });
    connect(add_button(QStringLiteral("reset"), QRect(912, 588, 156, 36), 13), &QAbstractButton::clicked, this, [this] {
        engine_->reset_meters();
        for (auto& pk : peaks_) pk.reset();
        refresh();
    });
}

void StudioConsole::relabel() {
    const bool ja = lang_ == UiLang::JA;
    const char* const titles[5][2] = {{"Vocal", "ボーカル"}, {"Call", "通話"}, {"Game", "ゲーム"}, {"BGM", "BGM"}, {"Master", "配信全体"}};
    setWindowTitle(QStringLiteral("MODEL 600  -  ") + tr2(titles[unit()][0], titles[unit()][1]));

    struct Name { const char* id; const char* en; const char* ja; };
    const Name names[] = {{"input", "Mic input", "マイクの入力"}, {"output", "Output", "出力"},
                          {"target", "Target level", "そろえる大きさ"}, {"duck", "Turn down while I talk", "話している間に下げる"},
                          {"ceiling", "Limit", "音の上限"}, {"scoop", "Room for my voice", "声のために空ける"},
                          {"pocket", "Turn down while I talk", "話している間に下げる"}};
    for (const Name& n : names)
        if (auto b = sliders_.value(QString::fromLatin1(n.id)); b.slider) b.slider->set_label(tr2(n.en, n.ja));
    const char* const lanes[4][2] = {{"Voice", "声"}, {"Call", "通話"}, {"Game", "ゲーム"}, {"BGM", "BGM"}};
    for (int i = 0; i < trims_.size(); ++i)
        trims_[i]->set_label(tr2(lanes[i][0], lanes[i][1]) + QStringLiteral("  ") + tr2("volume", "音量の調整"));

    if (auto* s = selectors_.value(QStringLiteral("character"))) {
        s->set_items(ja ? QStringList{QStringLiteral("やわらか"), QStringLiteral("放送"), QStringLiteral("大声")}
                        : QStringList{QStringLiteral("Soft"), QStringLiteral("Broadcast"), QStringLiteral("Loud")},
                     ja ? QVector<int>{84, 68, 68} : QVector<int>{58, 88, 58});
        s->move_to(ja ? 140 : 96, 385);
        s->setAccessibleName(tr2("Voice", "声の感じ"));
    }
    if (auto* s = selectors_.value(QStringLiteral("space"))) {
        s->set_items(ja ? QStringList{QStringLiteral("なし"), QStringLiteral("カラオケ"), QStringLiteral("お風呂"), QStringLiteral("ホール"), QStringLiteral("洞窟"), QStringLiteral("ラジオ")}
                        : QStringList{QStringLiteral("None"), QStringLiteral("Karaoke"), QStringLiteral("Bath"), QStringLiteral("Hall"), QStringLiteral("Cave"), QStringLiteral("Radio")},
                     ja ? QVector<int>{54, 74, 64, 64, 52, 64} : QVector<int>{64, 84, 62, 62, 66, 78});
        s->move_to(ja ? 432 : 388, 385);
        s->setAccessibleName(tr2("Effect", "響き"));
    }
    if (auto* s = selectors_.value(QStringLiteral("scene"))) {
        s->set_items({QStringLiteral("FPS"), tr2("Talk", "雑談"), tr2("Singing", "歌枠"), QStringLiteral("ASMR")}, {72, 72, 72, 72});
        s->setAccessibleName(tr2("Scene", "場面"));
    }

    const QString on = tr2("On", "オン"), off = tr2("Off", "オフ");
    const Name sw[] = {{"mono", "Centre one-sided mic", "片側だけの声を中央に"},
                       {"safe", "Singing (turn down 3 dB only)", "歌うとき（下げ幅を 3 dB に固定）"},
                       {"swell", "Bring music back while I'm away", "離席中は BGM を戻す"}};
    for (const Name& n : sw)
        if (auto b = switches_.value(QString::fromLatin1(n.id)); b.sw) b.sw->set_texts(tr2(n.en, n.ja), on, off);
    if (look_ahead_) {
        const double x = switches_.value(QStringLiteral("mono")).sw->right() + 28 + text_width(tr2("Look-ahead", "先読み"), 13, 600) + 12;
        look_ahead_->move(static_cast<int>(x), 440);
        look_ahead_->setAccessibleName(tr2("Look-ahead", "先読み"));
    }

    const QString held = tr2("while held", "押している間");
    const auto set = [this](const char* id, const QString& t, const QString& sub = QString()) {
        if (auto* b = buttons_.value(QString::fromLatin1(id))) b->set_texts(t, sub);
    };
    set("bleep", tr2("Bleep", "ピー音"), held);
    set("cough", tr2("Mute cough", "咳を消す"), held);
    if (auto* b = buttons_.value(QStringLiteral("cough"))) b->set_px(ja ? 16 : 14);
    set("cal", tr2("Set up in 10 seconds", "10秒で自動調整"));
    set("ab", tr2("Compare with original", "加工前の音と比べる"));
    set("chapter", tr2("Add chapter", "チャプターを打つ"));
    set("report", tr2("Report", "配信レポート"));
    set("mono", tr2("Check in mono", "モノラルで確認"));
    set("reset", tr2("Reset meters", "表示をリセット"));
    stage_->setToolTip(tr2("Right-click for settings", "右クリックで設定"));
    read_status();
    stage_->update();
    mini_bar_->update();
}

void StudioConsole::sync_from_params() {
    auto& p = engine_->params();
    for (const Bound& b : std::as_const(sliders_))
        if (!b.slider->dragging()) b.slider->set_value(static_cast<double>(b.param->load()));
    if (auto* s = selectors_.value(QStringLiteral("character"))) s->set_index(p.character.load());
    if (auto* s = selectors_.value(QStringLiteral("space"))) s->set_index(p.space_fx.load());
    if (auto* s = selectors_.value(QStringLiteral("scene"))) s->set_index(p.scene.load());
    for (const BoundSwitch& b : std::as_const(switches_)) b.sw->setChecked(b.param->load() != 0);
    if (look_ahead_) look_ahead_->setChecked(p.zero_latency.load() == 0);
    if (auto b = sliders_.value(QStringLiteral("pocket")); b.slider) b.slider->setEnabled(p.bgm_safe_mode.load() == 0);
    if (bus_ && bus_->raw())
        for (int i = 0; i < trims_.size(); ++i)
            if (!trims_[i]->dragging())
                trims_[i]->set_value(static_cast<double>(bus_->raw()->trim_value_db[i].load(std::memory_order_acquire)));
}

void StudioConsole::set_language(UiLang lang) {
    lang_ = lang;
    relabel();
}

void StudioConsole::set_update_available(const QString& version) {
    update_version_ = version;
    read_status();
    stage_->update();
}

// =============================================================================
//  StudioConsole: reading
// =============================================================================
void StudioConsole::read_links() {
    view_.link.fill(Link::None);
    view_.count.fill(0);
    if (!bus_ || !bus_->raw()) return;
    const std::int64_t now = now_us();
    for (std::size_t i = 0; i < kMaxSlots; ++i) {
        const auto& s = bus_->raw()->unit_slots[i];
        if (!s.in_use.load() || now - s.heartbeat_us.load() > SharedBus::kHeartbeatGcUs) continue;
        const int m = s.mode.load();
        if (m < 0 || m >= 5) continue;
        const auto k = static_cast<std::size_t>(m);
        ++view_.count[k];
        // "On" when any instance of this unit carries audio.
        if (s.signal_present.load()) view_.link[k] = Link::On;
        else if (view_.link[k] == Link::None) view_.link[k] = Link::Silent;
    }
}

void StudioConsole::read_unit(qint64 now, float dt) {
    const auto& t = engine_->telemetry();
    // The numbers of a source that stopped sending audio are stale, not live.
    const std::uint32_t blocks = t.blocks.load();
    if (blocks != blocks_seen_ || last_ms_ < 0) { blocks_seen_ = blocks; block_ms_ = now; }
    const bool live = blocks != 0 && now - block_ms_ < 300;
    const float out = live ? t.sample_peak_db.load() : -120.0f;

    peaks_[0].feed(out, now, dt);
    view_.lufs_s = live ? t.lufs_s.load() : -120.0f;
    view_.gr = live ? t.gr_db.load() : 0.0f;
    view_.duck = live ? t.duck_db.load() : 0.0f;
    view_.ride = live ? t.ride_db.load() : 0.0f;
    view_.limit = engine_->params().game_ceiling_db.load();

    float voice_act = 0.0f;
    if (bus_) bus_->read_voice_center(&voice_act);
    out_.feed(now, out);
    gr_.feed(now, view_.gr);
    duck_.feed(now, view_.duck);
    ride_.feed(now, view_.ride + view_.duck);
    talk_.feed(now, voice_act > 0.5f ? 1.0f : 0.0f);

    view_.talking = talk_latch_.feed(voice_act > 0.5f, now, 700);
    view_.limiting = limit_latch_.feed(view_.gr < -0.5f, now, 1200);
    view_.ducking = duck_latch_.feed(view_.duck < -0.5f, now, 500);
    view_.swelling = t.bgm_swelling.load() != 0;
    view_.cough_lift = t.bgm_cough_lift.load() != 0;

    if (unit() != 0) return;
    // One shout is normal; "too loud" means a quarter of the last 3 seconds sat
    // at the top or was held back by more than 3 dB.
    const int n = History::bins(3000);
    int hot = 0;
    for (int i = History::kPoints - n; i < History::kPoints; ++i) hot += out_.at(i) > -3.0f || gr_.at(i) < -3.0f;
    view_.too_loud = hot >= (view_.too_loud ? n / 10 : n / 4);
    // Silence is only called out once it cannot be a pause: 5 s if the mic was
    // never heard since the window opened, 20 s (the whole band) after that. A
    // noise remover in front of the unit makes real pauses completely silent.
    const float in = live ? t.input_peak_db.load() : -120.0f;
    if (in > -80.0f) { sound_ms_ = now; heard_ = true; }
    else if (last_ms_ < 0) sound_ms_ = now;
    view_.no_sound = now - sound_ms_ >= (heard_ ? History::kSpanMs : 5000);
    view_.misplug = t.hint_bgm_misplug.load() != 0;
}

#if defined(MODEL600_PRO_EDITION)
void StudioConsole::read_master(qint64 now, float dt) {
    const auto& t = engine_->telemetry();
    peaks_[4].feed(t.sample_peak_db.load(), now, dt);
    out_.feed(now, t.sample_peak_db.load());
    view_.lufs_s = t.lufs_s.load();
    view_.lufs_i = t.lufs_i.load();
    view_.peak_hot = peaks_[4].hold > -1.0f;
    view_.out_of_phase = phase_latch_.feed(t.phase_corr.load() < -0.3f, now, 2000);
    float voice_act = 0.0f;
    if (bus_) bus_->read_voice_center(&voice_act);
    talk_.feed(now, voice_act > 0.5f ? 1.0f : 0.0f);

    // Channels 01-04 from the shared bus.
    const std::int64_t now_bus = now_us();
    for (std::size_t k = 0; k < 4; ++k) {
        float sp = -120.0f;
        if (bus_ && bus_->raw())
            for (std::size_t i = 0; i < kMaxSlots; ++i) {
                const auto& s = bus_->raw()->unit_slots[i];
                if (!s.in_use.load() || s.mode.load() != static_cast<int>(k)) continue;
                if (now_bus - s.heartbeat_us.load() > SharedBus::kHeartbeatGcUs) continue;
                sp = std::max(sp, s.sample_peak_db.load());
            }
        peaks_[k].feed(sp, now, dt);
        lanes_[k].feed(now, sp);
    }
}
#endif

void StudioConsole::read_status() {
    const auto& t = engine_->telemetry();
    const float fs = t.sample_rate.load();
    const QString format = QStringLiteral("%1 kHz   %2 ch").arg(QString::number(fs / 1000.0f, 'g', 3)).arg(t.channels.load());
    QString s;
    if (unit() == 0 && t.bridge_mode.load()) s = tr2("Working with VC Edition (nothing is processed twice)", "VC Edition と連携中（二重に加工しません）");
    else if (!update_version_.isEmpty()) s = tr2("Update %1 is available (click to get it)", "アップデート %1 があります（クリックで入手）").arg(update_version_);
    else if (unit() == 4) {
        const double ms = fs > 0 ? engine_->latency_samples() * 1000.0 / static_cast<double>(fs) : 0.0;
        s = tr2("Look-ahead", "先読み") + QStringLiteral(" %1 ms   ").arg(ms, 0, 'f', 1) + format;
    } else if (view_.guard) s = tr2("Total is loud, so everything is turned down a little", "合計が大きいので、全体を少し下げています");
    else if (unit() == 0 && t.acapella_pad.load()) s = tr2("Only talk right now: 1.5 dB softer", "声だけなので、1.5 dB 下げています");
    else s = tr2("Running", "動作中") + QStringLiteral("   ") + format;
    view_.status = s;
}

void StudioConsole::refresh() { refresh_at(clock_.elapsed()); }

void StudioConsole::refresh_at(qint64 now) {
    const float dt = last_ms_ >= 0 ? std::clamp(static_cast<float>(now - last_ms_) / 1000.0f, 0.0f, 0.25f) : 0.033f;
    const View before = view_;
    sync_from_params();
    read_links();
    view_.guard = guard_latch_.feed(bus_ && bus_->raw() && bus_->raw()->guard_active.load() != 0, now, 1500);
#if defined(MODEL600_PRO_EDITION)
    if (director_) read_master(now, dt);
    else if (unit() != 4) read_unit(now, dt);
#else
    read_unit(now, dt);
#endif
    read_status();
    last_ms_ = now;

    if (auto b = sliders_.value(QStringLiteral("input")); b.slider) b.slider->set_alert(view_.too_loud);
    // The one thing to act on, for screen readers (the rest of the stage is drawn).
    stage_->setAccessibleDescription(view_.too_loud ? tr2("Too loud. Turn the mic down.", "大きすぎます。入力を下げてください")
                                     : view_.no_sound ? tr2("No sound from the mic", "マイクの音が来ていません")
                                     : view_.misplug ? tr2("This is music. Use filter [04] BGM POCKET", "音楽が入っています。[04] BGM・音楽用 のフィルタを使ってください") : QString());
    const auto lit = [this](const char* id, bool on) { if (auto* b = buttons_.value(QString::fromLatin1(id))) b->set_lit(on); };
    if (unit() == 0) {
        const int ab = engine_->audition().state();
        using A = dsp::AuditionRecorder;
        lit("ab", ab != A::IDLE);
        buttons_.value(QStringLiteral("ab"))->set_texts(
            ab == A::RECORDING ? tr2("Recording 3 seconds", "3秒録音しています") : ab == A::PLAY_DRY ? tr2("Playing: original", "再生中：加工前")
            : ab == A::PLAY_WET ? tr2("Playing: processed", "再生中：加工後") : tr2("Compare with original", "加工前の音と比べる"));
        lit("bleep", engine_->bleep().active());
        lit("cough", engine_->cough().active());
    } else if (unit() == 4) {
        lit("mono", engine_->params().mono_check.load() != 0);
        lit("chapter", clock_.elapsed() < flash_chapter_until_);
        lit("report", clock_.elapsed() < flash_report_until_);
        for (int i = 0; i < trims_.size(); ++i)
            trims_[i]->setVisible(!director_ || view_.link[static_cast<std::size_t>(i)] != Link::None);
    }

    if (mini_) { mini_bar_->update(); return; }
    // Repaint what moves; the header and the footer only when their text changed.
    if (before.link != view_.link || before.count != view_.count || before.misplug != view_.misplug) stage_->update(0, 0, stage_->width(), 56);
    if (before.status != view_.status || before.guard != view_.guard) stage_->update(0, stage_->height() - 40, stage_->width(), 40);
    const qint64 bin = now * History::kPoints / History::kSpanMs;
    const bool moved = bin != drawn_bin_;   // The curves advance 19 times a second, not 30.
    drawn_bin_ = bin;
    if (unit() == 4) {
        if (moved) stage_->update(0, 56, stage_->width(), 520);
        return;
    }
    if (moved) stage_->update(20, 56, 820, unit() == 0 ? 262 : 300);
    stage_->update(840, 56, 250, unit() == 0 ? 158 : 210);
}

// =============================================================================
//  StudioConsole: painting
// =============================================================================
void StudioConsole::paint_header(QPainter& p) {
    const char* const titles[5][2] = {{"Vocal", "ボーカル"}, {"Call", "通話"}, {"Game", "ゲーム"}, {"BGM", "BGM"}, {"Master", "配信全体"}};
    const char* const names[5][2] = {{"Voice", "声"}, {"Call", "通話"}, {"Game", "ゲーム"}, {"BGM", "BGM"}, {"Master", "全体"}};
    const int me = unit();
    const QString title = tr2(titles[me][0], titles[me][1]);
    text(p, 32, 38, title, 22, Col::ink, 700);
    double x = 32 + text_width(title, 22, 700) + 14;
    text(p, x, 38, QStringLiteral("MODEL 600"), 13, Col::sub, 600);
    if (view_.misplug) {
        x += 92;
        p.setPen(Qt::NoPen);
        p.setBrush(Col::warn);
        p.drawPolygon(QPolygonF({QPointF(x, 38), QPointF(x + 8, 24), QPointF(x + 16, 38)}));
        text(p, x + 24, 38, tr2("This is music. Use filter [04] BGM POCKET", "音楽が入っています。[04] BGM・音楽用 のフィルタを使ってください"), 14, Col::warn, 700);
    }
    // Which units are there: filled = sound, ring = silent, short line = not connected.
    x = stage_->width() - 32;
    for (int i = 4; i >= 0; --i) {
        const auto k = static_cast<std::size_t>(i);
        QString s = tr2(names[i][0], names[i][1]);
        if (view_.count[k] > 1) s += QStringLiteral(" ×%1").arg(view_.count[k]);
        const QColor col = i == me ? Col::ink : Col::sub;
        const int weight = i == me ? 700 : 500;
        p.setOpacity(view_.link[k] == Link::None ? 0.55 : 1.0);
        text(p, x, 36, s, 13, col, weight, Align::Right);
        const double dx = x - text_width(s, 13, weight) - 11;
        if (view_.link[k] == Link::On) { p.setPen(Qt::NoPen); p.setBrush(col); p.drawEllipse(QPointF(dx, 31.5), 4, 4); }
        else if (view_.link[k] == Link::Silent) { p.setPen(QPen(col, 1.4)); p.setBrush(Qt::NoBrush); p.drawEllipse(QPointF(dx, 31.5), 3.4, 3.4); }
        else hline(p, dx - 4, dx + 4, 31.5, col, 1.4);
        x = dx - 20;
    }
    p.setOpacity(1.0);
}

void StudioConsole::paint_readout(QPainter& p, const QString& value, const QString (&rows)[2][2], bool bad) {
    text(p, RX - 4, 124, value, 66, bad ? Col::stop : Col::ink, 700, Align::Left, -2.5);
    text(p, RR, 124, QStringLiteral("dB"), 18, Col::sub, 600, Align::Right);
    for (int i = 0; i < 2; ++i) {
        text(p, RX, 152 + i * 22, rows[i][0], 13, Col::sub);
        text(p, RR, 152 + i * 22, rows[i][1], 14, Col::ink, 700, Align::Right);
    }
}

void StudioConsole::paint_talking(QPainter& p, const QRectF& band, const QColor& base) {
    p.fillRect(band, base);
    int start = -1;
    for (int i = 0; i <= History::kPoints; ++i) {
        const bool on = i < History::kPoints && talk_.at(i) > 0.5f;
        if (on && start < 0) start = i;
        if (!on && start >= 0) {
            const double u = band.width() / History::kPoints;
            p.fillRect(QRectF(band.left() + start * u, band.top(), (i - start) * u, band.height()), Col::band);
            start = -1;
        }
    }
}

void StudioConsole::paint_axis(QPainter& p, const QRectF& band, const QString& note) {
    now_line(p, band.right(), band.top() - 4, band.bottom() + 4);
    text(p, band.left(), band.bottom() + 20, tr2("20 s ago", "20秒前"), 12, Col::sub);
    text(p, band.right(), band.bottom() + 20, tr2("Now", "いま"), 12, Col::ink, 700, Align::Center);
    text(p, band.center().x(), band.bottom() + 20, note, 12, Col::sub, 500, Align::Center);
}

void StudioConsole::paint_voice(QPainter& p, const QRect& dirty) {
    const QRectF band(X0, Y0, X1 - X0, Y1 - Y0);
    if (dirty.intersects(QRect(20, 56, 820, 262))) {
        const QRectF good = good_zone(band);
        p.fillRect(good, Col::band);
        if (view_.no_sound) {
            level_marks(p, band, {0, -6, -20});
            hline(p, X0, X1, Y1, Col::wave, 2);
            text(p, band.center().x(), 236, tr2("No sound from the mic", "マイクの音が来ていません"), 20, Col::warn, 700, Align::Center);
            text(p, band.center().x(), 262, tr2("Check the mic mute and the input selected in OBS", "マイクのミュートと、OBS で選んだ入力を確認してください"), 14, Col::ink, 500, Align::Center);
        } else {
            level_marks(p, band, {0, -6, -20, -40});
            const auto v = [this](int i) { return static_cast<double>(out_.at(i)); };
            flow::mountain(p, band, History::kPoints, v, Col::wave);
            if (view_.too_loud) {
                p.save();
                p.setClipRect(QRectF(X0, Y0 - 1, X1 - X0, good.top() - Y0 + 1), Qt::IntersectClip);
                flow::mountain(p, band, History::kPoints, v, Col::stop);
                p.restore();
            }
        }
        flow::tag(p, X0 + 10, good.top() + 20, tr2("Just right", "ちょうどいい"), 13);
        paint_axis(p, band, QString());
    }
    if (dirty.intersects(QRect(840, 56, 250, 158))) {
        const QString rows[2][2] = {{tr2("Last 3 s", "直近3秒の平均"), lufs(view_.lufs_s)}, {tr2("Held back", "抑えた量"), db(view_.gr)}};
        paint_readout(p, num(peaks_[0].hold), rows, view_.too_loud);
        if (view_.too_loud)
            text(p, RX, 200, tr2("Too loud. Turn the mic down.", "大きすぎます。入力を下げてください"), lang_ == UiLang::JA ? 12 : 14, Col::stop, 700);
    }
    if (dirty.bottom() > 380) {
        const bool ja = lang_ == UiLang::JA;
        text(p, 32, 407, tr2("Voice", "声の感じ"), 14, Col::ink, 600);
        text(p, ja ? 396 : 334, 407, tr2("Effect", "響き"), 14, Col::ink, 600);
        const double x = look_ahead_->x();
        text(p, x - 12, 457.5, tr2("Look-ahead", "先読み"), 13, Col::ink, 600, Align::Right);
        const QString note = tr2("0 ms catches peaks less well", "0 ms は音割れを防ぎにくくなります");
        const double nx = x + look_ahead_->width() + 12;
        // A long message on the right takes the place of the note.
        if (nx + text_width(note, 12) + 20 < RR - text_width(view_.status, 12)) text(p, nx, 457.5, note, 12, Col::sub);
        text(p, RR, 460, view_.status, 12, update_version_.isEmpty() ? Col::sub : Col::ink, 500, Align::Right);
    }
}

void StudioConsole::paint_levels(QPainter& p, const QRect& dirty) {
    const int me = unit();
    const QRectF band(X0, Y0, X1 - X0, YB - Y0);
    const QString talk_note = tr2("Lighter: while you talk", "明るい所は、あなたが話している間");
    if (dirty.intersects(QRect(20, 56, 820, 300))) {
        paint_talking(p, band, Col::ground);
        const auto out = [this](int i) { return static_cast<double>(out_.at(i)); };
        if (me == 1) {
            const QRectF top(X0, Y0, X1 - X0, 180);
            level_marks(p, top, {0, -6, -20, -40});
            flow::mountain(p, top, History::kPoints, out, Col::wave);
            // What the unit did to the call: above the line = up, below = down.
            const double y0 = 254, y1 = YB, mid = (y0 + y1) / 2;
            text(p, X0 - 10, mid + 4.5, QStringLiteral("0"), 13, Col::sub, 500, Align::Right);
            QPolygonF poly;
            poly << QPointF(X0, mid);
            for (int i = 0; i < History::kPoints; ++i)
                poly << QPointF(X0 + (X1 - X0) * i / (History::kPoints - 1), mid - std::clamp(static_cast<double>(ride_.at(i)), -12.0, 12.0) * 3);
            poly << QPointF(X1, mid);
            p.setOpacity(0.85);
            p.setPen(Qt::NoPen);
            p.setBrush(Col::ink);
            p.drawPolygon(poly);
            p.setOpacity(1.0);
            hline(p, X0, X1, mid, Col::sub);
            text(p, X0 + 10, y0 + 13, tr2("Turned up", "自動で上げた量"), 12, Col::ink, 600);
            text(p, X0 + 10, y1 - 5, tr2("Turned down", "自動で下げた量"), 12, Col::ink, 600);
            paint_axis(p, band, talk_note);
        } else if (me == 2) {
            const double y = flow::level_y(view_.limit, Y0, YB);
            level_marks(p, band, {-20, -40});
            hline(p, X0, X1, Y0, Col::rule);
            if (view_.limit < -2.4f) text(p, X0 - 10, Y0 + 4.5, QStringLiteral("0"), 13, Col::sub, 500, Align::Right);
            flow::mountain(p, band, History::kPoints, [this](int i) { return static_cast<double>(out_.at(i)) - static_cast<double>(gr_.at(i)); }, Col::wave, 0.34);
            flow::mountain(p, band, History::kPoints, out, Col::wave);
            QPen dash(Col::ink, 1.6);
            dash.setDashPattern({4.4, 3.1});
            dash.setCapStyle(Qt::FlatCap);
            p.setPen(dash);
            p.drawLine(QPointF(X0, y), QPointF(X1, y));
            text(p, X0 - 10, y + 4.5, num(view_.limit).replace(QStringLiteral(".0"), QString()), 13, Col::ink, 700, Align::Right);
            flow::tag(p, X0 + 10, view_.limit < -3.5f ? y - 8 : y + 21, tr2("Limit", "音の上限"), 13);
            paint_axis(p, band, tr2("Lighter: while you talk. Faint: held back", "明るい所は、あなたが話している間。薄い所は抑えた分"));
        } else {
            level_marks(p, band, {0, -6, -20, -40});
            flow::mountain(p, band, History::kPoints, [this](int i) { return static_cast<double>(out_.at(i)) - static_cast<double>(duck_.at(i)); }, Col::wave, 0.34);
            flow::mountain(p, band, History::kPoints, out, Col::wave);
            paint_axis(p, band, tr2("Lighter: while you talk. Faint: how much was turned down", "明るい所は、あなたが話している間。薄い所は下げた分"));
        }
    }
    if (dirty.intersects(QRect(840, 56, 250, 210))) {
        const QString avg = tr2("Last 3 s", "直近3秒の平均");
        QString said[2];
        if (me == 1) {
            const QString rows[2][2] = {{avg, lufs(view_.lufs_s)}, {tr2("Auto level", "自動の補正"), num_signed(view_.ride) + QStringLiteral(" dB")}};
            paint_readout(p, num(peaks_[0].hold), rows, false);
            if (view_.talking && view_.ducking) { said[0] = tr2("You are talking, so the", "あなたが話しているので"); said[1] = tr2("call is turned down", "相手の声を下げています"); }
        } else if (me == 2) {
            const QString rows[2][2] = {{avg, lufs(view_.lufs_s)}, {tr2("Held back", "抑えた量"), db(view_.gr)}};
            paint_readout(p, num(peaks_[0].hold), rows, false);
            int n = 0;
            if (view_.limiting) said[n++] = tr2("Holding back a loud sound", "大きな音を抑えています");
            if (view_.ducking) said[n++] = tr2("Making room for your voice", "声の高さの音を下げています");
        } else {
            const QString rows[2][2] = {{avg, lufs(view_.lufs_s)}, {tr2("Turned down", "下げた量"), db(view_.duck)}};
            paint_readout(p, num(peaks_[0].hold), rows, false);
            if (view_.swelling) { said[0] = tr2("You are away, so the", "離席中なので"); said[1] = tr2("music is turned up", "BGM を戻しています"); }
            else if (view_.cough_lift) { said[0] = tr2("Your cough is muted, so the", "咳を消している間、"); said[1] = tr2("music is a little louder", "BGM を少し上げています"); }
            else if (view_.ducking) { said[0] = tr2("You are talking, so the", "あなたが話しているので"); said[1] = tr2("music is turned down", "BGM を下げています"); }
        }
        text(p, RX, 226, said[0], 14, Col::ink, 600);
        text(p, RX, 247, said[1], 14, Col::ink, 600);
    }
    if (dirty.bottom() > 440)
        text(p, RR, 460, view_.status, 12, update_version_.isEmpty() ? Col::sub : Col::ink, 500, Align::Right);
}

#if defined(MODEL600_PRO_EDITION)
void StudioConsole::paint_master(QPainter& p, const QRect& dirty) {
    const char* const names[4][2] = {{"Voice", "声"}, {"Call", "通話"}, {"Game", "ゲーム"}, {"BGM", "BGM"}};
    const char* const missing[4][2] = {
        {"Not connected. Add filter [01] VOCAL MASTER to your mic", "つながっていません。マイクに [01] マイク・声用 のフィルタを追加してください"},
        {"Not connected. Add filter [02] COLLAB RIDER to your call audio", "つながっていません。通話の音源に [02] コラボ・通話用 のフィルタを追加してください"},
        {"Not connected. Add filter [03] GAME IMPACT to your game audio", "つながっていません。ゲームの音源に [03] ゲーム音用 のフィルタを追加してください"},
        {"Not connected. Add filter [04] BGM POCKET to your music source", "つながっていません。BGM の音源に [04] BGM・音楽用 のフィルタを追加してください"}};
    const QRectF all(LX0, kLaneTop, X1 - LX0, kLaneBottom - kLaneTop);
    if (dirty.top() < 530 && dirty.bottom() > 56) {
        paint_talking(p, all, Col::ground);
        double y = kLaneTop;
        for (int k = 0; k < 4; ++k) {
            const auto i = static_cast<std::size_t>(k);
            const double h = k == 0 ? 122 : 78, cy = y + h / 2;
            const QRectF lane(LX0, y, X1 - LX0, h);
            const bool gone = director_ && view_.link[i] == Link::None;
            text(p, 32, cy + 1, tr2(names[k][0], names[k][1]), k == 0 ? 20 : 17, gone ? Col::sub : Col::ink, 700);
            text(p, 32, cy + 22, gone ? QStringLiteral("— dB") : db(peaks_[i].hold), 14, Col::sub, 600);
            if (gone) {
                p.fillRect(lane, Col::ground);
                text(p, lane.center().x(), cy + 5, tr2(missing[k][0], missing[k][1]), 14, Col::ink, 500, Align::Center);
            } else {
                flow::mountain(p, lane, History::kPoints, [&](int n) { return static_cast<double>(lanes_[i].at(n)); }, k == 0 ? Col::ink : Col::wave, k == 0 ? 1.0 : 0.72);
                text(p, RX, cy - 12, tr2("Volume", "音量の調整"), 13, Col::sub);
                text(p, RR, cy - 12, num_signed(trims_[k]->value()), 15, Col::ink, 700, Align::Right);
            }
            hline(p, LX0, X1, y + h, Col::rule);
            y += h + kLaneGap;
        }
        if (!director_)
            text(p, all.center().x(), kLaneTop + 66, tr2("This screen needs a Pro licence", "この画面を使うには、Pro のライセンスが必要です"), 16, Col::ink, 600, Align::Center);
        paint_axis(p, all, tr2("Lighter: while you talk", "明るい所は、あなたが話している間"));
    }
    if (dirty.bottom() > 516 && dirty.top() < 580) {
        const double y = 556;
        const double v = static_cast<double>(view_.lufs_i);
        const bool has = v > -99.0, over = has && v > -10.5;
        const QColor col = over ? Col::stop : Col::ink;
        text(p, 32, y + 1, num(v), 44, col, 700, Align::Left, -1.5);
        const double lx = std::max(162.0, 32 + text_width(num(v), 44, 700, -1.5) + 10);
        text(p, lx, y - 15, QStringLiteral("LUFS"), 13, Col::sub, 600);
        text(p, lx, y + 1, tr2("Whole stream", "配信全体の平均"), 13, Col::sub);
        // -20 .. -6 LUFS with the YouTube range marked.
        const double bx = 290, bw = 250;
        const auto px = [&](double d) { return bx + bw * (std::clamp(d, -20.0, -6.0) + 20.0) / 14.0; };
        p.setPen(QPen(Col::rule, 4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(bx, y - 12), QPointF(bx + bw, y - 12));
        p.setPen(QPen(Col::wave, 12, Qt::SolidLine, Qt::FlatCap));
        p.drawLine(QPointF(px(-13.5), y - 12), QPointF(px(-10.5), y - 12));
        if (has) {
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawPolygon(QPolygonF({QPointF(px(v), y - 20), QPointF(px(v) - 6, y - 30), QPointF(px(v) + 6, y - 30)}));
        }
        if (over) text(p, bx + bw / 2, y + 12, tr2("Louder than the YouTube guide", "YouTube の目安より大きいです"), 12, col, 700, Align::Center);
        else if (has && v < -13.5) text(p, bx + bw / 2, y + 12, tr2("Quieter than the YouTube guide", "YouTube の目安より小さいです"), 12, Col::ink, 600, Align::Center);
        else text(p, px(-12), y + 12, tr2("YouTube guide", "YouTube の目安"), 12, Col::sub, 500, Align::Center);
        const QString rows[3][2] = {{tr2("Peak", "ピーク"), db(peaks_[4].hold)}, {tr2("Last 3 s", "直近3秒"), lufs(view_.lufs_s)},
                                    {tr2("Left / right", "左右のずれ"), view_.out_of_phase ? tr2("Out of phase", "逆になっています") : tr2("OK", "なし")}};
        const bool bad[3] = {view_.peak_hot, false, view_.out_of_phase};
        for (int i = 0; i < 3; ++i) {
            text(p, 600 + i * 160, y - 15, rows[i][0], 13, Col::sub);
            text(p, 600 + i * 160, y + 5, rows[i][1], 16, bad[i] ? Col::stop : Col::ink, 700);
        }
    }
    if (dirty.bottom() > 584) {
        text(p, 32, 611, tr2("Scene", "場面"), 14, Col::ink, 600);
        int live = 0;
        for (std::size_t k = 0; k < 4; ++k) live += view_.link[k] != Link::None;
        const QString s = view_.guard ? tr2("Total is loud, so everything is turned down a little", "合計が大きいので、全体を少し下げています")
                          : live == 0 ? tr2("Not connected to any sound", "どの音ともつながっていません")
                                      : tr2("Connected to %1 sounds", "%1 つの音とつながっています").arg(live);
        text(p, 32, 645, s, 12, view_.guard ? Col::ink : Col::sub, view_.guard ? 600 : 500);
        text(p, RR, 645, view_.status, 12, update_version_.isEmpty() ? Col::sub : Col::ink, 500, Align::Right);
    }
}
#endif

void StudioConsole::paint_mini(QPainter& p) {
    const char* const titles[5][2] = {{"Vocal", "ボーカル"}, {"Call", "通話"}, {"Game", "ゲーム"}, {"BGM", "BGM"}, {"Master", "配信全体"}};
    const int me = unit();
    const bool voice = me == 0;
    text(p, 24, 46, tr2(titles[me][0], titles[me][1]), 18, Col::ink, 700);
    const QRectF band(124, 10, 576, 56);
    if (voice || me == 4) p.fillRect(good_zone(band), Col::band);
    else paint_talking(p, band, Col::ground);
    hline(p, band.left(), band.right(), band.bottom(), Col::rule);
    const auto v = [this](int i) { return static_cast<double>(out_.at(i)); };
    flow::mountain(p, band, History::kPoints, v, Col::wave);
    if (view_.too_loud) {
        p.save();
        p.setClipRect(QRectF(band.left(), band.top() - 1, band.width(), good_zone(band).top() - band.top() + 1));
        flow::mountain(p, band, History::kPoints, v, Col::stop);
        p.restore();
    }
    now_line(p, band.right(), band.top() - 2, band.bottom() + 2);
    text(p, 842, 51, num(peaks_[me == 4 ? 4 : 0].hold), 38, view_.too_loud || view_.peak_hot ? Col::stop : Col::ink, 700, Align::Right, -1.5);
    text(p, 850, 51, QStringLiteral("dB"), 14, Col::sub, 600);

    QString head, body;
    QColor col = Col::warn;
    if (view_.too_loud) { col = Col::stop; head = tr2("Too loud", "大きすぎます"); body = tr2("Turn the mic down", "マイクの入力を下げてください"); }
    else if (view_.no_sound) { head = tr2("No sound from the mic", "マイクの音が来ていません"); body = tr2("Check the mic mute", "ミュートを確認してください"); }
    else if (view_.misplug) { head = tr2("This is music", "音楽が入っています"); body = tr2("Use filter [04] BGM POCKET", "[04] BGM・音楽用 のフィルタへ"); }
    if (!head.isEmpty()) {
        text(p, 892, 32, head, 14, col, 700);
        text(p, 892, 54, body, 13, Col::ink);
        return;
    }
    text(p, 892, 32, tr2("Last 3 s", "直近3秒"), 13, Col::sub);
    text(p, 1076, 32, lufs(view_.lufs_s), 14, Col::ink, 700, Align::Right);
    const QString key = me == 4 ? tr2("Whole stream", "全体の平均") : me == 1 ? tr2("Auto level", "自動の補正") : me == 3 ? tr2("Turned down", "下げた量") : tr2("Held back", "抑えた量");
    const QString val = me == 4 ? lufs(view_.lufs_i) : me == 1 ? num_signed(view_.ride) + QStringLiteral(" dB") : db(me == 3 ? view_.duck : view_.gr);
    text(p, 892, 54, key, 13, Col::sub);
    text(p, 1076, 54, val, 14, Col::ink, 700, Align::Right);
}

// =============================================================================
//  StudioConsole: window behaviour
// =============================================================================
void StudioConsole::clear_peaks() {
    engine_->telemetry().reset_holds();
    for (auto& pk : peaks_) pk.reset();
}

void StudioConsole::open_download() { QDesktopServices::openUrl(QUrl(QString::fromLatin1(kDownloadUrl))); }

void StudioConsole::show_menu(const QPoint& global) {
    const ModalScope modal(modal_depth_);
    QMenu menu(this);
    menu.setPalette(studio_palette());
    menu.setFont(make_font(13));
    QAction* ja = menu.addAction(QStringLiteral("日本語"));
    QAction* en = menu.addAction(QStringLiteral("English"));
    ja->setCheckable(true);
    en->setCheckable(true);
    ja->setChecked(lang_ == UiLang::JA);
    en->setChecked(lang_ == UiLang::EN);
    menu.addSeparator();
    QAction* pin = menu.addAction(tr2("Always on top", "常に手前に表示"));
    pin->setCheckable(true);
    pin->setChecked(pinned_);
    QAction* mini = menu.addAction(tr2("Compact view", "コンパクト表示"));
    mini->setCheckable(true);
    mini->setChecked(mini_);
    menu.addSeparator();
    QAction* cal = nullptr;
    if (!director_ && engine_->mode() == MODE_VOICE) cal = menu.addAction(tr2("10 s auto calibrate...", "10秒 自動測定…"));
    QAction* reset = menu.addAction(tr2("Reset to defaults", "初期設定に戻す"));
    QAction* upd = nullptr;
    if (!update_version_.isEmpty())
        upd = menu.addAction(tr2("Download update %1", "アップデート %1 を入手").arg(update_version_));
    QAction* deact = nullptr;
    if (director_) {
        menu.addSeparator();
        deact = menu.addAction(tr2("Deactivate this PC...", "このPCの認証を解除…"));
    }
    QAction* chosen = menu.exec(global);
    if (!chosen) return;
    if (chosen == ja) set_language(UiLang::JA);
    else if (chosen == en) set_language(UiLang::EN);
    else if (chosen == pin) toggle_pin(!pinned_);
    else if (chosen == mini) toggle_mini(!mini_);
    else if (cal && chosen == cal) run_calibration();
    else if (chosen == reset) {
        const auto answer = QMessageBox::question(this, QStringLiteral("MODEL 600"),
            tr2("Reset every control to its default?\nThe calibrated input gain is kept.",
                "すべての操作を初期設定に戻しますか？\n測定済みの入力ゲインはそのまま残ります。"));
        if (answer == QMessageBox::Yes) panic_reset();
    } else if (upd && chosen == upd) {
        open_download();
    } else if (deact && chosen == deact) {
        const auto answer = QMessageBox::question(this, QStringLiteral("MODEL 600"),
            tr2("Deactivate the licence on this PC?\nDo this before moving to another PC.",
                "このPCのライセンス認証を解除しますか？\n別のPCで使うときに行います。"));
        if (answer == QMessageBox::Yes && on_deactivate_pc) on_deactivate_pc();
    }
}

void StudioConsole::contextMenuEvent(QContextMenuEvent* e) {
    show_menu(e->globalPos());   // Controls and the drawn surface pass it up.
    e->accept();
}

void StudioConsole::mouseDoubleClickEvent(QMouseEvent* e) {
    if (mini_) toggle_mini(false);   // Double-click the compact strip to open the full panel.
    QDialog::mouseDoubleClickEvent(e);
}

void StudioConsole::showEvent(QShowEvent* e) {
    QDialog::showEvent(e);
    clamp_to_screen();
    refresh();
    timer_->start();
}

void StudioConsole::hideEvent(QHideEvent* e) {
    timer_->stop();   // 0.00 % CPU while hidden.
    // Closed while a hold button is down: its release never arrives.
    if (auto* b = buttons_.value(QStringLiteral("bleep")); b && b->isDown()) engine_->bleep().stop();
    if (auto* b = buttons_.value(QStringLiteral("cough")); b && b->isDown()) engine_->cough().release();
    QDialog::hideEvent(e);
}

void StudioConsole::clamp_to_screen() {
    QScreen* scr = screen();
    if (!scr && windowHandle()) scr = windowHandle()->screen();
    if (!scr) scr = QGuiApplication::primaryScreen();
    if (!scr) return;
    const QRect avail = scr->availableGeometry();
    QRect g = frameGeometry();
    if (g.right() > avail.right()) g.moveRight(avail.right() - 4);
    if (g.bottom() > avail.bottom()) g.moveBottom(avail.bottom() - 4);
    if (g.left() < avail.left()) g.moveLeft(avail.left() + 4);
    if (g.top() < avail.top()) g.moveTop(avail.top() + 4);
    move(g.topLeft());
}

void StudioConsole::toggle_pin(bool on) {
    pinned_ = on;
    Qt::WindowFlags f = windowFlags();
    f.setFlag(Qt::WindowStaysOnTopHint, on);
    setWindowFlags(f);
    show();   // Re-applying flags hides the window.
}

void StudioConsole::toggle_mini(bool on) {
    mini_ = on;
    stage_->setVisible(!on);
    mini_bar_->setVisible(on);
    setFixedSize(on ? mini_bar_->size() : stage_->size());
    refresh();
}

void StudioConsole::panic_reset() {
    engine_->params().factory_reset_keep_calibration();
    engine_->telemetry().reset_holds();
    engine_->reset_meters();
    for (auto& pk : peaks_) pk.reset();
    sync_from_params();
    changed();
}

void StudioConsole::run_calibration() {
    if (engine_->calibrator().running()) return;
    const ModalScope modal(modal_depth_);
    if (std::abs(engine_->params().input_gain_db.load()) > 0.05f) {
        const auto answer = QMessageBox::question(this, QStringLiteral("MODEL 600"),
            lang_ == UiLang::JA ? QStringLiteral("測定済みの入力ゲイン（%1 dB）を上書きしますか？").arg(num_signed(static_cast<double>(engine_->params().input_gain_db.load())))
                                : QStringLiteral("Overwrite the calibrated input gain (%1 dB)?").arg(num_signed(static_cast<double>(engine_->params().input_gain_db.load()))));
        if (answer != QMessageBox::Yes) return;
    }
    CalibrationDialog dlg(engine_, lang_, this);
    dlg.exec();
    changed();   // Persist a committed input gain.
}

void StudioConsole::toggle_audition() {
    auto& a = engine_->audition();
    if (a.playing() || a.capturing()) { a.stop(); return; }
    a.start_record(engine_->telemetry().sample_rate.load());   // Records 3 s, then loops DRY / processed by itself.
}

} // namespace sw::model600::ui
