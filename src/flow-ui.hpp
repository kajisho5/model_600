// =============================================================================
//  MODEL 600 // BROADCAST SUITE  -  SEVENTHWELL
//  flow-ui.hpp  [Layer 2]  GUI v3 "flow": colours, text, history and controls.
//
//  Implements docs/design/v3/DESIGN_V3.md. Everything is drawn with QPainter at
//  logical pixels; there are no image assets. Colour is reserved for things the
//  user has to act on: a normal screen is neutral.
// =============================================================================
#ifndef SEVENTHWELL_MODEL600_FLOW_UI_HPP
#define SEVENTHWELL_MODEL600_FLOW_UI_HPP

#include <QAbstractButton>
#include <QColor>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include <functional>
#include <vector>

class QKeyEvent;
class QMouseEvent;
class QPainter;
class QWheelEvent;

namespace sw::model600::ui::flow {

struct Col {
    static inline const QColor ground{0x26, 0x2B, 0x33};
    static inline const QColor face{0x34, 0x3B, 0x45};
    static inline const QColor band{0x32, 0x39, 0x43};
    static inline const QColor rule{0x4A, 0x53, 0x5F};
    static inline const QColor ink{0xF1, 0xF3, 0xF5};
    static inline const QColor sub{0xAA, 0xB4, 0xBF};
    static inline const QColor wave{0xB9, 0xC4, 0xCF};
    static inline const QColor warn{0xF5, 0xB8, 0x3D};   // Something to check.
    static inline const QColor stop{0xFF, 0x7A, 0x66};   // Something to turn down now.
};

enum class Align { Left, Center, Right };

// Text at a baseline. Digits keep a fixed width, so live numbers do not jitter.
void text(QPainter& p, double x, double y, const QString& s, int px, const QColor& c, int weight = 500,
          Align align = Align::Left, double spacing = 0.0);
// A label that stays readable on top of a level curve.
void tag(QPainter& p, double x, double y, const QString& s, int px);
double text_width(const QString& s, int px, int weight = 500, double spacing = 0.0);

// Number formatting: one decimal, a real minus sign, an em dash for silence.
QString num(double v);
QString num_signed(double v);

// The last 20 seconds of one value, in fixed time bins (374 points).
class History {
public:
    static constexpr int kPoints = 374;
    static constexpr qint64 kSpanMs = 20000;
    enum class Keep { Max, Min };
    History() : History(-120.0f) {}
    explicit History(float empty, Keep keep = Keep::Max) : empty_(empty), keep_(keep), v_(kPoints, empty) {}
    void feed(qint64 now_ms, float v);
    void clear();
    float at(int i) const { return v_[static_cast<std::size_t>((head_ + 1 + i) % kPoints)]; }   // 0 = oldest.
    static int bins(qint64 ms) { return static_cast<int>(ms * kPoints / kSpanMs); }
private:
    float empty_;
    Keep keep_;
    std::vector<float> v_;
    int head_ = 0;
    qint64 bin_ = -1;
};

// A condition that stays shown for a moment, so messages do not flicker.
struct Latch {
    qint64 until = -1;
    bool feed(bool on, qint64 now, qint64 hold_ms) { if (on) until = now + hold_ms; return now < until; }
};

// Peak number: falls 20 dB per second after holding for 1.5 s.
struct PeakHold {
    float bar = -120.0f, hold = -120.0f;
    qint64 hold_ms = 0;
    void feed(float db, qint64 now_ms, float dt_s);
    void reset() { bar = hold = -120.0f; hold_ms = 0; }
};

// ---- Drawing shared by every screen -------------------------------------------
// dB -> y inside a band whose top is 0 dB and whose bottom is -48 dB.
double level_y(double db, double y0, double y1);
// A filled level curve. `value(i)` gives point i of n, left to right.
void mountain(QPainter& p, const QRectF& band, int n, const std::function<double(int)>& value, const QColor& c, double opacity = 1.0);

// A plain surface drawn by its owner; the controls are its children.
class Stage : public QWidget {
public:
    Stage(QWidget* parent, QSize size) : QWidget(parent) { setFixedSize(size); }
    std::function<void(QPainter&, const QRect&)> on_paint;
    std::function<bool(QPointF)> on_press;   // Returns whether the click was used.
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
};

// ---- Controls ----------------------------------------------------------------
class Slider : public QWidget {
    Q_OBJECT
public:
    // Inline: name, track and value on one line. Stacked: name and value above the track.
    static Slider* inline_row(QWidget* parent, double x, double y, double track_x, double track_w, double value_x);
    static Slider* stacked(QWidget* parent, double x, double y, double w);
    static Slider* bare(QWidget* parent, double x, double y, double w);   // Track only.
    void set_range(double lo, double hi, double def, double base);
    void set_unit(const QString& unit, bool with_sign, bool show_unit) { unit_ = unit; signed_ = with_sign; show_unit_ = show_unit; }
    void set_label(const QString& label, const QString& tip = QString());
    void set_value(double v, bool notify = false);
    double value() const noexcept { return value_; }
    void set_alert(bool on) { if (alert_ != on) { alert_ = on; update(); } }
    bool dragging() const noexcept { return dragging_; }
signals:
    void valueChanged(double v);
    void released();
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void focusOutEvent(QFocusEvent*) override;
    void changeEvent(QEvent*) override;
private:
    Slider(QWidget* parent, const QRectF& box, double tx, double ty, double tw);
    double pos(double v) const { return tx_ + tw_ * (v - lo_) / (hi_ - lo_); }
    bool on_track(QPointF p) const;
    QString value_text() const;
    void refresh_tip();
    enum class Text { Inline, Stacked, None } text_ = Text::None;
    double tx_, ty_, tw_, text_y_ = 0, value_x_ = 0;
    double lo_ = 0, hi_ = 1, def_ = 0, base_ = 0, value_ = 0;
    double drag_x_ = 0, drag_v_ = 0;
    bool dragging_ = false, kb_focus_ = false, alert_ = false, signed_ = true, show_unit_ = false;
    QString unit_ = QStringLiteral("dB"), label_, tip_;
};

// One of several named choices, all visible.
class Segmented : public QWidget {
    Q_OBJECT
public:
    Segmented(QWidget* parent, double x, double y, int h, int px);
    void set_items(const QStringList& names, const QVector<int>& widths);
    void move_to(double x, double y);
    void set_index(int i, bool notify = false);
    int index() const noexcept { return index_; }
signals:
    void indexChanged(int i);
protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void focusOutEvent(QFocusEvent*) override;
private:
    int px_, index_ = 0;
    bool kb_focus_ = false;
    QStringList names_;
    QVector<int> widths_;
};

// Buttons show a focus ring only after keyboard use.
class Press : public QAbstractButton {
    Q_OBJECT
protected:
    explicit Press(QWidget* parent);
    void focusInEvent(QFocusEvent*) override;
    void focusOutEvent(QFocusEvent*) override;
    bool ring_ = false;
};

// Name, switch and "On / Off".
class Switch : public Press {
    Q_OBJECT
public:
    Switch(QWidget* parent, double x, double y);
    void set_texts(const QString& label, const QString& on, const QString& off);
    double right() const { return x() + width(); }
protected:
    void paintEvent(QPaintEvent*) override;
private:
    QString on_, off_;
    double lw_ = 0;
};

// Two named values; clicking takes the other one. Checked = the first value.
class Choice : public Press {
    Q_OBJECT
public:
    Choice(QWidget* parent, const QString& first, const QString& second);
protected:
    void paintEvent(QPaintEvent*) override;
private:
    QString first_, second_;
};

class Button : public Press {
    Q_OBJECT
public:
    Button(QWidget* parent, const QRect& r, int px, bool strong = false);
    void set_texts(const QString& label, const QString& sub = QString());
    void set_lit(bool on) { if (lit_ != on) { lit_ = on; update(); } }
    bool lit() const noexcept { return lit_; }
    void set_px(int px) { px_ = px; update(); }
protected:
    void paintEvent(QPaintEvent*) override;
private:
    int px_;
    bool strong_, lit_ = false;
    QString sub_;
};

} // namespace sw::model600::ui::flow

#endif // SEVENTHWELL_MODEL600_FLOW_UI_HPP
