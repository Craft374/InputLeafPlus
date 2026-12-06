/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#pragma once

#include <QRect>
#include <QStringList>
#include <QWidget>

#include <functional>

class MainWindow;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QScrollArea;
class QTimer;
class QVBoxLayout;
class Screen;

// The window a tray click opens: a pinned bar (back + title) over one page at a time. Pages are
// rebuilt from MainWindow/AppConfig/ServerConfig whenever they are shown, and every control
// applies its change right away.
class TrayPopover : public QWidget
{
    Q_OBJECT

public:
    explicit TrayPopover(MainWindow& mainWindow);

    void toggle(const QRect& iconGeometry);
    void showAt(const QRect& iconGeometry);   // opens on the home page
    // connection or mouse position changed: refreshes the bar and the home page only, so a field
    // being edited on another page keeps its text
    void refresh();

protected:
    void paintEvent(QPaintEvent* event) override;
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void push(const QString& page);
    void pop();
    void showTop();
    void rebuildBar();
    void place();
    void hideNow();
    // hides the popover first: dialogs and message boxes must not sit behind it
    void runOutside(const std::function<void()>& action);
    void restartSoon(bool serverOnly);

    QWidget* buildPage(const QString& page);
    void buildHome(QVBoxLayout* page);
    void buildThisDevice(QVBoxLayout* page);
    void buildPeer(QVBoxLayout* page, const QString& screenName);
    void buildFixes(QVBoxLayout* page, const QString& screenName);
    void buildTab(QVBoxLayout* page);
    void buildUsb(QVBoxLayout* page);
    void buildSettings(QVBoxLayout* page);
    void buildLayout(QVBoxLayout* page);
    void buildGame(QVBoxLayout* page);
    void buildClipboard(QVBoxLayout* page);
    void buildPhone(QVBoxLayout* page);
    void buildPairing(QVBoxLayout* page);
    void buildLog(QVBoxLayout* page);
    void buildGeneral(QVBoxLayout* page);
    void buildAdvanced(QVBoxLayout* page);

    QString titleOf(const QString& page) const;
    // looked up on every use: a swap or the layout dialog replaces the screen list
    Screen* findScreen(const QString& name);
    bool serverRole() const;
    bool serverOnlyNotice(QVBoxLayout* page);

    MainWindow& m_Main;
    QWidget* m_Bar = nullptr;
    QScrollArea* m_Scroll = nullptr;
    QStringList m_Stack;
    QRect m_Icon;
    qint64 m_HiddenAt = 0;
    QTimer* m_RestartTimer = nullptr;
    bool m_RestartServerOnly = true;
};
