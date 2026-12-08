/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#pragma once

#include <QPointer>
#include <QStringList>
#include <QWidget>

#include <functional>

class MainWindow;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QTimer;
class QVBoxLayout;
class Screen;

// The app's window, laid out like macOS System Settings: a menu of every section on the left
// (connection, each connected PC, then the settings), the chosen section on the right. Pages are
// rebuilt from MainWindow/AppConfig/ServerConfig whenever they are shown, and every control
// applies its change right away.
class TrayPopover : public QWidget
{
    Q_OBJECT

public:
    explicit TrayPopover(MainWindow& mainWindow);

    void toggle();       // tray click
    void showWindow();   // opens on the connection page unless it is already open
    // connection or mouse position changed: refreshes the menu and the connection page only, so a
    // field being edited on another page keeps its text
    void refresh();
    // a PC the layout didn't know was just put next to this one: ask where it really sits
    void askPlacement(const QString& screenName);

protected:
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void select(const QString& section);   // a menu item: replaces the page, fades it in
    void push(const QString& page);        // a sub page (e.g. fixes), slides in with a back button
    void pop();
    void showTop(int direction = 0);   // 1 = pushed, -1 = popped: slides; 0 = in place
    void slide(const QPixmap& from, const QPixmap& to, int direction);
    static void fadeIn(QWidget* widget, int ms);
    void rebuildNav();
    QString peerAddress() const;   // the keyboard PC a client uses; empty while auto-find is still looking
    void showSheet(QWidget* card);   // a card over a dimmed window; nullptr closes it
    void showWizard();
    // after the click handler returns: dialogs opened from it may rebuild the page that holds it
    void runOutside(const std::function<void()>& action);
    void restartSoon(bool serverOnly);

    QWidget* buildPage(const QString& page);
    void buildHome(QVBoxLayout* page);
    void buildPeer(QVBoxLayout* page, const QString& screenName);
    void buildFixes(QVBoxLayout* page, const QString& screenName);
    void buildTab(QVBoxLayout* page);
    void buildUsb(QVBoxLayout* page);
    void buildLayout(QVBoxLayout* page);
    void buildHotkeys(QVBoxLayout* page);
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
    void addRoleCard(QVBoxLayout* page);

    MainWindow& m_Main;
    QWidget* m_Nav = nullptr;
    QPushButton* m_Back = nullptr;
    QLabel* m_Title = nullptr;
    QScrollArea* m_Scroll = nullptr;
    QStringList m_Stack;   // [section, sub page...]
    bool m_Placed = false;
    bool m_WizardShown = false;
    QPointer<QWidget> m_Slide;   // the cover playing a page slide, if any
    QPointer<QWidget> m_Sheet;   // the dimmed overlay holding a sheet or the first-run guide
    QTimer* m_RestartTimer = nullptr;
    bool m_RestartServerOnly = true;
    bool m_RefreshPending = false;
};
