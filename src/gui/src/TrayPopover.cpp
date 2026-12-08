/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#include "TrayPopover.h"

#include "Action.h"
#include "ActionDialog.h"
#include "Hotkey.h"
#include "HotkeyDialog.h"
#include "KeyboardSettingsDialog.h"
#include "LogWindow.h"
#include "MainWindow.h"
#include "PeerLink.h"
#include "PhoneServer.h"
#include "ServerConfigDialog.h"
#include "TabBridge.h"
#include "ui_MainWindow.h"
#if defined(Q_OS_MAC)
#include "MacInputDevice.h"
#endif

#include <QAbstractButton>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGuiApplication>
#include <QIntValidator>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QVariantAnimation>
#include <QFontDatabase>
#include <QGraphicsOpacityEffect>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QPropertyAnimation>

#include <cmath>

namespace {

#if defined(Q_OS_WIN)
constexpr bool kFluent = true;     // Windows 11 look: square-ish corners, plain icons
#else
constexpr bool kFluent = false;
#endif
constexpr int kMotionMs = 380;   // sub page slide, like the mockup

const QColor kGreen = kFluent ? QColor(0x0f, 0x7b, 0x0f) : QColor(0x30, 0xc7, 0x59);
const QColor kOrange(0xff, 0x9f, 0x0a);

// ---- one line-icon set, drawn on a 24x24 grid (no Qt Svg dependency) ----
enum class Ic { Laptop, Desktop, Tablet, Phone, Clip, Game, Kb, Swap, Sliders, Screens, Cmd, Link, Doc,
                Gear, More, Mouse, FKey, Back, Plus, Home, Power };

#if defined(Q_OS_MAC)
constexpr Ic kThisIcon = Ic::Laptop, kOtherIcon = Ic::Desktop;
#else
constexpr Ic kThisIcon = Ic::Desktop, kOtherIcon = Ic::Laptop;
#endif

void drawIcon(QPainter& p, Ic ic, const QRectF& r, const QColor& c)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(r.topLeft());
    p.scale(r.width() / 24.0, r.height() / 24.0);
    p.setPen(QPen(c, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    const auto rr = [&p](qreal x, qreal y, qreal w, qreal h, qreal rad) { p.drawRoundedRect(QRectF(x, y, w, h), rad, rad); };
    const auto ln = [&p](qreal x1, qreal y1, qreal x2, qreal y2) { p.drawLine(QPointF(x1, y1), QPointF(x2, y2)); };
    const auto circle = [&p](qreal x, qreal y, qreal rad) { p.drawEllipse(QPointF(x, y), rad, rad); };
    const auto dot = [&p, &c](qreal x, qreal y, qreal rad = 1.1) {
        p.save();
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawEllipse(QPointF(x, y), rad, rad);
        p.restore();
    };
    const auto poly = [&p](std::initializer_list<QPointF> points) { p.drawPolyline(QPolygonF(points)); };
    switch (ic) {
    case Ic::Laptop: rr(4, 5, 16, 11, 1.5); ln(2, 19, 22, 19); break;
    case Ic::Desktop: rr(3, 4, 18, 12, 1.5); ln(9, 20, 15, 20); ln(12, 16, 12, 20); break;
    case Ic::Tablet: rr(4, 3, 16, 18, 2); ln(11, 18, 13, 18); break;
    case Ic::Phone: rr(7, 2.5, 10, 19, 2); ln(11, 18.5, 13, 18.5); break;
    case Ic::Clip: rr(6, 4.5, 12, 16.5, 2); rr(9.5, 3, 5, 3, 1); break;
    case Ic::Game: rr(3, 8, 18, 9, 4.5); ln(8, 11, 8, 14); ln(6.5, 12.5, 9.5, 12.5); dot(15.5, 11.5); dot(17.2, 13.5); break;
    case Ic::Kb: rr(2.5, 6, 19, 12, 2); dot(6.5, 10); dot(10, 10); dot(13.5, 10); dot(17, 10); ln(7.5, 14, 16.5, 14); break;
    case Ic::Swap: poly({{4, 8}, {19, 8}, {15.5, 4.5}}); poly({{20, 16}, {5, 16}, {8.5, 19.5}}); break;
    case Ic::Sliders: ln(4, 7, 13, 7); ln(17, 7, 20, 7); ln(4, 17, 7, 17); ln(11, 17, 20, 17); circle(15, 7, 2); circle(9, 17, 2); break;
    case Ic::Screens: rr(2.5, 5, 9, 7.5, 1); rr(12.5, 5, 9, 7.5, 1); ln(5, 16.5, 9, 16.5); ln(15, 16.5, 19, 16.5); break;
    case Ic::Cmd: rr(9, 9, 6, 6, 0.5); circle(6.5, 6.5, 2.5); circle(17.5, 6.5, 2.5); circle(6.5, 17.5, 2.5); circle(17.5, 17.5, 2.5); break;
    case Ic::Link:
        p.translate(12, 12);
        p.rotate(-45);
        rr(-9, -3.2, 10, 6.4, 3.2);
        rr(-1, -3.2, 10, 6.4, 3.2);
        break;
    case Ic::Doc: p.drawPolygon(QPolygonF({{7, 3}, {14, 3}, {18, 7}, {18, 21}, {7, 21}})); ln(10, 12, 15, 12); ln(10, 16, 15, 16); break;
    case Ic::Gear:
        circle(12, 12, 3.2);
        for (int i = 0; i < 8; ++i) {
            const double a = i * 3.14159265358979 / 4;
            ln(12 + 6 * std::cos(a), 12 + 6 * std::sin(a), 12 + 8.8 * std::cos(a), 12 + 8.8 * std::sin(a));
        }
        break;
    case Ic::More: dot(6, 12, 1.5); dot(12, 12, 1.5); dot(18, 12, 1.5); break;
    case Ic::Mouse: rr(7, 3, 10, 18, 5); ln(12, 7, 12, 10); break;
    case Ic::FKey: rr(4, 4, 16, 16, 3); poly({{10, 16}, {10, 8}, {15, 8}}); ln(10, 12, 14, 12); break;
    case Ic::Back: poly({{14.5, 5.5}, {8, 12}, {14.5, 18.5}}); break;
    case Ic::Plus: ln(12, 5, 12, 19); ln(5, 12, 19, 12); break;
    case Ic::Home: poly({{3, 11}, {12, 4}, {21, 11}}); poly({{5.5, 9.5}, {5.5, 20}, {18.5, 20}, {18.5, 9.5}}); break;
    case Ic::Power: ln(12, 3, 12, 11); p.drawArc(QRectF(4, 5, 16, 16), 125 * 16, 290 * 16); break;
    }
    p.restore();
}

QColor secondaryColor(const QPalette& palette)
{
    return palette.color(QPalette::PlaceholderText);
}

QFont smallFont(const QFont& base)
{
    QFont f = base;
    f.setPointSizeF(base.pointSizeF() * 0.85);
    return f;
}

// ---- painted controls ----
// eases a 0..1 value (hover, press) and repaints the owner on every step
class Ease : public QVariantAnimation
{
public:
    Ease(QWidget* owner, int ms) : QVariantAnimation(owner)
    {
        setDuration(ms);
        setEasingCurve(QEasingCurve::OutCubic);
        connect(this, &QVariantAnimation::valueChanged, owner, [owner]() { owner->update(); });
    }
    void to(qreal target)
    {
        const qreal from = now();
        stop();
        setStartValue(from);
        setEndValue(target);
        start();
    }
    qreal now() const { return currentValue().isValid() ? currentValue().toReal() : 0.0; }
};

class ToggleSwitch : public QAbstractButton
{
public:
    ToggleSwitch(bool on, QWidget* parent) : QAbstractButton(parent)
    {
        setCheckable(true);
        setChecked(on);
        m_Pos = on ? 1.0 : 0.0;
        setCursor(Qt::PointingHandCursor);
        m_Anim.setDuration(150);
        connect(&m_Anim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            m_Pos = v.toReal();
            update();
        });
        connect(this, &QAbstractButton::toggled, this, [this](bool checked) {
            m_Anim.stop();
            m_Anim.setStartValue(m_Pos);
            m_Anim.setEndValue(checked ? 1.0 : 0.0);
            m_Anim.start();
        });
    }
    // flips back without the toggled() handlers when a change was refused
    void revert()
    {
        QSignalBlocker block(this);
        setChecked(!isChecked());
        m_Pos = isChecked() ? 1.0 : 0.0;
        update();
    }
    QSize sizeHint() const override { return kFluent ? QSize(40, 20) : QSize(38, 22); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (!isEnabled()) {
            p.setOpacity(0.4);
        }
        const QRectF track = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        const qreal radius = track.height() / 2;
        const QColor accent = palette().color(QPalette::Highlight);
        const QColor text = palette().color(QPalette::WindowText);
        const bool on = m_Pos > 0.5;
        if (kFluent) {
            p.setPen(on ? Qt::NoPen : QPen(text, 1));
            p.setBrush(on ? accent : Qt::transparent);
            p.drawRoundedRect(track, radius, radius);
            const qreal knob = 12;
            const qreal x = track.left() + 4 + m_Pos * (track.width() - 8 - knob);
            p.setPen(Qt::NoPen);
            p.setBrush(on ? QColor(Qt::white) : text);
            p.drawEllipse(QRectF(x, track.center().y() - knob / 2, knob, knob));
        } else {
            QColor off = text;
            off.setAlphaF(0.18);
            p.setPen(Qt::NoPen);
            p.setBrush(on ? accent : off);
            p.drawRoundedRect(track, radius, radius);
            const qreal knob = track.height() - 4;
            const qreal x = track.left() + 2 + m_Pos * (track.width() - 4 - knob);
            p.setBrush(Qt::white);
            p.setPen(QPen(QColor(0, 0, 0, 40), 0.5));
            p.drawEllipse(QRectF(x, track.top() + 2, knob, knob));
        }
    }

private:
    QVariantAnimation m_Anim;
    qreal m_Pos = 0;
};

// A list row: optional icon, title, value on the right, chevron. `danger` = centred red text.
class RowButton : public QAbstractButton
{
public:
    RowButton(Ic icon, QColor iconColor, bool hasIcon, const QString& text, const QString& value, QWidget* parent) :
        QAbstractButton(parent), m_Icon(icon), m_IconColor(iconColor), m_HasIcon(hasIcon), m_Value(value)
    {
        setText(text);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
    }
    bool danger = false;
    bool chevron = true;
    QSize sizeHint() const override { return QSize(200, 40); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (underMouse() || isDown()) {
            QColor hover = palette().color(QPalette::WindowText);
            hover.setAlphaF(isDown() ? 0.10 : 0.05);
            p.fillRect(rect(), hover);
        }
        const QColor text = palette().color(QPalette::WindowText);
        if (danger) {
            p.setPen(QColor(0xff, 0x3b, 0x30));
            p.drawText(rect(), Qt::AlignCenter, this->text());
            return;
        }
        int x = 12;
        if (m_HasIcon) {
            const QRectF box(x, (height() - 24) / 2.0, 24, 24);
            if (kFluent) {
                drawIcon(p, m_Icon, box.adjusted(2, 2, -2, -2), text);
            } else {
                p.setPen(Qt::NoPen);
                p.setBrush(m_IconColor);
                p.drawRoundedRect(box, 6, 6);
                drawIcon(p, m_Icon, box.adjusted(4, 4, -4, -4), Qt::white);
            }
            x += 34;
        }
        const int right = width() - (chevron ? 26 : 12);
        if (chevron) {
            QColor c = secondaryColor(palette());
            p.setPen(QPen(c, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const qreal cx = width() - 15, cy = height() / 2.0;
            p.drawPolyline(QPolygonF({{cx - 3, cy - 5}, {cx + 2, cy}, {cx - 3, cy + 5}}));
        }
        int valueWidth = 0;
        if (!m_Value.isEmpty()) {
            p.setPen(secondaryColor(palette()));
            valueWidth = fontMetrics().horizontalAdvance(m_Value) + 8;
            p.drawText(QRect(right - valueWidth, 0, valueWidth, height()), Qt::AlignRight | Qt::AlignVCenter, m_Value);
        }
        p.setPen(text);
        p.drawText(QRect(x, 0, right - valueWidth - x, height()), Qt::AlignLeft | Qt::AlignVCenter,
                   fontMetrics().elidedText(this->text(), Qt::ElideRight, right - valueWidth - x));
    }

private:
    Ic m_Icon;
    QColor m_IconColor;
    bool m_HasIcon;
    QString m_Value;
};

// A device on the home page. kb = its keyboard is in use, here = the mouse is on it,
// wait = not connected (dashed outline).
class DeviceCard : public QAbstractButton
{
public:
    DeviceCard(Ic icon, const QString& name, const QString& sub, bool compact, QWidget* parent) :
        QAbstractButton(parent), m_Icon(icon), m_Sub(sub), m_Compact(compact)
    {
        setText(name);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFixedHeight((compact ? 96 : 112) + kRoom);
        connect(this, &QAbstractButton::pressed, this, [this]() { m_Press.to(1); });
        connect(this, &QAbstractButton::released, this, [this]() { m_Press.to(0); });
    }
    bool kb = false;
    bool here = false;
    bool wait = false;

protected:
    bool event(QEvent* e) override
    {
        if (e->type() == QEvent::HoverEnter || e->type() == QEvent::HoverLeave) {
            m_Hover.to(e->type() == QEvent::HoverEnter && !wait ? 1 : 0);
        }
        return QAbstractButton::event(e);
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const qreal radius = kFluent ? 6 : 12;
        // hover lifts the card 2 px with a soft shadow, a press shrinks it a little
        const qreal hover = m_Hover.now();
        const qreal scale = 1 - 0.03 * m_Press.now();
        const QRectF base = QRectF(rect()).adjusted(1.5, kRoom - 1.5, -1.5, -1.5);
        p.translate(base.center());
        p.scale(scale, scale);
        p.translate(-base.center() + QPointF(0, -2 * hover));
        for (int i = 1; i <= 3 && hover > 0; ++i) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, static_cast<int>(10 * hover)));
            p.drawRoundedRect(base.adjusted(-i, -i + 4, i, i + 2), radius + i, radius + i);
        }
        const QRectF box = base;
        const QColor accent = palette().color(QPalette::Highlight);
        const QColor text = palette().color(QPalette::WindowText);
        if (wait) {
            QColor line = text;
            line.setAlphaF(0.3);
            p.setPen(QPen(line, 1.2, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
        } else {
            p.setPen(here ? QPen(accent, 2) : QPen(palette().color(QPalette::Midlight), 1));
            QColor fill = palette().color(QPalette::Base);
            if (underMouse()) {
                fill = fill.darker(isDown() ? 108 : 103);
            }
            p.setBrush(fill);
        }
        p.drawRoundedRect(box, radius, radius);

        p.translate(0, kRoom);
        const int iconSize = m_Compact ? 28 : 34;
        QColor iconColor = text;
        if (wait) {
            iconColor.setAlphaF(0.35);
        }
        drawIcon(p, m_Icon, QRectF((width() - iconSize) / 2.0, m_Compact ? 12 : 16, iconSize, iconSize), iconColor);
        if (kb) {
            drawIcon(p, Ic::Kb, QRectF(9, 8, 16, 16), accent);
        }
        QFont bold = font();
        bold.setBold(true);
        p.setFont(bold);
        p.setPen(text);
        const int nameTop = (m_Compact ? 12 : 16) + iconSize + 6;
        p.drawText(QRect(6, nameTop, width() - 12, 18), Qt::AlignCenter,
                   QFontMetrics(bold).elidedText(this->text(), Qt::ElideRight, width() - 12));
        p.setFont(smallFont(font()));
        p.setPen(secondaryColor(palette()));
        p.drawText(QRect(6, nameTop + 18, width() - 12, 16), Qt::AlignCenter,
                   QFontMetrics(smallFont(font())).elidedText(m_Sub, Qt::ElideRight, width() - 12));
    }

private:
    static constexpr int kRoom = 4;   // headroom for the hover lift
    Ic m_Icon;
    QString m_Sub;
    bool m_Compact;
    Ease m_Hover{this, 200};
    Ease m_Press{this, 120};
};

// Round toggle with a caption under it (home page quick settings)
class QuickButton : public QAbstractButton
{
public:
    QuickButton(Ic icon, const QString& label, bool on, QWidget* parent) : QAbstractButton(parent), m_Icon(icon)
    {
        setText(label);
        setCheckable(true);
        setChecked(on);
        setCursor(Qt::PointingHandCursor);
        setFixedSize(68, 62);
        connect(this, &QAbstractButton::pressed, this, [this]() { m_Press.to(1); });
        connect(this, &QAbstractButton::released, this, [this]() { m_Press.to(0); });
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (!isEnabled()) {
            p.setOpacity(0.4);
        }
        const qreal d = 40 * (1 - 0.08 * m_Press.now());
        const QRectF circle((width() - d) / 2.0, (40 - d) / 2.0, d, d);
        QColor off = palette().color(QPalette::WindowText);
        off.setAlphaF(isDown() ? 0.2 : 0.12);
        p.setPen(Qt::NoPen);
        p.setBrush(isChecked() ? palette().color(QPalette::Highlight) : off);
        p.drawEllipse(circle);
        drawIcon(p, m_Icon, circle.adjusted(d * 0.275, d * 0.275, -d * 0.275, -d * 0.275),
                 isChecked() ? QColor(Qt::white) : palette().color(QPalette::WindowText));
        p.setFont(smallFont(font()));
        p.setPen(secondaryColor(palette()));
        p.drawText(QRect(0, 42, width(), 20), Qt::AlignHCenter | Qt::AlignTop, text());
    }

private:
    Ic m_Icon;
    Ease m_Press{this, 150};
};

// The round button between two device cards: turns half a circle, then runs the swap
class SwapButton : public QAbstractButton
{
public:
    explicit SwapButton(QWidget* parent = nullptr) : QAbstractButton(parent)
    {
        setFixedSize(32, 32);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        m_Turn.setEasingCurve(QEasingCurve::OutBack);
    }
    Ease m_Turn{this, 500};

protected:
    bool event(QEvent* e) override
    {
        if (e->type() == QEvent::HoverEnter || e->type() == QEvent::HoverLeave) {
            m_Hover.to(e->type() == QEvent::HoverEnter ? 1 : 0);
        }
        return QAbstractButton::event(e);
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (!isEnabled()) {
            p.setOpacity(0.4);
        }
        const QColor accent = palette().color(QPalette::Highlight);
        QColor rest = palette().color(QPalette::WindowText);
        rest.setAlphaF(0.12);
        const qreal hover = m_Hover.now();
        QColor fill;
        fill.setRgbF(rest.redF() + (accent.redF() - rest.redF()) * hover,
                     rest.greenF() + (accent.greenF() - rest.greenF()) * hover,
                     rest.blueF() + (accent.blueF() - rest.blueF()) * hover,
                     rest.alphaF() + (1 - rest.alphaF()) * hover);
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawEllipse(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
        p.translate(width() / 2.0, height() / 2.0);
        p.rotate(180 * m_Turn.now());
        drawIcon(p, Ic::Swap, QRectF(-9, -9, 18, 18), hover > 0.5 ? QColor(Qt::white) : palette().color(QPalette::WindowText));
    }

private:
    Ease m_Hover{this, 200};
};

// A row of the left menu: icon (in a coloured square on macOS), label; checked = the open section
class NavItem : public QAbstractButton
{
public:
    NavItem(Ic icon, QColor color, const QString& text, QWidget* parent = nullptr) :
        QAbstractButton(parent), m_Icon(icon), m_Color(color)
    {
        setText(text);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        setFixedHeight(32);
    }
    QSize sizeHint() const override { return QSize(200, 32); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor accent = palette().color(QPalette::Highlight);
        QColor text = palette().color(QPalette::WindowText);
        const QRectF box = QRectF(rect()).adjusted(0, 1, 0, -1);
        if (isChecked()) {
            if (kFluent) {
                QColor fill = text;
                fill.setAlphaF(0.07);
                p.setPen(Qt::NoPen);
                p.setBrush(fill);
                p.drawRoundedRect(box, 4, 4);
                p.setBrush(accent);
                p.drawRoundedRect(QRectF(box.left(), box.center().y() - 8, 3, 16), 1.5, 1.5);
            } else {
                p.setPen(Qt::NoPen);
                p.setBrush(accent);
                p.drawRoundedRect(box, 7, 7);
                text = Qt::white;
            }
        } else if (underMouse()) {
            QColor hover = text;
            hover.setAlphaF(0.05);
            p.setPen(Qt::NoPen);
            p.setBrush(hover);
            p.drawRoundedRect(box, kFluent ? 4 : 7, 7);
        }
        const QRectF icon(10, (height() - 22) / 2.0, 22, 22);
        if (kFluent) {
            drawIcon(p, m_Icon, icon.adjusted(2, 2, -2, -2), m_Color == QColor(0xff, 0x3b, 0x30) ? m_Color : text);
        } else {
            p.setPen(Qt::NoPen);
            p.setBrush(m_Color);
            p.drawRoundedRect(icon, 6, 6);
            drawIcon(p, m_Icon, icon.adjusted(4, 4, -4, -4), Qt::white);
        }
        p.setPen(text);
        p.drawText(QRect(42, 0, width() - 48, height()), Qt::AlignLeft | Qt::AlignVCenter,
                   fontMetrics().elidedText(this->text(), Qt::ElideRight, width() - 48));
    }

private:
    Ic m_Icon;
    QColor m_Color;
};

// The screen layout grid: drag a screen onto another cell to move it there (onto an occupied cell
// swaps the two). Mouse handling is done by hand so it works the same on every platform.
class LayoutGrid : public QWidget
{
public:
    struct Cell { QString name; Ic icon = Ic::Desktop; bool me = false; };
    LayoutGrid(int columns, int rows, QWidget* parent = nullptr) :
        QWidget(parent), m_Columns(columns), m_Rows(rows), m_Cells(columns * rows)
    {
        setMouseTracking(true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFixedHeight(rows * 66 + 2 * kPad);
    }
    void set(int index, const Cell& cell) { m_Cells[index] = cell; }
    std::function<void(int from, int to)> moved;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor text = palette().color(QPalette::WindowText);
        const QColor accent = palette().color(QPalette::Highlight);
        QColor back = text;
        back.setAlphaF(0.05);
        p.setPen(Qt::NoPen);
        p.setBrush(back);
        p.drawRoundedRect(QRectF(rect()), kFluent ? 6 : 12, kFluent ? 6 : 12);
        const int over = m_Drag >= 0 ? cellAt(m_Pos) : -1;
        for (int i = 0; i < m_Cells.size(); ++i) {
            const QRectF r = cellRect(i);
            if (m_Cells[i].name.isEmpty() || i == m_Drag) {
                QColor line = text;
                line.setAlphaF(0.15);
                p.setPen(QPen(i == over ? accent : line, 1.2, Qt::DashLine));
                QColor fill = accent;
                fill.setAlphaF(i == over ? 0.12 : 0.0);
                p.setBrush(fill);
                p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
                continue;
            }
            paintScreen(p, r, m_Cells[i], i == over);
        }
        if (m_Drag >= 0) {
            p.setOpacity(0.85);
            const QRectF r = cellRect(m_Drag).translated(m_Pos - m_Grab);
            paintScreen(p, r, m_Cells[m_Drag], false);
        }
    }
    void mousePressEvent(QMouseEvent* e) override
    {
        const int i = cellAt(e->pos());
        if (i >= 0 && !m_Cells[i].name.isEmpty()) {
            m_Drag = i;
            m_Grab = e->pos();
            m_Pos = e->pos();
            setCursor(Qt::ClosedHandCursor);
        }
    }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        m_Pos = e->pos();
        if (m_Drag < 0) {
            const int i = cellAt(e->pos());
            setCursor(i >= 0 && !m_Cells[i].name.isEmpty() ? Qt::OpenHandCursor : Qt::ArrowCursor);
        }
        update();
    }
    void mouseReleaseEvent(QMouseEvent* e) override
    {
        const int from = m_Drag;
        const int to = cellAt(e->pos());
        m_Drag = -1;
        setCursor(Qt::ArrowCursor);
        update();
        if (from >= 0 && to >= 0 && to != from && moved) {
            std::swap(m_Cells[from], m_Cells[to]);
            moved(from, to);
        }
    }

private:
    static constexpr int kPad = 10, kGap = 6;
    QRectF cellRect(int i) const
    {
        const qreal w = (width() - 2.0 * kPad - (m_Columns - 1) * kGap) / m_Columns;
        const qreal h = (height() - 2.0 * kPad - (m_Rows - 1) * kGap) / m_Rows;
        return QRectF(kPad + (i % m_Columns) * (w + kGap), kPad + (i / m_Columns) * (h + kGap), w, h);
    }
    int cellAt(const QPoint& pos) const
    {
        for (int i = 0; i < m_Cells.size(); ++i) {
            if (cellRect(i).contains(pos)) return i;
        }
        return -1;
    }
    void paintScreen(QPainter& p, const QRectF& r, const Cell& c, bool over) const
    {
        const QColor accent = palette().color(QPalette::Highlight);
        p.setPen(c.me || over ? QPen(accent, 2) : QPen(palette().color(QPalette::Midlight), 1));
        p.setBrush(palette().color(QPalette::Base));
        p.drawRoundedRect(r.adjusted(1, 1, -1, -1), 6, 6);
        drawIcon(p, c.icon, QRectF(r.center().x() - 10, r.top() + 9, 20, 20), palette().color(QPalette::WindowText));
        p.setPen(palette().color(QPalette::WindowText));
        QFont f = smallFont(font());
        p.setFont(f);
        p.drawText(r.adjusted(4, 30, -4, -4), Qt::AlignHCenter | Qt::AlignTop,
                   QFontMetrics(f).elidedText(c.name, Qt::ElideMiddle, static_cast<int>(r.width()) - 8));
    }
    int m_Columns, m_Rows;
    QVector<Cell> m_Cells;
    int m_Drag = -1;
    QPoint m_Grab, m_Pos;
};

// ---- small layout helpers ----
QLabel* secondary(const QString& text, QWidget* parent = nullptr)
{
    auto* label = new QLabel(text, parent);
    label->setProperty("secondary", true);
    label->setWordWrap(true);
    return label;
}

void addSection(QVBoxLayout* page, const QString& text)
{
    auto* label = secondary(text);
    QFont f = label->font();
    f.setBold(true);
    label->setFont(f);
    label->setContentsMargins(4, 10, 4, 0);
    page->addWidget(label);
}

QFrame* addCard(QVBoxLayout* page)
{
    auto* card = new QFrame;
    card->setProperty("card", true);
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    page->addWidget(card);
    return card;
}

void addToCard(QFrame* card, QWidget* row)
{
    auto* layout = static_cast<QVBoxLayout*>(card->layout());
    if (layout->count() > 0) {
        auto* holder = new QWidget;
        auto* h = new QHBoxLayout(holder);
        h->setContentsMargins(12, 0, 0, 0);
        auto* line = new QFrame;
        line->setFixedHeight(1);
        line->setStyleSheet(QStringLiteral("background: palette(midlight);"));
        h->addWidget(line);
        layout->addWidget(holder);
    }
    layout->addWidget(row);
}

// title (+ optional gray line under it) on the left, a control on the right
QWidget* makeRow(const QString& title, const QString& sub, QWidget* control)
{
    auto* row = new QWidget;
    row->setMinimumHeight(40);
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(12, 7, 12, 7);
    h->setSpacing(10);
    auto* text = new QVBoxLayout;
    text->setSpacing(1);
    auto* titleLabel = new QLabel(title);
    titleLabel->setWordWrap(true);
    text->addWidget(titleLabel);
    if (!sub.isEmpty()) {
        text->addWidget(secondary(sub));
    }
    h->addLayout(text, 1);
    if (control != nullptr) {
        h->addWidget(control, 0, Qt::AlignVCenter);
    }
    return row;
}

ToggleSwitch* makeSwitch(bool on, const std::function<void(bool, ToggleSwitch*)>& changed)
{
    auto* sw = new ToggleSwitch(on, nullptr);
    QObject::connect(sw, &QAbstractButton::toggled, sw, [sw, changed](bool checked) { changed(checked, sw); });
    return sw;
}

// Text field that commits on Enter or focus loss. A validator (numbers) blocks bad input; `commit`
// returns false to refuse a value, which puts the last good text back.
QLineEdit* makeField(const QString& text, int width, const std::function<bool(const QString&)>& commit,
                     QValidator* validator = nullptr)
{
    auto* field = new QLineEdit(text);
    if (width > 0) {
        field->setFixedWidth(width);
    }
    // checked on commit, not set on the field: Qt sends no editingFinished for text a validator
    // rejects, so an out-of-range number would stay on screen without being saved or put back
    if (validator != nullptr) {
        validator->setParent(field);
    }
    field->setProperty("lastGood", text);
    QObject::connect(field, &QLineEdit::editingFinished, field, [field, commit, validator]() {
        QString value = field->text().trimmed();
        if (value == field->property("lastGood").toString()) {
            return;
        }
        int pos = 0;
        if ((validator == nullptr || validator->validate(value, pos) == QValidator::Acceptable) && commit(value)) {
            field->setProperty("lastGood", value);
        } else {
            field->setText(field->property("lastGood").toString());
        }
    });
    return field;
}

QLineEdit* makeNumberField(int value, int min, int max, int width, const std::function<void(int)>& commit)
{
    return makeField(QString::number(value), width, [commit](const QString& text) {
        commit(text.toInt());
        return true;
    }, new QIntValidator(min, max));
}

QWidget* withUnit(QWidget* control, const QString& unit)
{
    auto* box = new QWidget;
    auto* h = new QHBoxLayout(box);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(4);
    h->addWidget(control);
    h->addWidget(secondary(unit));
    return box;
}

QWidget* pair(QWidget* a, QWidget* b)
{
    auto* box = new QWidget;
    auto* h = new QHBoxLayout(box);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(8);
    h->addWidget(a);
    h->addWidget(b);
    return box;
}

QFrame* makeSegmented(const QStringList& labels, int current, const std::function<void(int)>& chosen)
{
    auto* frame = new QFrame;
    frame->setProperty("seg", true);
    auto* h = new QHBoxLayout(frame);
    h->setContentsMargins(2, 2, 2, 2);
    h->setSpacing(2);
    auto* group = new QButtonGroup(frame);
    auto last = std::make_shared<int>(current);   // going back to the first choice must count too
    for (int i = 0; i < labels.size(); ++i) {
        auto* button = new QPushButton(labels[i]);
        button->setCheckable(true);
        button->setChecked(i == current);
        button->setCursor(Qt::PointingHandCursor);
        group->addButton(button);
        h->addWidget(button);
        QObject::connect(button, &QPushButton::clicked, frame, [chosen, last, i]() {
            if (i != *last) {
                *last = i;
                chosen(i);
            }
        });
    }
    return frame;
}

QString firstAddress(const QString& addressesHtml)
{
    const int bold = addressesHtml.indexOf(QLatin1String("<b>"));
    return bold >= 0 ? addressesHtml.mid(bold + 3).section(QLatin1String("</b>"), 0, 0)
                     : addressesHtml.section(QLatin1String(", "), 0, 0);
}

} // namespace

TrayPopover::TrayPopover(MainWindow& mainWindow) :
    QWidget(nullptr, Qt::Window),
    m_Main(mainWindow)
{
    setWindowTitle(QStringLiteral("InputLeafPlus"));
    setWindowIcon(mainWindow.windowIcon());
    setMinimumSize(760, 500);
    resize(900, 640);
    setStyleSheet(QStringLiteral(
        "QScrollArea, QScrollArea > QWidget > QWidget#page { background: transparent; }"
        "QFrame[seg=\"true\"] { background: palette(midlight); border-radius: 8px; }"
        "QFrame[seg=\"true\"] QPushButton { border: none; border-radius: 6px; padding: 4px 6px;"
        " background: transparent; color: palette(window-text); }"
        "QFrame[seg=\"true\"] QPushButton:checked { background: palette(base); font-weight: 600; }"
        "QPushButton#back { border: none; border-radius: 13px; background: transparent; }"
        "QPushButton#back:hover { background: palette(midlight); }"
        "QLabel#code { font-family: Menlo, Consolas, monospace; font-size: 22px; font-weight: 600; letter-spacing: 3px; }"
        "QWidget#dim { background: rgba(0, 0, 0, 70); }"
        "QFrame#sheet { background: palette(window); border-radius: 14px; }"
        "QPushButton[big=\"true\"] { padding: 16px 14px; border-radius: 10px; text-align: left; }"));

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_Nav = new QWidget;
    m_Nav->setFixedWidth(230);
    m_Nav->setAutoFillBackground(true);
    QPalette navPalette = m_Nav->palette();
    const QColor window = palette().color(QPalette::Window);
    navPalette.setColor(QPalette::Window, window.lightness() < 128 ? window.lighter(125) : window.darker(105));
    m_Nav->setPalette(navPalette);
    auto* nav = new QVBoxLayout(m_Nav);
    nav->setContentsMargins(8, 10, 8, 10);
    nav->setSpacing(1);
    layout->addWidget(m_Nav);

    auto* right = new QWidget;
    auto* rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(0);
    auto* header = new QWidget;
    auto* headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(22, 14, 22, 8);
    m_Back = new QPushButton;
    m_Back->setObjectName(QStringLiteral("back"));
    m_Back->setFixedSize(26, 26);
    m_Back->setCursor(Qt::PointingHandCursor);
    m_Back->setToolTip(tr("뒤로"));
    QPixmap arrow(QSize(36, 36) * devicePixelRatioF());
    arrow.setDevicePixelRatio(devicePixelRatioF());
    arrow.fill(Qt::transparent);
    {
        QPainter p(&arrow);
        drawIcon(p, Ic::Back, QRectF(0, 0, 36, 36), palette().color(QPalette::WindowText));
    }
    m_Back->setIcon(QIcon(arrow));
    m_Back->setIconSize(QSize(18, 18));
    connect(m_Back, &QPushButton::clicked, this, &TrayPopover::pop);
    headerLayout->addWidget(m_Back);
    m_Title = new QLabel;
    QFont titleFont = m_Title->font();
    titleFont.setBold(true);
    titleFont.setPointSizeF(titleFont.pointSizeF() * 1.45);
    m_Title->setFont(titleFont);
    headerLayout->addWidget(m_Title, 1);
    rightLayout->addWidget(header);
    m_Scroll = new QScrollArea;
    m_Scroll->setFrameShape(QFrame::NoFrame);
    m_Scroll->setWidgetResizable(true);
    m_Scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_Scroll->viewport()->setAutoFillBackground(false);
    rightLayout->addWidget(m_Scroll, 1);
    layout->addWidget(right, 1);

    m_RestartTimer = new QTimer(this);
    m_RestartTimer->setSingleShot(true);
    m_RestartTimer->setInterval(700);
    connect(m_RestartTimer, &QTimer::timeout, this, [this]() {
        const bool serverOnly = m_RestartServerOnly;
        m_RestartServerOnly = true;
        if (m_Main.m_SwapInProgress || m_Main.connection_state() == AppConnectionState::DISCONNECTED ||
            (serverOnly && !serverRole())) {
            return;
        }
        m_Main.restart_cmd_app();
    });
    m_Stack << QStringLiteral("home");
}

Screen* TrayPopover::findScreen(const QString& name)
{
    for (Screen& s : m_Main.serverConfig().screens()) {
        if (!s.isNull() && s.name() == name) {
            return &s;
        }
    }
    return nullptr;
}

bool TrayPopover::serverRole() const
{
    return m_Main.app_role() == AppRole::Server;
}

void TrayPopover::restartSoon(bool serverOnly)
{
    m_RestartServerOnly = m_RestartServerOnly && serverOnly;
    m_RestartTimer->start();
}

void TrayPopover::toggle()
{
    if (isVisible() && isActiveWindow()) {
        hide();
    } else {
        showWindow();
    }
}

void TrayPopover::showWindow()
{
    if (!isVisible()) {
        m_Stack = {QStringLiteral("home")};
        rebuildNav();
        showTop();
    }
    if (!m_Placed) {   // centered once; after that the window opens where it was left
        m_Placed = true;
        move(QGuiApplication::primaryScreen()->availableGeometry().center() - rect().center());
    }
    showNormal();   // also brings it back from the Dock / taskbar when minimized
    raise();
    activateWindow();
    if (!m_WizardShown && !m_Main.appConfig().setupDone()) {
        m_WizardShown = true;
        showWizard();
    }
}

void TrayPopover::runOutside(const std::function<void()>& action)
{
    QTimer::singleShot(0, &m_Main, action);
}

void TrayPopover::refresh()
{
    if (!isVisible()) {
        return;
    }
    // rebuilding mid-typing would drop the field (and commit half an IP); retry once it is committed
    auto* typing = qobject_cast<QLineEdit*>(QApplication::focusWidget());
    if (typing && isAncestorOf(typing) && typing->property("lastGood").isValid() &&
        typing->text().trimmed() != typing->property("lastGood").toString()) {
        if (!m_RefreshPending) {
            m_RefreshPending = true;
            QTimer::singleShot(500, this, [this]() {
                m_RefreshPending = false;
                refresh();
            });
        }
        return;
    }
    rebuildNav();
    if (m_Stack == QStringList{QStringLiteral("home")}) {
        showTop();
    }
}

void TrayPopover::select(const QString& section)
{
    if (m_Stack == QStringList{section}) {
        return;
    }
    m_Stack = {section};
    rebuildNav();
    showTop();
    fadeIn(m_Scroll->widget(), 180);
}

void TrayPopover::push(const QString& page)
{
    m_Stack << page;
    showTop(1);
}

void TrayPopover::pop()
{
    if (m_Stack.size() > 1) {
        m_Stack.removeLast();
        showTop(-1);
    }
}

void TrayPopover::showTop(int direction)
{
    QPixmap before;
    if (direction != 0 && isVisible() && m_Scroll->widget() != nullptr) {
        before = m_Scroll->viewport()->grab();
    }
    m_Back->setVisible(m_Stack.size() > 1);
    m_Title->setText(titleOf(m_Stack.last()));
    // the clicked control may live on the page being replaced: delete it later
    if (QWidget* old = m_Scroll->takeWidget()) {
        old->deleteLater();
    }
    QWidget* page = buildPage(m_Stack.last());
    m_Scroll->setWidget(page);
    if (!before.isNull()) {
        page->resize(m_Scroll->viewport()->width(), std::max(page->sizeHint().height(), m_Scroll->viewport()->height()));
        slide(before, page->grab(), direction);
        fadeIn(m_Title, 220);
    }
}

// push: the new page comes in from the right while the old one drifts left and fades;
// pop is the same played backwards. Drawn from snapshots on a cover over the page area.
void TrayPopover::slide(const QPixmap& from, const QPixmap& to, int direction)
{
    delete m_Slide;
    auto* cover = new QWidget(m_Scroll);
    m_Slide = cover;
    auto* anim = new QVariantAnimation(cover);
    anim->setDuration(kMotionMs);
    anim->setEasingCurve(QEasingCurve::OutCubic);
    anim->setStartValue(0.0);
    anim->setEndValue(1.0);
    const QColor background = palette().color(QPalette::Window);
    struct Painter : QObject {
        using QObject::QObject;
        bool eventFilter(QObject* o, QEvent* e) override
        {
            if (e->type() == QEvent::Paint) {
                paint(static_cast<QWidget*>(o));
                return true;
            }
            return false;
        }
        std::function<void(QWidget*)> paint;
    };
    auto* painter = new Painter(cover);
    painter->paint = [anim, from, to, direction, background](QWidget* w) {
        const qreal t = anim->currentValue().isValid() ? anim->currentValue().toReal() : 0.0;
        const qreal width = w->width();
        QPainter p(w);
        p.fillRect(w->rect(), background);
        if (direction > 0) {
            p.setOpacity(1 - t);
            p.drawPixmap(QPointF(-0.28 * width * t, 0), from);
            p.setOpacity(1);
            p.drawPixmap(QPointF(width * (1 - t), 0), to);
        } else {
            p.setOpacity(t);
            p.drawPixmap(QPointF(-0.28 * width * (1 - t), 0), to);
            p.setOpacity(1);
            p.drawPixmap(QPointF(width * t, 0), from);
        }
    };
    cover->installEventFilter(painter);
    const auto follow = [this, cover]() {
        cover->setGeometry(m_Scroll->rect());
        cover->update();
    };
    connect(anim, &QVariantAnimation::valueChanged, cover, follow);
    connect(anim, &QVariantAnimation::finished, cover, [this, cover]() {
        if (m_Slide == cover) {
            m_Slide = nullptr;
        }
        cover->deleteLater();
    });
    follow();
    cover->show();
    cover->raise();
    anim->start();
}

void TrayPopover::fadeIn(QWidget* widget, int ms)
{
    auto* effect = new QGraphicsOpacityEffect(widget);
    effect->setOpacity(0);
    widget->setGraphicsEffect(effect);
    auto* anim = new QPropertyAnimation(effect, "opacity", effect);
    anim->setDuration(ms);
    anim->setStartValue(0.0);
    anim->setEndValue(1.0);
    connect(anim, &QPropertyAnimation::finished, widget, [widget]() { widget->setGraphicsEffect(nullptr); });
    anim->start();
}

void TrayPopover::rebuildNav()
{
    auto* v = static_cast<QVBoxLayout*>(m_Nav->layout());
    while (QLayoutItem* item = v->takeAt(0)) {
        if (item->widget() != nullptr) {
            item->widget()->hide();
            item->widget()->deleteLater();   // may be the item whose click got us here
        }
        delete item;
    }

    auto* head = new QWidget;
    auto* h = new QHBoxLayout(head);
    h->setContentsMargins(8, 2, 4, 10);
    const int level = m_Main.statusLevel();
    auto* dot = new QLabel;
    dot->setFixedSize(9, 9);
    const QColor color = level == 2 ? kGreen : level == 1 ? kOrange : palette().color(QPalette::Mid);
    dot->setStyleSheet(QStringLiteral("background: %1; border-radius: 4px;").arg(color.name()));
    dot->setToolTip(level == 2 ? tr("연결됨") : level == 1 ? tr("기다리는 중") : tr("꺼짐"));
    h->addWidget(dot);
    auto* name = new QLabel(QStringLiteral("InputLeafPlus"));
    QFont f = name->font();
    f.setBold(true);
    f.setPointSizeF(f.pointSizeF() * 1.1);
    name->setFont(f);
    h->addWidget(name, 1);
    const bool running = m_Main.connection_state() != AppConnectionState::DISCONNECTED;
    h->addWidget(makeSwitch(running, [this](bool on, ToggleSwitch*) {
        if (on) {
            m_Main.refreshNetwork();
            m_Main.start_cmd_app();
        } else {
            m_Main.stop_cmd_app();
        }
    }));
    v->addWidget(head);

    const QString section = m_Stack.isEmpty() ? QString() : m_Stack.first();
    const auto item = [this, v, &section](const QString& key, Ic icon, QColor color, const QString& text) {
        auto* b = new NavItem(icon, color, text);
        b->setCheckable(true);
        b->setChecked(section == key);
        connect(b, &QAbstractButton::clicked, this, [this, key, b]() {
            b->setChecked(true);
            select(key);
        });
        v->addWidget(b);
    };
    const auto group = [v](const QString& text) {
        auto* label = secondary(text);
        QFont g = label->font();
        g.setBold(true);
        label->setFont(smallFont(g));
        label->setContentsMargins(10, 12, 4, 3);
        v->addWidget(label);
    };

    item(QStringLiteral("home"), Ic::Home, QColor(0x30, 0xc7, 0x59), tr("연결"));
    // every other PC gets its own entry, so its settings are one click away
    const QString me = m_Main.getScreenName();
    if (serverRole()) {
        for (const Screen& s : m_Main.serverConfig().screens()) {
            if (!s.isNull() && s.name() != me && s.name() != TabBridge::screenName()) {
                item(QStringLiteral("dev:") + s.name(), kOtherIcon, QColor(0x5e, 0x5c, 0xe6), s.name());
            }
        }
    } else {
        item(QStringLiteral("peer"), kOtherIcon, QColor(0x5e, 0x5c, 0xe6), titleOf(QStringLiteral("peer")));
    }

    group(tr("설정"));
    item(QStringLiteral("layout"), Ic::Screens, QColor(0x0a, 0x84, 0xff), tr("화면 배치"));
    item(QStringLiteral("keys"), Ic::Cmd, QColor(0x8e, 0x8e, 0x93), tr("단축키"));
    item(QStringLiteral("clip"), Ic::Clip, QColor(0xff, 0x9f, 0x0a), tr("클립보드 · 파일"));
    item(QStringLiteral("game"), Ic::Game, QColor(0xff, 0x37, 0x5f), tr("게임 · 입력"));
    item(QStringLiteral("phone"), Ic::Phone, QColor(0x34, 0xc7, 0x59), tr("휴대폰"));
#if defined(Q_OS_MAC)
    item(QStringLiteral("tab"), Ic::Tablet, QColor(0x64, 0xd2, 0xff), tr("갤럭시 탭"));
#endif
    item(QStringLiteral("pair"), Ic::Link, QColor(0xbf, 0x5a, 0xf2), tr("키보드 PC 바꾸기"));
    item(QStringLiteral("log"), Ic::Doc, QColor(0x63, 0x63, 0x66), tr("기록"));
    item(QStringLiteral("general"), Ic::Gear, QColor(0x8e, 0x8e, 0x93), tr("일반"));
    item(QStringLiteral("adv"), Ic::Sliders, QColor(0x8e, 0x8e, 0x93), tr("고급"));
    v->addStretch(1);
    auto* quit = new NavItem(Ic::Power, QColor(0xff, 0x3b, 0x30), tr("InputLeafPlus 종료"));
    connect(quit, &QAbstractButton::clicked, this, [this]() {
        runOutside([this]() { m_Main.ui_->m_pActionQuit->trigger(); });
    });
    v->addWidget(quit);
}

QString TrayPopover::peerAddress() const
{
    if (!m_Main.m_LivePeerAddress.isEmpty()) {
        return m_Main.m_LivePeerAddress;
    }
    return m_Main.ui_->m_pCheckBoxAutoConfig->isChecked() ? QString() : m_Main.hostname();
}

QString TrayPopover::titleOf(const QString& page) const
{
    if (page.startsWith(QLatin1String("dev:"))) {
        return page.mid(4);
    }
    if (page.startsWith(QLatin1String("fix:"))) {
        return tr("문제 해결 · 별칭");
    }
    if (page == QLatin1String("peer")) {
        const QString host = peerAddress();
        return host.isEmpty() ? tr("키보드 쓰는 PC") : host;
    }
    static const QMap<QString, QString> titles = {
        {QStringLiteral("home"), tr("연결")},
        {QStringLiteral("tab"), tr("갤럭시 탭")},
        {QStringLiteral("usb"), tr("맥에서만 쓸 USB 장치")},
        {QStringLiteral("layout"), tr("화면 배치")},
        {QStringLiteral("keys"), tr("단축키")},
        {QStringLiteral("game"), tr("게임 · 입력")},
        {QStringLiteral("clip"), tr("클립보드 · 파일")},
        {QStringLiteral("phone"), tr("휴대폰 트랙패드")},
        {QStringLiteral("pair"), tr("키보드 PC 바꾸기")},
        {QStringLiteral("log"), tr("기록")},
        {QStringLiteral("general"), tr("일반")},
        {QStringLiteral("adv"), tr("고급")},
    };
    if (page == QLatin1String("this")) {
#if defined(Q_OS_MAC)
        return tr("이 Mac");
#else
        return tr("이 PC");
#endif
    }
    return titles.value(page);
}

QWidget* TrayPopover::buildPage(const QString& name)
{
    auto* page = new QWidget;
    page->setObjectName(QStringLiteral("page"));
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(22, 2, 22, 22);
    v->setSpacing(8);
    if (name == QLatin1String("home")) buildHome(v);
    else if (name == QLatin1String("peer")) buildPeer(v, QString());
    else if (name.startsWith(QLatin1String("dev:"))) buildPeer(v, name.mid(4));
    else if (name.startsWith(QLatin1String("fix:"))) buildFixes(v, name.mid(4));
    else if (name == QLatin1String("tab")) buildTab(v);
    else if (name == QLatin1String("usb")) buildUsb(v);
    else if (name == QLatin1String("layout")) buildLayout(v);
    else if (name == QLatin1String("keys")) buildHotkeys(v);
    else if (name == QLatin1String("game")) buildGame(v);
    else if (name == QLatin1String("clip")) buildClipboard(v);
    else if (name == QLatin1String("phone")) buildPhone(v);
    else if (name == QLatin1String("pair")) buildPairing(v);
    else if (name == QLatin1String("log")) buildLog(v);
    else if (name == QLatin1String("general")) buildGeneral(v);
    else if (name == QLatin1String("adv")) buildAdvanced(v);
    v->addStretch(1);
    return page;
}

// Settings stored in ServerConfig only reach the core when this PC is the server.
bool TrayPopover::serverOnlyNotice(QVBoxLayout* page)
{
    if (serverRole()) {
        return false;
    }
    page->addWidget(secondary(tr("이 설정은 키보드를 쓰는 PC(서버)에서 바꿉니다. 지금 이 PC는 키보드를 받는 쪽입니다.")));
    return true;
}

// ---------------------------------------------------------------- home
void TrayPopover::buildHome(QVBoxLayout* page)
{
    struct Device { QString page; QString name; QString sub; Ic icon; bool kb, here, wait; };
    const Ic thisIcon = kThisIcon, otherIcon = kOtherIcon;
    const int level = m_Main.statusLevel();
    const bool running = m_Main.connection_state() != AppConnectionState::DISCONNECTED;
    const QString me = m_Main.getScreenName();
    QList<Device> devices;
    if (serverRole()) {
        const QString active = m_Main.m_ActiveScreen.isEmpty() ? me : m_Main.m_ActiveScreen;
        devices << Device{QStringLiteral("this"), titleOf(QStringLiteral("this")), me, thisIcon, true,
                          running && active == me, false};
        for (const Screen& s : m_Main.serverConfig().screens()) {
            if (s.isNull() || s.name() == me) {
                continue;
            }
            const bool tab = s.name() == TabBridge::screenName();
            const bool connected = m_Main.m_ConnectedScreens.contains(s.name());
            devices << Device{tab ? QStringLiteral("tab") : QStringLiteral("dev:") + s.name(),
                              tab ? tr("갤럭시 탭") : s.name(),
                              connected ? tr("연결됨") : running ? tr("기다리는 중") : tr("꺼짐"),
                              tab ? Ic::Tablet : otherIcon, false, running && active == s.name(), !connected};
        }
    } else {
        const QString peer = peerAddress();
        devices << Device{QStringLiteral("this"), titleOf(QStringLiteral("this")), me, thisIcon, false, false, false};
        devices << Device{QStringLiteral("peer"), tr("키보드 쓰는 PC"),
                          peer.isEmpty() ? tr("자동으로 찾는 중") : peer, otherIcon, true, false, level < 2};
    }

    auto* row = new QWidget;
    auto* grid = new QGridLayout(row);
    grid->setContentsMargins(0, 6, 0, 0);
    grid->setSpacing(8);
    const bool two = devices.size() <= 2;
    for (int i = 0; i < devices.size(); ++i) {
        const Device& d = devices[i];
        auto* card = new DeviceCard(d.icon, d.name, d.sub, !two, row);
        card->kb = d.kb && running;
        card->here = d.here && level == 2;
        card->wait = d.wait;
        connect(card, &QAbstractButton::clicked, this, [this, p = d.page]() {
            select(p == QLatin1String("this") ? QStringLiteral("general") : p);
        });
        if (two) {
            grid->addWidget(card, 0, i * 2);
        } else {
            grid->addWidget(card, i / 3, i % 3);
        }
    }
    if (devices.size() == 1) {
        // a server whose layout has nobody else yet
        auto* card = new DeviceCard(otherIcon, tr("다른 PC"), tr("기다리는 중"), false, row);
        card->wait = true;
        connect(card, &QAbstractButton::clicked, this, [this]() { select(QStringLiteral("layout")); });
        grid->addWidget(card, 0, 2);
    }
    if (two) {
        const bool canSwap = devices.size() == 2 && devices[1].page != QLatin1String("tab");
        auto* swap = new SwapButton;
        swap->setToolTip(tr("키보드 쓰는 PC 바꾸기"));
        swap->setEnabled(canSwap);
        connect(swap, &QAbstractButton::clicked, this, [this, swap]() {
            if (swap->m_Turn.state() == QAbstractAnimation::Running) {
                return;
            }
            swap->m_Turn.to(1);
            // the swap rebuilds this page, so it starts once the turn has played
            QTimer::singleShot(450, this, [this]() { m_Main.beginSwap(); });
        });
        grid->addWidget(swap, 0, 1, Qt::AlignCenter);
        grid->setColumnStretch(0, 1);
        grid->setColumnStretch(2, 1);
    }
    page->addWidget(row);

    QString caption = tr("꺼져 있습니다");
    if (level == 1) {
        caption = serverRole() ? tr("다른 PC가 연결되기를 기다리는 중") : tr("키보드 쓰는 PC에 연결하는 중");
    } else if (level == 2) {
        const QString who = serverRole() ? titleOf(QStringLiteral("this")) : tr("상대 PC");
        caption = devices.size() <= 2 ? tr("%1 키보드로 두 기기를 쓰는 중").arg(who)
                                      : tr("%1 키보드로 기기 %2대를 쓰는 중").arg(who).arg(devices.size());
    }
    if (serverRole() && devices.size() == 1) {
        caption = tr("다른 PC에서 InputLeafPlus를 켜고 '받는 쪽'으로 두면 %1 옆에 자동으로 추가됩니다")
                      .arg(titleOf(QStringLiteral("this")));
    }
    auto* captionLabel = secondary(caption);
    captionLabel->setAlignment(Qt::AlignCenter);
    page->addWidget(captionLabel);
    if (!running) {
        auto* on = new QPushButton(tr("켜기"));
        on->setDefault(true);
        on->setCursor(Qt::PointingHandCursor);
        connect(on, &QPushButton::clicked, this, [this]() {
            runOutside([this]() {
                m_Main.refreshNetwork();
                m_Main.start_cmd_app();
            });
        });
        page->addWidget(on, 0, Qt::AlignCenter);
    } else if (level == 1 && !serverRole()) {
        // the reason it doesn't connect yet (searching, firewall, wrong IP, lost the server)
        auto* why = secondary(m_Main.ui_->m_pStatusLabel->text());
        why->setAlignment(Qt::AlignCenter);
        why->setWordWrap(true);
        page->addWidget(why);
    }

    addRoleCard(page);

    auto* quick = new QHBoxLayout;
    quick->setSpacing(10);
    quick->addStretch();
    ServerConfig& config = m_Main.serverConfig();
    auto* clip = new QuickButton(Ic::Clip, tr("클립보드"), config.clipboardSharing(), nullptr);
    auto* game = new QuickButton(Ic::Game, tr("게임 모드"), config.gameMode(), nullptr);
    auto* phone = new QuickButton(Ic::Phone, tr("휴대폰"), m_Main.appConfig().phoneEnabled(), nullptr);
    if (!serverRole()) {   // set on the keyboard PC; this PC's own value means nothing here
        clip->hide();      // only hide(): show() on a widget with no parent yet would flash a window
        game->hide();
    }
    connect(clip, &QAbstractButton::toggled, this, [this](bool on) {
        m_Main.serverConfig().setClipboardSharing(on);
        m_Main.serverConfig().saveSettings();
        restartSoon(true);
    });
    connect(game, &QAbstractButton::toggled, this, [this](bool on) {
        m_Main.serverConfig().setGameMode(on);
        m_Main.serverConfig().saveSettings();
        restartSoon(true);
    });
    connect(phone, &QAbstractButton::toggled, this, [this](bool on) {
        m_Main.appConfig().setPhoneEnabled(on);
        m_Main.appConfig().saveSettings();
        m_Main.updatePhoneServer();
    });
    quick->addWidget(clip);
    quick->addWidget(game);
    quick->addWidget(phone);
    quick->addStretch();
    page->addSpacing(4);
    page->addLayout(quick);
}

// ---------------------------------------------------------------- this device
// The role and, on a client, which PC to connect to: on the home page and the device page,
// since nothing works until both PCs have the right one
void TrayPopover::addRoleCard(QVBoxLayout* page)
{
    QFrame* role = addCard(page);
    auto* roleBox = new QWidget;
    auto* roleLayout = new QVBoxLayout(roleBox);
    roleLayout->setContentsMargins(12, 10, 12, 10);
    roleLayout->addWidget(makeSegmented({tr("키보드 쓰는 쪽"), tr("받는 쪽")}, serverRole() ? 0 : 1, [this](int index) {
        m_Main.setServerMode(index == 0);
        m_Main.saveSettings();
        restartSoon(false);
        QTimer::singleShot(0, this, [this]() {
            rebuildNav();
            showTop();
        });
    }));
    roleLayout->addWidget(secondary(serverRole()
        ? tr("이 PC 키보드·마우스를 다른 기기와 함께 씁니다 (서버).")
        : tr("다른 PC의 키보드·마우스로 이 PC를 씁니다 (클라이언트).")));
    addToCard(role, roleBox);
    if (serverRole()) {   // what the receiving PC types when it can't find this one by itself
        const QString address = firstAddress(m_Main.getIPAddresses());
        auto* copy = new QPushButton(address);
        copy->setFlat(true);
        copy->setCursor(Qt::PointingHandCursor);
        copy->setToolTip(tr("눌러서 복사"));
        connect(copy, &QPushButton::clicked, copy, [copy, address]() {
            QGuiApplication::clipboard()->setText(address);
            copy->setText(QObject::tr("복사됨"));
            QTimer::singleShot(1500, copy, [copy, address]() { copy->setText(address); });
        });
        addToCard(role, makeRow(tr("이 PC의 IP"), QString(), copy));
    } else {
        const bool autoFind = m_Main.ui_->m_pCheckBoxAutoConfig->isChecked();
        addToCard(role, makeRow(tr("연결할 PC"), QString(),
            makeSegmented({tr("자동 찾기"), tr("IP 입력")}, autoFind ? 0 : 1, [this](int index) {
                m_Main.ui_->m_pCheckBoxAutoConfig->setChecked(index == 0);   // may refuse without Bonjour
                m_Main.saveSettings();
                if (index == 0 || !m_Main.hostname().isEmpty()) {   // an empty IP waits for the field
                    restartSoon(false);
                }
                QTimer::singleShot(0, this, [this]() { showTop(); });
            })));
        if (!autoFind) {
            addToCard(role, makeRow(tr("키보드 쓰는 PC의 IP"), QString(),
                makeField(m_Main.hostname(), 140, [this](const QString& host) {
                    if (host.isEmpty() || host.count(QLatin1Char(':')) == 1) {   // the port is set separately
                        return false;
                    }
                    m_Main.ui_->m_pLineEditHostname->setText(host);
                    m_Main.saveSettings();
                    restartSoon(false);
                    return true;
                })));
        }
    }
}

// ---------------------------------------------------------------- other PC
void TrayPopover::buildPeer(QVBoxLayout* page, const QString& screenName)
{
    const auto swapButton = [this, page](const QString& label) {
        auto* swap = new QPushButton(label);
        swap->setDefault(true);
        connect(swap, &QPushButton::clicked, this, [this]() { runOutside([this]() { m_Main.beginSwap(); }); });
        page->addWidget(swap);
    };
    if (screenName.isEmpty()) {   // client: the server PC
        const QString peer = peerAddress();
        page->addWidget(secondary(m_Main.statusLevel() == 2 ? tr("%1 · 연결됨").arg(peer) : tr("연결 안 됨")));
        page->addWidget(secondary(tr("키 맞추기, 스크롤, 넘어가지 않는 모서리는 키보드를 쓰는 PC에서 그 PC의 이 화면 카드로 바꿉니다.")));
        swapButton(tr("이 기기 키보드로 바꾸기"));
        return;
    }
    const auto screen = [this, screenName]() { return findScreen(screenName); };
    if (screen() == nullptr) {
        page->addWidget(secondary(tr("화면 배치에서 이 기기가 빠졌습니다.")));
        return;
    }
    const auto saved = [this]() {
        m_Main.serverConfig().saveSettings();
        restartSoon(true);
    };
    const auto editKeys = [this, screen, saved]() {
        runOutside([this, screen, saved]() {
            Screen* s = screen();
            if (s == nullptr) return;
            KeyboardSettingsDialog dialog(&m_Main, s->modifiers(), s->keyMappings());
            if (dialog.exec() == QDialog::Accepted) {
                s->modifiers() = dialog.modifiers();
                s->keyMappings() = dialog.keyMappings();
                saved();
            }
            showTop();   // also puts the mode buttons back after a cancelled "직접"
        });
    };
    page->addWidget(secondary(m_Main.m_ConnectedScreens.contains(screenName) ? tr("연결됨") : tr("연결 안 됨")));
    if (serverOnlyNotice(page)) {
        return;
    }

    addSection(page, tr("이 PC 키보드를 여기서 쓸 때"));
    QFrame* keys = addCard(page);
    auto* modeBox = new QWidget;
    auto* modeLayout = new QVBoxLayout(modeBox);
    modeLayout->setContentsMargins(12, 10, 12, 10);
    using Mode = KeyboardSettingsDialog::Mode;
    const Mode mode = KeyboardSettingsDialog::modeOf(screen()->modifiers());
    modeLayout->addWidget(makeSegmented({tr("키 위치대로"), tr("키 이름대로"), tr("직접")}, static_cast<int>(mode),
        [this, screen, saved, editKeys](int index) {
            if (Screen* s = screen()) {
                if (index == static_cast<int>(Mode::Custom)) {
                    editKeys();
                    return;
                }
                s->modifiers() = KeyboardSettingsDialog::preset(static_cast<Mode>(index));
                saved();
            }
            QTimer::singleShot(0, this, [this]() { showTop(); });
        }));
    modeLayout->addWidget(secondary(mode == Mode::ByPosition
        ? tr("스페이스 옆 키끼리 맞춥니다: 윈도우 Alt ↔ 맥 ⌘, Windows 키 ↔ ⌥ Option")
        : mode == Mode::ByName ? tr("이름이 같은 키끼리 맞춥니다: Alt ↔ ⌥ Option, Windows 키 ↔ ⌘")
                               : tr("보조키를 직접 정했습니다. '키 직접 바꾸기'에서 바꿉니다.")));
    addToCard(keys, modeBox);
    const bool capsHangul = screen()->keyMappings().value(QStringLiteral("CapsLock")) == QLatin1String("F18");
    addToCard(keys, makeRow(tr("Caps Lock으로 맥 한/영 전환"), tr("F18로 보냅니다 (맥에서 F18 = 한/영)"),
        makeSwitch(capsHangul, [this, screen, saved](bool on, ToggleSwitch*) {
            if (Screen* s = screen()) {
                if (on) {
                    s->keyMappings().insert(QStringLiteral("CapsLock"), QStringLiteral("F18"));
                } else {
                    s->keyMappings().remove(QStringLiteral("CapsLock"));
                }
                saved();
            }
            QTimer::singleShot(0, this, [this]() { showTop(); });
        })));
    auto* keymap = new RowButton(Ic::Kb, QColor(), false, tr("키 직접 바꾸기"),
                                 tr("%1개").arg(screen()->keyMappings().size()), keys);
    connect(keymap, &QAbstractButton::clicked, this, editKeys);
    addToCard(keys, keymap);

    addSection(page, tr("마우스"));
    QFrame* mouse = addCard(page);
    addToCard(mouse, makeRow(tr("스크롤 방향 반대로"), QString(),
        makeSwitch(screen()->reverseScroll(), [screen, saved](bool on, ToggleSwitch*) {
            if (Screen* s = screen()) {
                s->setReverseScroll(on);
                saved();
            }
        })));
    auto* cornerBox = new QWidget;
    auto* cornerGrid = new QGridLayout(cornerBox);
    cornerGrid->setContentsMargins(0, 0, 0, 0);
    const QStringList cornerNames = {tr("왼쪽 위"), tr("오른쪽 위"), tr("왼쪽 아래"), tr("오른쪽 아래")};
    for (int i = 0; i < cornerNames.size(); ++i) {
        auto* check = new QCheckBox(cornerNames[i]);
        check->setChecked(screen()->switchCorner(static_cast<Screen::SwitchCorner>(i)));
        connect(check, &QCheckBox::toggled, this, [screen, saved, i](bool on) {
            if (Screen* s = screen()) {
                s->setSwitchCorner(static_cast<Screen::SwitchCorner>(i), on);
                saved();
            }
        });
        cornerGrid->addWidget(check, i / 2, i % 2);
    }
    addToCard(mouse, makeRow(tr("넘어가지 않는 모서리"), tr("모서리로 밀어도 다른 화면으로 안 넘어감"), nullptr));
    auto* cornerHolder = new QWidget;
    auto* cornerPad = new QHBoxLayout(cornerHolder);
    cornerPad->setContentsMargins(12, 0, 12, 8);
    cornerPad->addWidget(cornerBox);
    static_cast<QVBoxLayout*>(mouse->layout())->addWidget(cornerHolder);
    addToCard(mouse, makeRow(tr("모서리 크기"), QString(), withUnit(
        makeNumberField(screen()->switchCornerSize(), 0, 999, 52, [screen, saved](int value) {
            if (Screen* s = screen()) {
                s->setSwitchCornerSize(value);
                saved();
            }
        }), QStringLiteral("px"))));

    QFrame* more = addCard(page);
    auto* fixes = new RowButton(Ic::Gear, QColor(), false, tr("문제 해결 · 별칭"), QString(), more);
    connect(fixes, &QAbstractButton::clicked, this, [this, screenName]() { push(QStringLiteral("fix:") + screenName); });
    addToCard(more, fixes);

    // role swap is pairwise: only offered when this is the one PC on the other end
    int peers = 0;
    for (const Screen& s : m_Main.serverConfig().screens()) {
        peers += !s.isNull() && s.name() != m_Main.getScreenName() && s.name() != TabBridge::screenName();
    }
    if (peers == 1) {
        swapButton(tr("%1 키보드로 바꾸기").arg(screenName));
    }
}

void TrayPopover::buildFixes(QVBoxLayout* page, const QString& screenName)
{
    const auto screen = [this, screenName]() { return findScreen(screenName); };
    if (screen() == nullptr || serverOnlyNotice(page)) {
        return;
    }
    page->addWidget(secondary(tr("%1에서 키가 이상하게 동작할 때만 켜세요.").arg(screenName)));
    QFrame* card = addCard(page);
    const QList<std::pair<Screen::Fix, QString>> fixes = {
        {Screen::Fix::CapsLock, tr("Caps Lock 보정")},
        {Screen::Fix::NumLock, tr("Num Lock 보정")},
        {Screen::Fix::ScrollLock, tr("Scroll Lock 보정")},
        {Screen::Fix::PreserveFocus, tr("창 포커스 유지 (리눅스)")},
        {Screen::Fix::XTest, tr("XTest 보정 (리눅스)")},
    };
    for (const auto& [fix, label] : fixes) {
        addToCard(card, makeRow(label, QString(), makeSwitch(screen()->fix(fix), [this, screen, fix = fix](bool on, ToggleSwitch*) {
            if (Screen* s = screen()) {
                s->setFix(fix, on);
                m_Main.serverConfig().saveSettings();
                restartSoon(true);
            }
        })));
    }
    QFrame* alias = addCard(page);
    addToCard(alias, makeRow(tr("별칭"), tr("쉼표로 여러 개. 이 기기를 다른 이름으로도 알아봅니다"),
        makeField(screen()->aliases().join(QStringLiteral(", ")), 130, [this, screen](const QString& text) {
            Screen* s = screen();
            if (s == nullptr) return false;
            s->aliases().clear();
            for (const QString& a : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                if (!a.trimmed().isEmpty()) s->addAlias(a.trimmed());
            }
            m_Main.serverConfig().saveSettings();
            restartSoon(true);
            return true;
        })));
}

void TrayPopover::buildTab(QVBoxLayout* page)
{
    AppConfig& config = m_Main.appConfig();
    const auto applied = [this]() {
        m_Main.appConfig().saveSettings();
        m_Main.m_pTabBridge->stop();   // picks up a new address or speed
        m_Main.updateTabBridge();
        // a running server only learns about a newly added tablet screen from a fresh config
        if (m_Main.appConfig().tabEnabled() && !m_Main.serverConfig().hasScreen(TabBridge::screenName())) {
            restartSoon(true);
        }
    };
    page->addWidget(secondary(tr("Android · 무선 디버깅으로 연결합니다. 이 맥이 키보드 쓰는 쪽일 때만 동작합니다.")));
    QFrame* card = addCard(page);
    addToCard(card, makeRow(tr("맥 키보드·마우스로 탭 조작"), QString(),
        makeSwitch(config.tabEnabled(), [this, applied](bool on, ToggleSwitch* sw) {
            if (on && !QRegularExpression(QStringLiteral("^[A-Za-z0-9.\\-]+:\\d{1,5}$"))
                           .match(m_Main.appConfig().tabAddress()).hasMatch()) {
                sw->revert();   // needs the address first, like the settings window
                sw->setToolTip(tr("먼저 탭 주소를 입력하세요"));
                return;
            }
            m_Main.appConfig().setTabEnabled(on);
            applied();
        })));
    addToCard(card, makeRow(tr("탭 주소"), tr("무선 디버깅 화면의 IP 주소 및 포트"),
        makeField(config.tabAddress(), 150, [this, applied](const QString& text) {
            if (!QRegularExpression(QStringLiteral("^[A-Za-z0-9.\\-]+:\\d{1,5}$")).match(text).hasMatch()) {
                return false;
            }
            m_Main.appConfig().setTabAddress(text);
            applied();
            return true;
        })));
    addToCard(card, makeRow(tr("마우스 속도"), QString(), withUnit(
        makeNumberField(config.tabSpeed(), 25, 400, 52, [this, applied](int value) {
            m_Main.appConfig().setTabSpeed(value);
            applied();
        }), QStringLiteral("%"))));
    page->addWidget(secondary(tr("Caps Lock과 오른쪽 ⌘는 탭에서 한/영 전환입니다. 클립보드는 공유되지 않습니다.")));
}

void TrayPopover::buildUsb(QVBoxLayout* page)
{
#if defined(Q_OS_MAC)
    page->addWidget(secondary(tr("체크한 장치는 다른 기기로 넘어가지 않고 이 맥에서만 씁니다.")));
    QFrame* card = addCard(page);
    const QStringList selected = m_Main.appConfig().macLocalInputDevice().split(QLatin1Char(','), Qt::SkipEmptyParts);
    QSet<QString> missing(selected.begin(), selected.end());
    QList<QCheckBox*> boxes;
    const auto addDevice = [&](const QString& id, const QString& label, bool on) {
        auto* check = new QCheckBox(label);
        check->setChecked(on);
        check->setProperty("deviceId", id);
        auto* holder = new QWidget;
        auto* h = new QHBoxLayout(holder);
        h->setContentsMargins(12, 8, 12, 8);
        h->addWidget(check);
        addToCard(card, holder);
        boxes << check;
    };
    for (const auto& device : macInputDevices()) {
        addDevice(device.id, device.name, missing.remove(device.id));
    }
    for (const QString& id : missing) {
        addDevice(id, tr("저장된 장치 (지금 연결 안 됨): %1").arg(id), true);
    }
    if (boxes.isEmpty()) {
        page->addWidget(secondary(tr("연결된 USB 입력 장치가 없습니다.")));
    }
    for (QCheckBox* box : boxes) {
        connect(box, &QCheckBox::toggled, this, [this, boxes]() {
            QStringList ids;
            for (QCheckBox* b : boxes) {
                if (b->isChecked()) ids << b->property("deviceId").toString();
            }
            m_Main.appConfig().setMacLocalInputDevice(ids.join(QLatin1Char(',')));
            m_Main.appConfig().saveSettings();
            restartSoon(true);
        });
    }
#else
    Q_UNUSED(page);
#endif
}

// ---------------------------------------------------------------- settings
void TrayPopover::buildLayout(QVBoxLayout* page)
{
    if (serverOnlyNotice(page)) {
        return;
    }
    ServerConfig& config = m_Main.serverConfig();
    const QString me = m_Main.getScreenName();
    auto* screensGrid = new LayoutGrid(config.numColumns(), config.numRows());
    for (int i = 0; i < static_cast<int>(config.screens().size()); ++i) {
        const Screen& s = config.screens()[i];
        if (!s.isNull()) {
            const bool tab = s.name() == TabBridge::screenName();
            screensGrid->set(i, {s.name() == me ? titleOf(QStringLiteral("this")) : tab ? tr("갤럭시 탭") : s.name(),
                          s.name() == me ? kThisIcon : tab ? Ic::Tablet : kOtherIcon, s.name() == me});
        }
    }
    screensGrid->moved = [this](int from, int to) {
        auto& screens = m_Main.serverConfig().screens();
        std::swap(screens[from], screens[to]);
        m_Main.serverConfig().saveSettings();
        restartSoon(true);
    };
    page->addWidget(secondary(tr("화면을 끌어서 실제 책상 위치대로 놓으세요. 놓는 즉시 적용됩니다.")));
    page->addWidget(screensGrid);

    auto* edit = new QPushButton(tr("화면 추가 · 이름 바꾸기…"));
    connect(edit, &QPushButton::clicked, this, [this]() {
        runOutside([this]() {
            ServerConfigDialog dialog(&m_Main, m_Main.serverConfig(), m_Main.appConfig().screenName());
            if (dialog.exec() == QDialog::Accepted) {
                m_Main.serverConfig().saveSettings();
                restartSoon(true);
                rebuildNav();
                showTop();
            }
        });
    });
    auto* editRow = new QHBoxLayout;
    editRow->addStretch();
    editRow->addWidget(edit);
    page->addLayout(editRow);

    const auto saved = [this]() {
        m_Main.serverConfig().saveSettings();
        restartSoon(true);
    };
    addSection(page, tr("다른 화면으로 넘어가는 방법"));
    QFrame* card = addCard(page);
    addToCard(card, makeRow(tr("가장자리에서 잠시 멈추면"), QString(), pair(
        makeSwitch(config.hasSwitchDelay(), [this, saved](bool on, ToggleSwitch*) {
            m_Main.serverConfig().haveSwitchDelay(on);
            saved();
        }),
        withUnit(makeNumberField(config.switchDelay(), 10, 10000, 52, [this, saved](int v) {
            m_Main.serverConfig().setSwitchDelay(v);
            saved();
        }), QStringLiteral("ms")))));
    addToCard(card, makeRow(tr("가장자리를 빠르게 두 번 밀면"), QString(), pair(
        makeSwitch(config.hasSwitchDoubleTap(), [this, saved](bool on, ToggleSwitch*) {
            m_Main.serverConfig().haveSwitchDoubleTap(on);
            saved();
        }),
        withUnit(makeNumberField(config.switchDoubleTap(), 10, 10000, 52, [this, saved](int v) {
            m_Main.serverConfig().setSwitchDoubleTap(v);
            saved();
        }), QStringLiteral("ms")))));

    addSection(page, tr("모든 화면 공통: 넘어가지 않는 모서리"));
    QFrame* cornerCard = addCard(page);
    auto* cornerBox = new QWidget;
    auto* grid = new QGridLayout(cornerBox);
    grid->setContentsMargins(12, 8, 12, 8);
    const QStringList cornerNames = {tr("왼쪽 위"), tr("오른쪽 위"), tr("왼쪽 아래"), tr("오른쪽 아래")};
    for (int i = 0; i < cornerNames.size(); ++i) {
        auto* check = new QCheckBox(cornerNames[i]);
        check->setChecked(config.switchCorner(static_cast<BaseConfig::SwitchCorner>(i)));
        connect(check, &QCheckBox::toggled, this, [this, saved, i](bool on) {
            m_Main.serverConfig().setSwitchCorner(static_cast<BaseConfig::SwitchCorner>(i), on);
            saved();
        });
        grid->addWidget(check, i / 2, i % 2);
    }
    addToCard(cornerCard, cornerBox);
    addToCard(cornerCard, makeRow(tr("모서리 크기"), QString(), withUnit(
        makeNumberField(config.switchCornerSize(), 0, 999, 52, [this, saved](int v) {
            m_Main.serverConfig().setSwitchCornerSize(v);
            saved();
        }), QStringLiteral("px"))));
    page->addWidget(secondary(tr("기기마다 다르게 정하려면 왼쪽 메뉴에서 그 기기를 고릅니다.")));
}

void TrayPopover::buildHotkeys(QVBoxLayout* page)
{
    if (serverOnlyNotice(page)) {
        return;
    }
    const auto saved = [this]() {
        m_Main.serverConfig().saveSettings();
        restartSoon(true);
        QTimer::singleShot(0, this, [this]() { showTop(); });
    };
    // keys first, then what they do: the same two dialogs the old layout window used
    const auto edit = [this, saved](int index) {
        runOutside([this, saved, index]() {
            auto& hotkeys = m_Main.serverConfig().hotkeys();
            Hotkey hotkey = index >= 0 ? hotkeys[index] : Hotkey();
            HotkeyDialog keys(&m_Main, hotkey);
            if (keys.exec() != QDialog::Accepted) {
                return;
            }
            Action action = hotkey.actions().empty() ? Action() : hotkey.actions().front();
            ActionDialog what(&m_Main, m_Main.serverConfig(), hotkey, action);
            if (what.exec() != QDialog::Accepted) {
                return;
            }
            if (hotkey.actions().empty()) {
                hotkey.appendAction(action);
            } else {
                hotkey.setAction(0, action);
            }
            if (index >= 0) {
                hotkeys[index] = hotkey;
            } else {
                hotkeys.push_back(hotkey);
            }
            saved();
        });
    };

    const auto& hotkeys = m_Main.serverConfig().hotkeys();
    QFrame* card = addCard(page);
    if (hotkeys.empty()) {
        addToCard(card, makeRow(tr("아직 없습니다"), tr("예: Ctrl+Alt+→ 로 오른쪽 화면으로 가기"), nullptr));
    }
    for (int i = 0; i < static_cast<int>(hotkeys.size()); ++i) {
        QStringList actions;
        for (const Action& action : hotkeys[i].actions()) {
            actions << action.text();
        }
        auto* buttons = new QWidget;
        auto* h = new QHBoxLayout(buttons);
        h->setContentsMargins(0, 0, 0, 0);
        auto* change = new QPushButton(tr("바꾸기"));
        auto* remove = new QPushButton(tr("지우기"));
        h->addWidget(change);
        h->addWidget(remove);
        connect(change, &QPushButton::clicked, this, [edit, i]() { edit(i); });
        connect(remove, &QPushButton::clicked, this, [this, saved, i]() {
            auto& list = m_Main.serverConfig().hotkeys();
            if (i < static_cast<int>(list.size())) {
                list.erase(list.begin() + i);
                saved();
            }
        });
        addToCard(card, makeRow(hotkeys[i].text(), actions.join(QStringLiteral(" · ")), buttons));
    }
    auto* add = new QPushButton(tr("＋ 단축키 추가"));
    add->setDefault(true);
    connect(add, &QPushButton::clicked, this, [edit]() { edit(-1); });
    auto* addRow = new QHBoxLayout;
    addRow->addWidget(add);
    addRow->addStretch();
    page->addLayout(addRow);
    page->addWidget(secondary(tr("누를 키를 고른 다음, 그 키가 할 일을 고릅니다.")));
}

void TrayPopover::buildGame(QVBoxLayout* page)
{
    if (serverOnlyNotice(page)) {
        return;
    }
    ServerConfig& config = m_Main.serverConfig();
    QFrame* card = addCard(page);
    const auto toggle = [this, card](const QString& title, const QString& sub, bool on,
                                     const std::function<void(bool)>& set) {
        addToCard(card, makeRow(title, sub, makeSwitch(on, [this, set](bool checked, ToggleSwitch*) {
            set(checked);
            m_Main.serverConfig().saveSettings();
            restartSoon(true);
        })));
    };
    toggle(tr("게임 모드 (실험)"), tr("상대 마우스 이동 + Ctrl+Shift+G로 커서 고정"), config.gameMode(),
           [this](bool on) { m_Main.serverConfig().setGameMode(on); });
    toggle(tr("상대 마우스 이동"), QString(), config.relativeMouseMoves(),
           [this](bool on) { m_Main.serverConfig().setRelativeMouseMoves(on); });
    toggle(tr("Windows에서 현재 창 포커스 안 빼앗기"), QString(), config.win32KeepForeground(),
           [this](bool on) { m_Main.serverConfig().setWin32KeepForeground(on); });
    toggle(tr("화면 보호기 함께 켜기"), QString(), config.screenSaverSync(),
           [this](bool on) { m_Main.serverConfig().setScreenSaverSync(on); });
}

void TrayPopover::buildClipboard(QVBoxLayout* page)
{
    if (serverOnlyNotice(page)) {
        return;
    }
    ServerConfig& config = m_Main.serverConfig();
    const auto saved = [this]() {
        m_Main.serverConfig().saveSettings();
        restartSoon(true);
    };
    QFrame* card = addCard(page);
    addToCard(card, makeRow(tr("클립보드 공유 (이미지 포함)"), QString(),
        makeSwitch(config.clipboardSharing(), [this, saved](bool on, ToggleSwitch*) {
            m_Main.serverConfig().setClipboardSharing(on);
            saved();
        })));
    addToCard(card, makeRow(tr("한 번에 보낼 최대 크기"), tr("큰 이미지가 안 넘어가면 늘리세요"), withUnit(
        makeNumberField(static_cast<int>(config.clipboardSharingSize() / 1000000), 1, 100, 44, [this, saved](int mb) {
            m_Main.serverConfig().setClipboardSharingSize(static_cast<size_t>(mb) * 1000000);
            saved();
        }), QStringLiteral("MB"))));
    addToCard(card, makeRow(tr("파일을 끌어서 다른 기기로 옮기기"), QString(),
        makeSwitch(config.enableDragAndDrop(), [this, saved](bool on, ToggleSwitch*) {
            m_Main.serverConfig().setEnableDragAndDrop(on);
            saved();
        })));
}

void TrayPopover::buildPhone(QVBoxLayout* page)
{
    AppConfig& config = m_Main.appConfig();
    QFrame* card = addCard(page);
    addToCard(card, makeRow(tr("사용"), QString(), makeSwitch(config.phoneEnabled(), [this](bool on, ToggleSwitch*) {
        m_Main.appConfig().setPhoneEnabled(on);
        m_Main.appConfig().saveSettings();
        m_Main.updatePhoneServer();
        QTimer::singleShot(0, this, [this]() { showTop(); });   // shows or hides the address
    })));
    addToCard(card, makeRow(tr("PIN"), tr("4~16자"), makeField(config.phonePin(), 90, [this](const QString& pin) {
        if (pin.size() < 4 || pin.size() > 16) {
            return false;
        }
        m_Main.appConfig().setPhonePin(pin);
        m_Main.appConfig().saveSettings();
        m_Main.updatePhoneServer();
        return true;
    })));
    if (config.phoneEnabled()) {
        auto* urls = new QLabel(PhoneServer::localUrls(static_cast<quint16>(config.phonePort())).join(QLatin1Char('\n')));
        urls->setTextInteractionFlags(Qt::TextSelectableByMouse);
        addToCard(card, makeRow(tr("휴대폰에서 열 주소"), tr("같은 와이파이에서 열고 PIN 입력"), nullptr));
        auto* holder = new QWidget;
        auto* h = new QHBoxLayout(holder);
        h->setContentsMargins(12, 0, 12, 10);
        h->addWidget(urls);
        static_cast<QVBoxLayout*>(card->layout())->addWidget(holder);
    }
}

void TrayPopover::buildPairing(QVBoxLayout* page)
{
    AppConfig& config = m_Main.appConfig();
    const auto applied = [this]() {
        m_Main.appConfig().saveSettings();
        m_Main.updatePeerLink();
    };
    page->addWidget(secondary(tr("두 PC에 같은 코드가 있으면 ⇄ 버튼으로 키보드 쓰는 PC를 바꿀 수 있습니다.")));
    QFrame* card = addCard(page);
    auto* error = secondary(QString());
    error->hide();
    addToCard(card, makeRow(tr("사용"), QString(), makeSwitch(config.peerLinkEnabled(), [this, applied, error](bool on, ToggleSwitch* sw) {
        if (on && !peerlink::isValidPairingCode(m_Main.appConfig().peerPairingCode())) {
            sw->revert();
            error->setText(tr("먼저 아래에서 코드를 만들거나 다른 PC의 코드를 입력하세요."));
            error->show();
            return;
        }
        m_Main.appConfig().setPeerLinkEnabled(on);
        applied();
    })));
    auto* code = new QLabel(config.peerPairingCode().isEmpty() ? QStringLiteral("—") : config.peerPairingCode());
    code->setObjectName(QStringLiteral("code"));
    code->setAlignment(Qt::AlignCenter);
    code->setTextInteractionFlags(Qt::TextSelectableByMouse);
    code->setContentsMargins(0, 12, 0, 4);
    addToCard(card, code);
    auto* buttons = new QWidget;
    auto* h = new QHBoxLayout(buttons);
    h->setContentsMargins(12, 0, 12, 10);
    h->addStretch();
    auto* copy = new QPushButton(tr("복사"));
    connect(copy, &QPushButton::clicked, copy, [this, copy]() {
        QGuiApplication::clipboard()->setText(m_Main.appConfig().peerPairingCode());
        copy->setText(tr("복사됨"));
    });
    auto* fresh = new QPushButton(tr("새로 만들기"));
    connect(fresh, &QPushButton::clicked, this, [this, applied]() {
        m_Main.appConfig().setPeerPairingCode(peerlink::generatePairingCode());
        applied();
        QTimer::singleShot(0, this, [this]() { showTop(); });
    });
    h->addWidget(copy);
    h->addWidget(fresh);
    h->addStretch();
    static_cast<QVBoxLayout*>(card->layout())->addWidget(buttons);
    page->addWidget(error);
    page->addWidget(secondary(tr("새로 만들기는 한 PC에서만 누르고, 다른 PC에는 아래 칸에 그 코드를 그대로 넣으세요.")));
    QFrame* input = addCard(page);
    addToCard(input, makeRow(tr("코드 입력"), tr("8자 이상"), makeField(QString(), 130, [this, applied](const QString& text) {
        if (!peerlink::isValidPairingCode(text)) {
            return false;
        }
        m_Main.appConfig().setPeerPairingCode(text);
        applied();
        QTimer::singleShot(0, this, [this]() { showTop(); });
        return true;
    })));
}

void TrayPopover::buildLog(QVBoxLayout* page)
{
    AppConfig& config = m_Main.appConfig();
    // shares the log window's document, so it fills live without a second copy
    auto* view = new QPlainTextEdit;
    view->setDocument(m_Main.m_pLogWindow->document());
    view->setReadOnly(true);
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    view->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    view->setMinimumHeight(240);
    QScrollBar* bar = view->verticalScrollBar();
    QTimer::singleShot(0, view, [bar]() { bar->setValue(bar->maximum()); });
    connect(bar, &QScrollBar::rangeChanged, view, [bar](int, int max) {
        if (bar->value() >= bar->maximum() - bar->pageStep()) {   // only while reading the end
            bar->setValue(max);
        }
    });
    page->addWidget(view);
    auto* tools = new QHBoxLayout;
    auto* copy = new QPushButton(tr("복사"));
    connect(copy, &QPushButton::clicked, view, [view, copy]() {
        QGuiApplication::clipboard()->setText(view->toPlainText());
        copy->setText(QObject::tr("복사됨"));
    });
    auto* folder = new QPushButton(tr("기록 폴더 열기"));
    connect(folder, &QPushButton::clicked, this, [this]() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_Main.appConfig().logFilename()).absolutePath()));
    });
    auto* clear = new QPushButton(tr("지우기"));
    connect(clear, &QPushButton::clicked, view, [view]() { view->document()->clear(); });
    tools->addWidget(copy);
    tools->addWidget(folder);
    tools->addStretch();
    tools->addWidget(clear);
    page->addLayout(tools);

    addSection(page, tr("자세히 남길 항목"));
    page->addWidget(secondary(tr("문제가 생긴 항목만 켜세요. 평소에는 모두 끄기.")));
    QFrame* card = addCard(page);
    const QList<std::pair<QString, QString>> categories = {
        {QStringLiteral("keyboard"), tr("키보드")}, {QStringLiteral("mouse"), tr("마우스")},
        {QStringLiteral("clipboard"), tr("클립보드")}, {QStringLiteral("network"), tr("연결 · 네트워크")},
        {QStringLiteral("screen"), tr("화면 전환")}};
    const QStringList on = config.logCategories().split(QLatin1Char(','), Qt::SkipEmptyParts);
    QList<std::pair<QCheckBox*, QString>> boxes;
    for (const auto& [key, label] : categories) {
        auto* check = new QCheckBox(label);
        check->setChecked(on.contains(key));
        auto* holder = new QWidget;
        auto* h = new QHBoxLayout(holder);
        h->setContentsMargins(12, 8, 12, 8);
        h->addWidget(check);
        addToCard(card, holder);
        boxes.append({check, key});
    }
    for (const auto& [box, key] : boxes) {
        connect(box, &QCheckBox::toggled, this, [this, boxes]() {
            QStringList chosen;
            for (const auto& [b, k] : boxes) {
                if (b->isChecked()) chosen << k;
            }
            m_Main.appConfig().setLogCategories(chosen.join(QLatin1Char(',')));
            m_Main.appConfig().saveSettings();
            restartSoon(false);
        });
    }

    addSection(page, tr("기록 방식"));
    QFrame* how = addCard(page);
    auto* level = new QComboBox;
    level->addItems({tr("오류"), tr("경고"), tr("알림"), tr("정보"), tr("디버그"), tr("디버그1"), tr("디버그2")});
    level->setCurrentIndex(config.logLevel());
    connect(level, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
        m_Main.appConfig().setLogLevel(index);
        m_Main.appConfig().saveSettings();
        restartSoon(false);
    });
    addToCard(how, makeRow(tr("기본 기록 수준"), tr("역할 교환 주소를 배우려면 알림 이상"), level));
    addToCard(how, makeRow(tr("기록을 파일로 저장"), QString(), makeSwitch(config.logToFile(), [this](bool on, ToggleSwitch*) {
        m_Main.appConfig().setLogToFile(on);
        m_Main.appConfig().saveSettings();
        restartSoon(false);
    })));
    auto* path = secondary(config.logFilename());
    path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* change = new QPushButton(tr("바꾸기"));
    connect(change, &QPushButton::clicked, this, [this]() {
        runOutside([this]() {
            const QString file = QFileDialog::getSaveFileName(&m_Main, tr("기록 파일 위치"),
                                                              m_Main.appConfig().logFilename(), tr("로그 파일 (*.log *.txt)"));
            if (!file.isEmpty()) {
                m_Main.appConfig().setLogFilename(file);
                m_Main.appConfig().saveSettings();
                restartSoon(false);
            }
        });
    });
    auto* pathRow = makeRow(tr("파일 위치"), QString(), change);
    static_cast<QVBoxLayout*>(pathRow->layout()->itemAt(0)->layout())->addWidget(path);
    addToCard(how, pathRow);
}

void TrayPopover::buildGeneral(QVBoxLayout* page)
{
    AppConfig& config = m_Main.appConfig();
    addSection(page, titleOf(QStringLiteral("this")));
    QFrame* nameCard = addCard(page);
    addToCard(nameCard, makeRow(tr("이 기기 이름"), tr("다른 PC의 화면 배치에 이 이름으로 나옵니다"),
        makeField(config.screenName(), 180, [this](const QString& name) {
            if (name.isEmpty() || findScreen(name) != nullptr) {
                return false;
            }
            if (Screen* own = findScreen(m_Main.appConfig().screenName())) {
                own->setName(name);
                m_Main.serverConfig().saveSettings();
            }
            m_Main.appConfig().setScreenName(name);
            m_Main.appConfig().saveSettings();
            restartSoon(false);
            return true;
        })));
#if defined(Q_OS_MAC)
    addToCard(nameCard, makeRow(tr("상단 키를 F1~F12로"), tr("이 맥이 키보드 쓰는 쪽일 때"),
        makeSwitch(config.getMacMapFunctionKeys(), [this](bool on, ToggleSwitch*) {
            m_Main.appConfig().setMacMapFunctionKeys(on);
            m_Main.appConfig().saveSettings();
            restartSoon(true);
        })));
    const int usbCount = config.macLocalInputDevice().split(QLatin1Char(','), Qt::SkipEmptyParts).size();
    auto* usb = new RowButton(Ic::Mouse, QColor(0x30, 0xb0, 0xc7), true, tr("맥에서만 쓸 USB 장치"),
                              tr("%1개").arg(usbCount), nameCard);
    connect(usb, &QAbstractButton::clicked, this, [this]() { push(QStringLiteral("usb")); });
    addToCard(nameCard, usb);
#endif

    addSection(page, tr("앱"));
    QFrame* card = addCard(page);
    addToCard(card, makeRow(tr("앱을 켜면 바로 연결 시작"), QString(), makeSwitch(config.getAutoStart(), [this](bool on, ToggleSwitch*) {
        m_Main.appConfig().setAutoStart(on);
        m_Main.appConfig().saveSettings();
    })));
    addToCard(card, makeRow(tr("앱을 켤 때 창 띄우지 않기"), QString(), makeSwitch(config.getAutoHide(), [this](bool on, ToggleSwitch*) {
        m_Main.appConfig().setAutoHide(on);
        m_Main.appConfig().saveSettings();
    })));
#if defined(Q_OS_WIN)
    auto* elevate = new QComboBox;
    elevate->addItems({tr("필요할 때"), tr("항상"), tr("사용 안 함")});
    elevate->setCurrentIndex(static_cast<int>(config.elevateMode()));
    connect(elevate, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
        m_Main.appConfig().setElevateMode(static_cast<ElevateMode>(index));
        m_Main.appConfig().saveSettings();
    });
    addToCard(card, makeRow(tr("관리자 권한으로 실행"), QString(), elevate));
#endif

    QFrame* more = addCard(page);
    const auto plain = [this, more](const QString& text, const std::function<void()>& action) {
        auto* row = new RowButton(Ic::More, QColor(), false, text, QString(), more);
        row->chevron = false;
        connect(row, &QAbstractButton::clicked, this, action);
        addToCard(more, row);
    };
    plain(tr("다시 시작"), [this]() {
        m_Main.refreshNetwork();
        m_Main.restart_cmd_app();
    });
    plain(tr("처음 설정 안내 다시 보기"), [this]() { showWizard(); });
    plain(tr("정보"), [this]() { runOutside([this]() { m_Main.on_m_pActionAbout_triggered(); }); });
}

void TrayPopover::buildAdvanced(QVBoxLayout* page)
{
    AppConfig& config = m_Main.appConfig();
    page->addWidget(secondary(tr("보통은 건드릴 필요 없습니다.")));
    addSection(page, tr("연결"));
    QFrame* net = addCard(page);
    addToCard(net, makeRow(tr("연결 포트"), tr("모든 PC가 같아야 연결됩니다"),
        makeNumberField(config.port(), 1, 65535, 70, [this](int port) {
            m_Main.appConfig().setPort(port);
            m_Main.appConfig().saveSettings();
            restartSoon(false);
        })));
    addToCard(net, makeRow(tr("네트워크 주소"), tr("비워 두면 자동"),
        makeField(config.networkInterface(), 110, [this](const QString& text) {
            m_Main.appConfig().setNetworkInterface(text);
            m_Main.appConfig().saveSettings();
            restartSoon(false);
            return true;
        })));
    addToCard(net, makeRow(tr("키보드 바꾸기 상대 주소"), tr("비워 두면 연결된 PC"),
        makeField(config.peerAddress(), 110, [this](const QString& text) {
            m_Main.appConfig().setPeerAddress(text);
            m_Main.appConfig().saveSettings();
            return true;
        })));
    addToCard(net, makeRow(tr("페어링 포트"), QString(),
        makeNumberField(config.peerLinkPort(), 1, 65535, 70, [this](int port) {
            m_Main.appConfig().setPeerLinkPort(port);
            m_Main.appConfig().saveSettings();
            m_Main.updatePeerLink();
        })));
    addToCard(net, makeRow(tr("휴대폰 포트"), QString(),
        makeNumberField(config.phonePort(), 1, 65535, 70, [this](int port) {
            m_Main.appConfig().setPhonePort(port);
            m_Main.appConfig().saveSettings();
            m_Main.updatePhoneServer();
        })));
    if (serverRole()) {
        ServerConfig& server = m_Main.serverConfig();
        addToCard(net, makeRow(tr("연결 확인 주기"), QString(), pair(
            makeSwitch(server.hasHeartbeat(), [this](bool on, ToggleSwitch*) {
                m_Main.serverConfig().haveHeartbeat(on);
                m_Main.serverConfig().saveSettings();
                restartSoon(true);
            }),
            withUnit(makeNumberField(server.heartbeat(), 500, 60000, 58, [this](int v) {
                m_Main.serverConfig().setHeartbeat(v);
                m_Main.serverConfig().saveSettings();
                restartSoon(true);
            }), QStringLiteral("ms")))));
        addToCard(net, makeRow(tr("자동으로 찾은 기기 무시"), QString(),
            makeSwitch(server.ignoreAutoConfigClient(), [this](bool on, ToggleSwitch*) {
                m_Main.serverConfig().setIgnoreAutoConfigClient(on);
                m_Main.serverConfig().saveSettings();
            })));

        addSection(page, tr("설정 파일"));
        QFrame* file = addCard(page);
        const bool external = m_Main.ui_->m_pRadioExternalConfig->isChecked();
        addToCard(file, makeRow(tr("직접 만든 설정 파일 쓰기"), tr("화면 배치 대신 파일 사용"),
            makeSwitch(external, [this](bool on, ToggleSwitch*) {
                (on ? m_Main.ui_->m_pRadioExternalConfig : m_Main.ui_->m_pRadioInternalConfig)->setChecked(true);
                m_Main.saveSettings();
                restartSoon(true);
                QTimer::singleShot(0, this, [this]() { showTop(); });
            })));
        if (external) {
            auto* browse = new QPushButton(tr("찾기"));
            connect(browse, &QPushButton::clicked, this, [this]() {
                runOutside([this]() {
                    if (m_Main.on_m_pButtonBrowseConfigFile_clicked()) {
                        m_Main.saveSettings();
                        restartSoon(true);
                        showTop();
                    }
                });
            });
            auto* row = makeRow(tr("파일"), QString(), browse);
            auto* path = secondary(m_Main.ui_->m_pLineEditConfigFile->text());
            static_cast<QVBoxLayout*>(row->layout()->itemAt(0)->layout())->addWidget(path);
            addToCard(file, row);
        }
        auto* save = new RowButton(Ic::Doc, QColor(), false, tr("화면 배치를 파일로 저장…"), QString(), file);
        connect(save, &QAbstractButton::clicked, this, [this]() {
            runOutside([this]() { m_Main.on_m_pActionSave_triggered(); });
        });
        addToCard(file, save);
    }
}

// ---------------------------------------------------------------- window
bool TrayPopover::event(QEvent* event)
{
    // spontaneous = minimizing: keep the Dock icon, the window sits there
    if ((event->type() == QEvent::Show || event->type() == QEvent::Hide) && !event->spontaneous()) {
        m_Main.showInDock(event->type() == QEvent::Show);
    }
    return QWidget::event(event);
}

void TrayPopover::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape) {
        if (m_Sheet) {
            showSheet(nullptr);
        } else {
            pop();
        }
        return;
    }
    QWidget::keyPressEvent(event);
}

void TrayPopover::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (m_Sheet) {
        m_Sheet->setGeometry(rect());
    }
}

void TrayPopover::showSheet(QWidget* card)
{
    delete m_Sheet;
    if (card == nullptr) {
        return;
    }
    auto* dim = new QWidget(this);
    dim->setObjectName(QStringLiteral("dim"));
    dim->setAttribute(Qt::WA_StyledBackground);
    dim->setGeometry(rect());
    auto* center = new QGridLayout(dim);
    center->addWidget(card, 0, 0, Qt::AlignCenter);
    m_Sheet = dim;
    dim->show();
    dim->raise();
    fadeIn(dim, 180);
}

void TrayPopover::askPlacement(const QString& screenName)
{
    showWindow();
    auto* card = new QFrame;
    card->setObjectName(QStringLiteral("sheet"));
    card->setFixedWidth(420);
    auto* v = new QVBoxLayout(card);
    v->setContentsMargins(22, 20, 22, 18);
    v->setSpacing(8);
    auto* title = new QLabel(tr("새 PC가 연결됐습니다"));
    QFont f = title->font();
    f.setBold(true);
    f.setPointSizeF(f.pointSizeF() * 1.2);
    title->setFont(f);
    v->addWidget(title);
    v->addWidget(secondary(tr("'%1' — 책상에서 %2의 어느 쪽에 있나요? 고르는 즉시 적용됩니다.")
                               .arg(screenName, titleOf(QStringLiteral("this")))));

    // neighbourDirs order in ServerConfig: right, left, up, down
    auto* grid = new QGridLayout;
    grid->setSpacing(6);
    const int current = m_Main.serverConfig().sideOfServer(screenName);
    const QStringList labels = {tr("오른쪽 →"), tr("← 왼쪽"), tr("↑ 위"), tr("↓ 아래")};
    const QList<QPoint> cells = {{2, 1}, {0, 1}, {1, 0}, {1, 2}};
    auto* group = new QButtonGroup(card);
    for (int dir = 0; dir < 4; ++dir) {
        auto* b = new QPushButton(labels[dir]);
        b->setCheckable(true);
        b->setChecked(dir == current);
        b->setMinimumSize(86, 40);
        group->addButton(b);
        grid->addWidget(b, cells[dir].y(), cells[dir].x());
        connect(b, &QPushButton::clicked, this, [this, screenName, dir]() {
            if (m_Main.serverConfig().moveNextToServer(screenName, dir)) {
                restartSoon(true);
            }
        });
    }
    auto* me = new QLabel(titleOf(QStringLiteral("this")));
    me->setAlignment(Qt::AlignCenter);
    me->setMinimumSize(86, 40);
    me->setStyleSheet(QStringLiteral("border: 2px solid palette(highlight); border-radius: 6px; font-weight: 600;"));
    grid->addWidget(me, 1, 1);
    auto* gridBox = new QHBoxLayout;
    gridBox->addStretch();
    gridBox->addLayout(grid);
    gridBox->addStretch();
    v->addSpacing(6);
    v->addLayout(gridBox);
    v->addSpacing(6);

    if (Screen* s = findScreen(screenName)) {
        using Mode = KeyboardSettingsDialog::Mode;
        const Mode mode = KeyboardSettingsDialog::modeOf(s->modifiers());
        v->addWidget(makeRow(tr("키 맞추기"), tr("이 키보드의 Command·Ctrl을 저쪽에서 어떤 키로 쓸지"),
            makeSegmented({tr("키 위치대로"), tr("키 이름대로")}, mode == Mode::ByName ? 1 : 0,
                          [this, screenName](int index) {
                if (Screen* target = findScreen(screenName)) {
                    target->modifiers() = KeyboardSettingsDialog::preset(index == 0 ? Mode::ByPosition : Mode::ByName);
                    m_Main.serverConfig().saveSettings();
                    restartSoon(true);
                }
            })));
    }

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(secondary(tr("나중에 화면 배치에서 끌어서 바꿀 수도 있습니다.")), 1);
    auto* done = new QPushButton(tr("완료"));
    done->setDefault(true);
    connect(done, &QPushButton::clicked, this, [this]() {
        showSheet(nullptr);
        rebuildNav();
        showTop();
    });
    buttons->addWidget(done);
    v->addSpacing(6);
    v->addLayout(buttons);
    showSheet(card);
}

void TrayPopover::showWizard()
{
    auto* card = new QFrame;
    card->setObjectName(QStringLiteral("sheet"));
    card->setFixedWidth(480);
    auto* v = new QVBoxLayout(card);
    v->setContentsMargins(26, 24, 26, 20);
    v->setSpacing(10);
    const auto heading = [v](const QString& text, const QString& sub) {
        auto* title = new QLabel(text);
        QFont f = title->font();
        f.setBold(true);
        f.setPointSizeF(f.pointSizeF() * 1.35);
        title->setFont(f);
        title->setWordWrap(true);
        v->addWidget(title);
        v->addWidget(secondary(sub));
    };
    const auto finish = [this]() {
        m_Main.appConfig().setSetupDone(true);
        m_Main.saveSettings();
        m_Main.appConfig().saveSettings();
        showSheet(nullptr);
        m_Main.refreshNetwork();
        m_Main.start_cmd_app();
        m_Stack = {QStringLiteral("home")};
        rebuildNav();
        showTop();
    };
    const auto big = [](const QString& text) {
        auto* b = new QPushButton(text);
        b->setProperty("big", true);
        b->setMinimumHeight(64);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };

#if defined(Q_OS_MAC)
    heading(tr("이 맥에서 키보드를 쓰나요?"), tr("나중에 언제든 연결 화면에서 바꿀 수 있습니다."));
#else
    heading(tr("이 PC에서 키보드를 쓰나요?"), tr("나중에 언제든 연결 화면에서 바꿀 수 있습니다."));
#endif
    auto* yes = big(tr("네, 이 키보드를 같이 씁니다\n다른 PC를 이 키보드·마우스로 조작"));
    auto* no = big(tr("아니요, 받기만 합니다\n다른 PC의 키보드·마우스로 이 PC를 조작"));
    v->addWidget(yes);
    v->addWidget(no);
    auto* skip = new QPushButton(tr("건너뛰기"));
    skip->setFlat(true);
    connect(skip, &QPushButton::clicked, this, [this]() {
        m_Main.appConfig().setSetupDone(true);
        m_Main.appConfig().saveSettings();
        showSheet(nullptr);
    });
    auto* skipRow = new QHBoxLayout;
    skipRow->addStretch();
    skipRow->addWidget(skip);
    v->addLayout(skipRow);

    connect(yes, &QPushButton::clicked, this, [this, finish, heading, v, yes, no, skip]() {
        m_Main.setServerMode(true);
        yes->hide();
        no->hide();
        skip->hide();
        QLayoutItem* first;
        while ((first = v->takeAt(0)) != nullptr) {
            if (first->widget()) first->widget()->deleteLater();
            delete first;
        }
        heading(tr("준비됐습니다"), tr("다른 PC에서 InputLeafPlus를 켜고 '받기만 합니다'를 고르세요. "
                                       "같은 네트워크면 저절로 찾고, 못 찾으면 이 주소를 넣으면 됩니다."));
        const QString address = firstAddress(m_Main.getIPAddresses());
        auto* ip = new QPushButton(address);
        ip->setFlat(true);
        QFont f = ip->font();
        f.setPointSizeF(f.pointSizeF() * 1.6);
        f.setBold(true);
        ip->setFont(f);
        ip->setToolTip(tr("눌러서 복사"));
        connect(ip, &QPushButton::clicked, ip, [ip, address]() {
            QGuiApplication::clipboard()->setText(address);
            ip->setText(QObject::tr("복사됨"));
            QTimer::singleShot(1500, ip, [ip, address]() { ip->setText(address); });
        });
        v->addWidget(ip, 0, Qt::AlignCenter);
        auto* go = new QPushButton(tr("켜고 시작"));
        go->setDefault(true);
        connect(go, &QPushButton::clicked, this, finish);
        v->addWidget(go, 0, Qt::AlignRight);
    });
    connect(no, &QPushButton::clicked, this, [this, finish, heading, v, yes, no, skip]() {
        m_Main.setServerMode(false);
        yes->hide();
        no->hide();
        skip->hide();
        QLayoutItem* first;
        while ((first = v->takeAt(0)) != nullptr) {
            if (first->widget()) first->widget()->deleteLater();
            delete first;
        }
        heading(tr("키보드 쓰는 PC에 연결"), tr("키보드 쓰는 PC에서 먼저 InputLeafPlus를 켜 두세요. "
                                              "같은 네트워크면 자동으로 찾습니다."));
        auto* autoFind = new QPushButton(tr("자동으로 찾아 연결"));
        autoFind->setDefault(true);
        connect(autoFind, &QPushButton::clicked, this, [this, finish]() {
            m_Main.ui_->m_pCheckBoxAutoConfig->setChecked(true);   // may refuse without Bonjour
            if (m_Main.ui_->m_pCheckBoxAutoConfig->isChecked()) {
                finish();
            }
        });
        v->addWidget(autoFind);
        auto* row = new QHBoxLayout;
        auto* host = new QLineEdit;
        host->setPlaceholderText(tr("또는 주소 입력 (키보드 쓰는 PC 화면에 보임)"));
        auto* connectTo = new QPushButton(tr("이 주소로 연결"));
        connect(connectTo, &QPushButton::clicked, this, [this, finish, host]() {
            if (host->text().trimmed().isEmpty()) {
                host->setFocus();
                return;
            }
            m_Main.ui_->m_pCheckBoxAutoConfig->setChecked(false);
            m_Main.ui_->m_pLineEditHostname->setText(host->text().trimmed());
            finish();
        });
        connect(host, &QLineEdit::returnPressed, connectTo, &QPushButton::click);
        row->addWidget(host, 1);
        row->addWidget(connectTo);
        v->addLayout(row);
    });
    showSheet(card);
}
