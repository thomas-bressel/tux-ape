#include "gotekpanel.h"

#include <algorithm>

#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QToolButton>

#include "contrast.h"

namespace {

// The segments of each character, a to g as they are usually lettered:
// a the top, then round clockwise, g the middle.
uint8_t segmentsOf(QChar c)
{
    switch (c.toLatin1()) {
    case '0': return 0x3F;
    case '1': return 0x06;
    case '2': return 0x5B;
    case '3': return 0x4F;
    case '4': return 0x66;
    case '5': return 0x6D;
    case '6': return 0x7D;
    case '7': return 0x07;
    case '8': return 0x7F;
    case '9': return 0x6F;
    case '-': return 0x40;
    case 'd': return 0x5E;
    case 'A': return 0x77;
    default: return 0x00;
    }
}

// The window the digits are seen through, and their light: a red as a
// Gotek's, made light enough to stand out from it by 7 to 1.
const QColor kWindow(18, 12, 12);

}  // namespace

SevenSegments::SevenSegments(QWidget* parent)
    : QWidget(parent)
{
    setAccessibleName(tr("Gotek display"));
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void SevenSegments::setText(const QString& text)
{
    if (text == text_)
        return;
    text_ = text;
    setAccessibleDescription(text);
    update();
}

QSize SevenSegments::sizeHint() const
{
    const int high = std::max(18, fontMetrics().height() * 3 / 2);
    return {high * 3 * 6 / 10 + high / 2, high};
}

void SevenSegments::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), kWindow);
    const QColor lit = readable(QColor(255, 40, 30), kWindow);
    // What is not lit shows faintly, darker by far: the digits read by
    // their light, not by a hue.
    const QColor dark(lit.red() / 6 + kWindow.red(), kWindow.green() + 4, kWindow.blue() + 4);

    const double high = height() * 0.72;
    const double wide = high * 0.5;
    const double thick = high * 0.13;
    const double gap = high * 0.16;
    const double left0 = (width() - 3 * wide - 2 * gap) / 2.0;
    const double top = (height() - high) / 2.0;
    for (int digit = 0; digit < 3; ++digit) {
        const QChar c = digit < text_.size() ? text_[digit] : QChar(' ');
        const uint8_t on = segmentsOf(c);
        const double x = left0 + digit * (wide + gap);
        // Each segment a long hexagon, a little short of the corners.
        auto horizontal = [&](double y) {
            QPainterPath path;
            path.moveTo(x + thick * 0.6, y);
            path.lineTo(x + thick, y - thick / 2);
            path.lineTo(x + wide - thick, y - thick / 2);
            path.lineTo(x + wide - thick * 0.6, y);
            path.lineTo(x + wide - thick, y + thick / 2);
            path.lineTo(x + thick, y + thick / 2);
            path.closeSubpath();
            return path;
        };
        auto vertical = [&](double xx, double y0, double y1) {
            QPainterPath path;
            path.moveTo(xx, y0 + thick * 0.6);
            path.lineTo(xx + thick / 2, y0 + thick);
            path.lineTo(xx + thick / 2, y1 - thick);
            path.lineTo(xx, y1 - thick * 0.6);
            path.lineTo(xx - thick / 2, y1 - thick);
            path.lineTo(xx - thick / 2, y0 + thick);
            path.closeSubpath();
            return path;
        };
        const double middle = top + high / 2;
        const QPainterPath segments[7] = {
            horizontal(top + thick / 2),
            vertical(x + wide - thick / 2, top + thick / 2, middle),
            vertical(x + wide - thick / 2, middle, top + high - thick / 2),
            horizontal(top + high - thick / 2),
            vertical(x + thick / 2, middle, top + high - thick / 2),
            vertical(x + thick / 2, top + thick / 2, middle),
            horizontal(middle),
        };
        for (int s = 0; s < 7; ++s)
            painter.fillPath(segments[s], (on >> s & 1) ? lit : dark);
    }
}

GotekPanel::GotekPanel(QWidget* parent)
    : QWidget(parent)
{
    display_ = new SevenSegments(this);
    auto button = [this](const QString& text, const QString& tip, int buttons) {
        auto* b = new QToolButton(this);
        b->setText(text);
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::TabFocus);
        connect(b, &QToolButton::clicked, this, [this, buttons] { emit pressed(buttons); });
        return b;
    };
    left_ = button(QStringLiteral("◀"), tr("Gotek: the left button (the image before)"), 1);
    right_ = button(QStringLiteral("▶"), tr("Gotek: the right button (the next image)"), 2);
    both_ = button(QStringLiteral("◀▶"), tr("Gotek: both buttons at once (slot 0)"), 3);
    left_->setObjectName("bGotekLeft");
    right_->setObjectName("bGotekRight");
    both_->setObjectName("bGotekBoth");
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(2);
    row->addWidget(left_);
    row->addWidget(display_);
    row->addWidget(right_);
    row->addWidget(both_);
}

void GotekPanel::setState(const QString& digits, const QString& description)
{
    display_->setText(digits);
    display_->setToolTip(description);
    display_->setAccessibleDescription(digits + QStringLiteral(", ") + description);
}

QString GotekPanel::digits() const
{
    return display_->text();
}
