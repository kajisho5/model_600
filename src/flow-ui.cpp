// =============================================================================
//  MODEL 600 // BROADCAST SUITE  -  SEVENTHWELL
//  flow-ui.cpp  [Layer 2]  GUI v3 controls (see flow-ui.hpp).
// =============================================================================
#include "flow-ui.hpp"
#include "ui-theme.hpp"

#include <QEvent>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPolygonF>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace sw::model600::ui::flow {

namespace {

QFont font_of(int px, int weight) { return make_font(px, weight); }

double digit_cell(const QFontMetricsF& fm) {
    double w = 0;
    for (char d = '0'; d <= '9'; ++d) w = std::max(w, fm.horizontalAdvance(QLatin1Char(d)));
    return w;
}

// Splits text into runs of non-digits and single digits. Large numbers keep
// their natural spacing: they are held for 1.5 s, and a fixed-width 1 looks loose.
template <typename Fn>
void runs(const QString& s, int px, Fn fn) {
    if (px >= 30) { fn(s, false); return; }
    qsizetype i = 0;
    while (i < s.size()) {
        const auto is_digit = [&](qsizetype k) { return s.at(k) >= QLatin1Char('0') && s.at(k) <= QLatin1Char('9'); };
        qsizetype j = i + 1;
        const bool digit = is_digit(i);
        if (!digit) while (j < s.size() && !is_digit(j)) ++j;
        fn(s.mid(i, j - i), digit);
        i = j;
    }
}

void focus_ring(QPainter& p, const QRectF& r, double radius) {
    p.setPen(QPen(Col::ink, 1.5));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r.adjusted(0.75, 0.75, -0.75, -0.75), radius, radius);
}

} // namespace

void tag(QPainter& p, double x, double y, const QString& s, int px) {
    p.setPen(Qt::NoPen);
    p.setBrush(Col::band);
    p.drawRoundedRect(QRectF(x - 6, y - px - 1, text_width(s, px, 600) + 12, px + 7), 3, 3);
    text(p, x, y, s, px, Col::ink, 600);
}

double text_width(const QString& s, int px, int weight, double spacing) {
    const QFontMetricsF fm(font_of(px, weight));
    const double cell = digit_cell(fm);
    double w = 0;
    runs(s, px, [&](const QString& t, bool digit) {
        w += (digit ? cell : fm.horizontalAdvance(t)) + spacing * static_cast<double>(t.size());
    });
    return w;
}

void text(QPainter& p, double x, double y, const QString& s, int px, const QColor& c, int weight, Align align, double spacing) {
    if (s.isEmpty()) return;
    QFont f = font_of(px, weight);
    if (spacing != 0.0) f.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
    const QFontMetricsF fm(font_of(px, weight));
    const double cell = digit_cell(fm);
    if (align != Align::Left) x -= text_width(s, px, weight, spacing) * (align == Align::Right ? 1.0 : 0.5);
    p.setFont(f);
    p.setPen(c);
    runs(s, px, [&](const QString& t, bool digit) {
        const double w = fm.horizontalAdvance(t);
        p.drawText(QPointF(digit ? x + (cell - w) / 2 : x, y), t);
        x += (digit ? cell : w) + spacing * static_cast<double>(t.size());
    });
}

QString num(double v) {
    if (!(v > -99.0)) return QStringLiteral("\u2014");
    if (std::abs(v) < 0.05) v = 0.0;
    return QString::number(v, 'f', 1).replace(QLatin1Char('-'), QChar(0x2212));
}

QString num_signed(double v) {
    return (v >= 0.05 ? QStringLiteral("+") : QString()) + num(v);
}

// ---- History -------------------------------------------------------------------
void History::feed(qint64 now_ms, float v) {
    const qint64 bin = now_ms * kPoints / kSpanMs;
    if (bin_ < 0 || bin < bin_) bin_ = bin - 1;
    if (bin == bin_) {
        float& cur = v_[static_cast<std::size_t>(head_)];
        cur = keep_ == Keep::Max ? std::max(cur, v) : std::min(cur, v);
        return;
    }
    // A short timer hiccup repeats the value; a real gap (window hidden) stays empty.
    const qint64 steps = std::min<qint64>(bin - bin_, kPoints);
    const float fill = bin - bin_ <= bins(500) ? v : empty_;
    for (qint64 i = 1; i <= steps; ++i) {
        head_ = (head_ + 1) % kPoints;
        v_[static_cast<std::size_t>(head_)] = i == steps ? v : fill;
    }
    bin_ = bin;
}

void History::clear() {
    std::fill(v_.begin(), v_.end(), empty_);
    bin_ = -1;
}

void PeakHold::feed(float db, qint64 now_ms, float dt_s) {
    if (!(db > -120.0f)) db = -120.0f;
    bar = std::max(db, bar - 20.0f * dt_s);
    if (db >= hold) { hold = db; hold_ms = now_ms; }
    else if (now_ms - hold_ms > 1500) hold = std::max(bar, hold - 20.0f * dt_s);
}

// ---- Shared drawing ------------------------------------------------------------
double level_y(double db, double y0, double y1) { return y0 + (y1 - y0) * std::clamp(-db / 48.0, 0.0, 1.0); }

void mountain(QPainter& p, const QRectF& band, int n, const std::function<double(int)>& value, const QColor& c, double opacity) {
    QPolygonF poly;
    poly.reserve(n + 2);
    poly << band.bottomLeft();
    for (int i = 0; i < n; ++i)
        poly << QPointF(band.left() + band.width() * i / (n - 1), level_y(value(i), band.top(), band.bottom()));
    poly << band.bottomRight();
    p.save();
    p.setOpacity(opacity);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawPolygon(poly);
    p.restore();
}

void Stage::paintEvent(QPaintEvent* e) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(e->rect(), Col::ground);
    if (on_paint) on_paint(p, e->rect());
}

void Stage::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || !on_press || !on_press(e->position())) e->ignore();
}

// ---- Slider --------------------------------------------------------------------
Slider::Slider(QWidget* parent, const QRectF& box, double tx, double ty, double tw)
    : QWidget(parent), tx_(tx - box.x()), ty_(ty - box.y()), tw_(tw) {
    setGeometry(box.toRect());
    setFocusPolicy(Qt::StrongFocus);
}

Slider* Slider::inline_row(QWidget* parent, double x, double y, double track_x, double track_w, double value_x) {
    auto* s = new Slider(parent, QRectF(x, y - 16, value_x - x + 4, 32), track_x, y, track_w);
    s->text_ = Text::Inline;
    s->text_y_ = 21;
    s->value_x_ = value_x - x;
    return s;
}

Slider* Slider::stacked(QWidget* parent, double x, double y, double w) {
    auto* s = new Slider(parent, QRectF(x - 8, y - 18, w + 16, 62), x + 2, y + 28, w - 4);
    s->text_ = Text::Stacked;
    s->text_y_ = 18;
    s->value_x_ = w + 8;
    return s;
}

Slider* Slider::bare(QWidget* parent, double x, double y, double w) {
    return new Slider(parent, QRectF(x - 8, y - 16, w + 16, 32), x, y, w);
}

void Slider::set_range(double lo, double hi, double def, double base) {
    lo_ = lo; hi_ = hi; def_ = def; base_ = base;
    value_ = std::clamp(def, lo, hi);
    refresh_tip();
}

void Slider::set_label(const QString& label, const QString& tip) {
    label_ = label;
    tip_ = tip.isEmpty() ? label : tip;
    setAccessibleName(tip_);
    refresh_tip();
    update();
}

QString Slider::value_text() const {
    const QString n = signed_ ? num_signed(value_) : num(value_);
    return show_unit_ ? n + QLatin1Char(' ') + unit_ : n;
}

void Slider::refresh_tip() {
    setToolTip(tip_ + QStringLiteral("  ") + (signed_ ? num_signed(value_) : num(value_)) + QLatin1Char(' ') + unit_);
}

void Slider::set_value(double v, bool notify) {
    v = std::clamp(std::round(v * 10.0) / 10.0, lo_, hi_);
    if (std::abs(v - value_) < 1e-9) return;
    value_ = v;
    refresh_tip();
    update();
    if (notify) emit valueChanged(value_);
}

bool Slider::on_track(QPointF p) const {
    return std::abs(p.y() - ty_) <= 16 && p.x() >= tx_ - 8 && p.x() <= tx_ + tw_ + 8;
}

void Slider::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const bool on = isEnabled();
    if (text_ != Text::None) {
        flow::text(p, text_ == Text::Stacked ? 8 : 0, text_y_, label_, 14, on ? Col::ink : Col::sub, 600);
        flow::text(p, value_x_, text_y_, value_text(), 15, alert_ ? Col::stop : on ? Col::ink : Col::sub, 700, Align::Right);
    }
    p.setOpacity(on ? 1.0 : 0.45);
    const QColor ink = alert_ ? Col::stop : Col::ink;
    p.setPen(QPen(Col::rule, 4, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(tx_, ty_), QPointF(tx_ + tw_, ty_));
    p.setPen(QPen(Col::sub, 1.5));
    p.drawLine(QPointF(pos(base_), ty_ - 9), QPointF(pos(base_), ty_ + 9));
    p.setPen(QPen(ink, 4, Qt::SolidLine, Qt::FlatCap));
    p.drawLine(QPointF(pos(base_), ty_), QPointF(pos(value_), ty_));
    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    const QRectF h(pos(value_) - 7, ty_ - 12, 14, 24);
    p.drawRoundedRect(h, 3, 3);
    if (hasFocus() && kb_focus_) focus_ring(p, h.adjusted(-3, -3, 3, 3), 5);
}

void Slider::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || !on_track(e->position())) { e->ignore(); return; }
    kb_focus_ = false;
    // Only the handle can be dragged. A click beside it moves one dB, so a stray
    // click can never throw the level across the range while on air.
    if (std::abs(e->position().x() - pos(value_)) <= 12) {
        dragging_ = true;
        drag_x_ = e->position().x();
        drag_v_ = value_;
    } else {
        set_value(value_ + (e->position().x() > pos(value_) ? 1.0 : -1.0), true);
        emit released();
    }
    update();
}

void Slider::mouseMoveEvent(QMouseEvent* e) {
    if (!dragging_) return;
    const bool fine = e->modifiers() & Qt::ShiftModifier;
    set_value(drag_v_ + (e->position().x() - drag_x_) / tw_ * (hi_ - lo_) * (fine ? 0.2 : 1.0), true);
    if (fine) { drag_x_ = e->position().x(); drag_v_ = value_; }   // Re-anchor: fine mode never jumps.
}

void Slider::mouseReleaseEvent(QMouseEvent*) {
    if (dragging_) { dragging_ = false; emit released(); }
}

void Slider::mouseDoubleClickEvent(QMouseEvent* e) {
    if (!on_track(e->position())) { e->ignore(); return; }
    if (std::abs(e->position().x() - pos(value_)) > 12) { mousePressEvent(e); return; }   // Fast clicks beside the handle.
    set_value(def_, true);
    emit released();
}

void Slider::wheelEvent(QWheelEvent* e) {
    if (!on_track(e->position())) { e->ignore(); return; }
    const double fine = (e->modifiers() & Qt::ShiftModifier) ? 0.2 : 1.0;
    // Some platforms turn Shift + wheel into a horizontal scroll.
    const double d = e->angleDelta().y() != 0 ? e->angleDelta().y() : e->angleDelta().x();
    set_value(value_ + d / 120.0 * 0.5 * fine, true);
    emit released();
    e->accept();
}

void Slider::keyPressEvent(QKeyEvent* e) {
    double v = value_;
    switch (e->key()) {
        case Qt::Key_Up: case Qt::Key_Right: v += 0.5; break;
        case Qt::Key_Down: case Qt::Key_Left: v -= 0.5; break;
        case Qt::Key_PageUp: v += 2.0; break;
        case Qt::Key_PageDown: v -= 2.0; break;
        case Qt::Key_Home: v = lo_; break;
        case Qt::Key_End: v = hi_; break;
        default: QWidget::keyPressEvent(e); return;
    }
    kb_focus_ = true;
    set_value(v, true);
    emit released();
    update();
}

void Slider::focusOutEvent(QFocusEvent* e) { kb_focus_ = false; QWidget::focusOutEvent(e); update(); }
void Slider::changeEvent(QEvent* e) { if (e->type() == QEvent::EnabledChange) { dragging_ = false; update(); } QWidget::changeEvent(e); }

// ---- Segmented -----------------------------------------------------------------
Segmented::Segmented(QWidget* parent, double x, double y, int h, int px) : QWidget(parent), px_(px) {
    setGeometry(static_cast<int>(x), static_cast<int>(y), 10, h);
    setFocusPolicy(Qt::StrongFocus);
}

void Segmented::set_items(const QStringList& names, const QVector<int>& widths) {
    names_ = names;
    widths_ = widths;
    int w = 0;
    for (int i : widths) w += i;
    resize(w, height());
    setAccessibleDescription(names_.value(index_));
    update();
}

void Segmented::move_to(double x, double y) { move(static_cast<int>(x), static_cast<int>(y)); }

void Segmented::set_index(int i, bool notify) {
    i = std::clamp(i, 0, std::max(0, static_cast<int>(names_.size()) - 1));
    if (i == index_) return;
    index_ = i;
    setAccessibleDescription(names_.value(index_));
    update();
    if (notify) emit indexChanged(i);
}

void Segmented::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(Col::face);
    p.drawRoundedRect(QRectF(rect()), 6, 6);
    double x = 0;
    for (int i = 0; i < names_.size(); ++i) {
        const double w = widths_.value(i);
        const bool on = i == index_;
        if (on) {
            p.setPen(Qt::NoPen);
            p.setBrush(Col::ink);
            p.drawRoundedRect(QRectF(x, 0, w, height()), 6, 6);
        }
        flow::text(p, x + w / 2, height() / 2.0 + px_ * 0.36, names_.at(i), px_, on ? Col::ground : Col::sub, on ? 700 : 500, Align::Center);
        x += w;
    }
    if (hasFocus() && kb_focus_) focus_ring(p, QRectF(rect()), 6);
}

void Segmented::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) { e->ignore(); return; }
    kb_focus_ = false;
    double x = 0;
    for (int i = 0; i < widths_.size(); ++i) {
        x += widths_.at(i);
        if (e->position().x() < x) { set_index(i, true); return; }
    }
}

void Segmented::keyPressEvent(QKeyEvent* e) {
    const int d = (e->key() == Qt::Key_Right || e->key() == Qt::Key_Down) ? 1 : (e->key() == Qt::Key_Left || e->key() == Qt::Key_Up) ? -1 : 0;
    if (d == 0) { QWidget::keyPressEvent(e); return; }
    kb_focus_ = true;
    set_index(index_ + d, true);
    update();
}

void Segmented::focusOutEvent(QFocusEvent* e) { kb_focus_ = false; QWidget::focusOutEvent(e); update(); }

// ---- Buttons -------------------------------------------------------------------
Press::Press(QWidget* parent) : QAbstractButton(parent) { setCursor(Qt::PointingHandCursor); }
void Press::focusInEvent(QFocusEvent* e) {
    ring_ = e->reason() == Qt::TabFocusReason || e->reason() == Qt::BacktabFocusReason || e->reason() == Qt::ShortcutFocusReason;
    QAbstractButton::focusInEvent(e);
}
void Press::focusOutEvent(QFocusEvent* e) { ring_ = false; QAbstractButton::focusOutEvent(e); }

// ---- Switch --------------------------------------------------------------------
Switch::Switch(QWidget* parent, double x, double y) : Press(parent) {
    setCheckable(true);
    setGeometry(static_cast<int>(x), static_cast<int>(y) - 14, 10, 28);
}

void Switch::set_texts(const QString& label, const QString& on, const QString& off) {
    setText(label);
    on_ = on;
    off_ = off;
    lw_ = text_width(label, 13, 600);
    resize(static_cast<int>(std::ceil(lw_ + 12 + 44 + std::max(text_width(on, 13, 600), text_width(off, 13, 600)) + 4)), height());
    update();
}

void Switch::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    flow::text(p, 0, 18.5, this->text(), 13, Col::ink, 600);
    const double x = lw_ + 12;
    const QRectF track(x, 4, 36, 20);
    const bool on = isChecked();
    p.setPen(on ? QPen(Qt::NoPen) : QPen(Col::sub, 1.2));
    p.setBrush(on ? Col::ink : Col::face);
    p.drawRoundedRect(on ? track : track.adjusted(0.6, 0.6, -0.6, -0.6), 10, 10);
    p.setPen(Qt::NoPen);
    p.setBrush(on ? Col::ground : Col::sub);
    p.drawEllipse(QPointF(x + (on ? 26 : 10), 14), 6.5, 6.5);
    flow::text(p, x + 44, 18.5, on ? on_ : off_, 13, on ? Col::ink : Col::sub, 600);
    if (ring_) focus_ring(p, track.adjusted(-3, -3, 3, 3), 13);
}

// ---- Choice --------------------------------------------------------------------
Choice::Choice(QWidget* parent, const QString& first, const QString& second)
    : Press(parent), first_(first), second_(second) {
    setCheckable(true);
    setFixedSize(120, 26);
}

void Choice::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(Col::face);
    p.drawRoundedRect(QRectF(rect()), 6, 6);
    const QRectF a(0, 0, 64, 26), b(64, 0, 56, 26);
    p.setBrush(Col::ink);
    p.drawRoundedRect(isChecked() ? a : b, 6, 6);
    flow::text(p, a.center().x(), 17.3, first_, 12, isChecked() ? Col::ground : Col::sub, isChecked() ? 700 : 500, Align::Center);
    flow::text(p, b.center().x(), 17.3, second_, 12, isChecked() ? Col::sub : Col::ground, isChecked() ? 500 : 700, Align::Center);
    if (ring_) focus_ring(p, QRectF(rect()), 6);
}

// ---- Button --------------------------------------------------------------------
Button::Button(QWidget* parent, const QRect& r, int px, bool strong) : Press(parent), px_(px), strong_(strong) {
    setGeometry(r);
}

void Button::set_texts(const QString& label, const QString& sub) {
    if (label == this->text() && sub == sub_) return;
    setText(label);
    sub_ = sub;
    update();
}

void Button::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const bool filled = strong_ || lit_ || isDown();
    QColor bg = filled ? Col::ink : Col::face;
    if (strong_ && (isDown() || lit_)) bg = Col::wave;
    if (underMouse() && !isDown()) bg = filled ? bg : Col::rule;
    p.setOpacity(isEnabled() ? 1.0 : 0.45);
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawRoundedRect(QRectF(rect()), 6, 6);
    const QColor ink = filled ? Col::ground : Col::ink;
    const double base = height() / 2.0 + px_ * 0.36;
    flow::text(p, width() / 2.0, base - (sub_.isEmpty() ? 0 : 9), this->text(), px_, ink, 700, Align::Center);
    flow::text(p, width() / 2.0, base + 12, sub_, 11, filled ? Col::ground : Col::sub, 500, Align::Center);
    if (ring_) focus_ring(p, QRectF(rect()), 6);
}

} // namespace sw::model600::ui::flow
