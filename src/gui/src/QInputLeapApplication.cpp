/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2012-2016 Symless Ltd.
 * Copyright (C) 2008 Volker Lanz (vl@fidra.de)
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 *
 * This package is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "QInputLeapApplication.h"
#include "MainWindow.h"

#include <QtCore>
#include <QtGui>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QLabel>
#include <QSlider>

QInputLeapApplication* QInputLeapApplication::s_Instance = nullptr;

QInputLeapApplication::QInputLeapApplication(int& argc, char** argv) :
    QApplication(argc, argv)
{
    s_Instance = this;
    installEventFilter(this);
}

static bool isWheelGuarded(const QWidget* w)
{
    return qobject_cast<const QAbstractSpinBox*>(w) || qobject_cast<const QComboBox*>(w) ||
           qobject_cast<const QSlider*>(w);
}

bool QInputLeapApplication::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Polish) {
        auto* w = qobject_cast<QWidget*>(watched);
        // WheelFocus lets a wheel pass focus the control before any filter runs.
        if (w && isWheelGuarded(w) && w->focusPolicy() == Qt::WheelFocus)
            w->setFocusPolicy(Qt::StrongFocus);
        // Theme-aware gray for helper text (QSS palette(placeholder-text) needs Qt > 6.6).
        if (auto* label = qobject_cast<QLabel*>(watched); label && label->property("secondary").toBool())
            label->setForegroundRole(QPalette::PlaceholderText);
    } else if (event->type() == QEvent::Wheel) {
        auto* w = qobject_cast<QWidget*>(watched);
        // The widget itself or its direct parent (a spinbox/combo line edit); not further up,
        // so an open combo popup list still scrolls.
        QWidget* control = w && isWheelGuarded(w) ? w
                         : w && !w->isWindow() && isWheelGuarded(w->parentWidget()) ? w->parentWidget()
                         : nullptr;
        if (control && !control->hasFocus()) {
            // Ignored + filtered: Qt hands the wheel on to the parent, so the page still scrolls.
            event->ignore();
            return true;
        }
    }
    return QApplication::eventFilter(watched, event);
}

QInputLeapApplication::~QInputLeapApplication() = default;

void QInputLeapApplication::commitData(QSessionManager&)
{
    const auto all_topLevelWidgets = topLevelWidgets();
    for (QWidget* widget : all_topLevelWidgets) {
        MainWindow* mainWindow = qobject_cast<MainWindow*>(widget);
        if (mainWindow)
            mainWindow->saveSettings();
    }
}

QInputLeapApplication* QInputLeapApplication::getInstance()
{
    return s_Instance;
}

void QInputLeapApplication::switchTranslator(QString lang)
{
    if (translator_) {
        removeTranslator(translator_.get());
        translator_.reset();
    }

    if (qt_translator_) {
        removeTranslator(qt_translator_.get());
        qt_translator_.reset();
    }

    lang = QStringLiteral("ko");
    qt_translator_ = std::make_unique<QTranslator>();
    QResource qtLocale(QStringLiteral(":/translations/qtbase_ko.qm"));
    if (qtLocale.isValid() && qt_translator_->load(qtLocale.data(), qtLocale.size())) {
        installTranslator(qt_translator_.get());
    }

    QResource locale(":/res/lang/gui_" + lang + ".qm");
    translator_ = std::make_unique<QTranslator>();
    std::ignore = translator_->load(locale.data(), locale.size());
    installTranslator(translator_.get());
}

void QInputLeapApplication::setTranslator(QTranslator* translator)
{
    translator_.reset(translator);
    installTranslator(translator_.get());
}
