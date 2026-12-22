/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeafPlus Developers
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#pragma once

#include <QMap>
#include <QPointer>
#include <QVariant>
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

// The app's window. Home: a picture of which PCs are joined, start/stop, this PC's role and address
// and the switches used often. Everything set up once (layout, hotkeys, ...) is behind 설정, which
// takes home's place and has its own tabs. Pages are rebuilt from MainWindow/AppConfig/ServerConfig
// whenever they are shown. Settings that need a reconnect are collected in a bar at the bottom and
// applied (or undone) together.
class TrayPopover : public QWidget
{
    Q_OBJECT

public:
    explicit TrayPopover(MainWindow& mainWindow);

    void toggle();       // tray click
    void showWindow();   // opens on home unless it is already open
    // connection or mouse position changed: refreshes home only, so a field being edited in the
    // settings keeps its text
    void refresh();
    // a PC the layout didn't know was just put next to this one: ask where it really sits
    void askPlacement(const QString& screenName);
    // the core is starting with the settings as they are now: what 되돌리기 goes back to
    void coreStarted();
    // these were just saved and are not connection settings: 되돌리기 leaves them alone
    void keepOnUndo(const QStringList& keys);

protected:
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void select(const QString& section);   // a tab: replaces the page
    void push(const QString& page);        // a sub page (e.g. fixes), slides in with a back button
    void pop();                            // back: to the tab, from a tab to home
    void openSettings(bool open);
    void showTop(int direction = 0);   // 1 = pushed, -1 = popped: slides; 0 = in place
    void slide(const QPixmap& from, const QPixmap& to, int direction);
    static void fadeIn(QWidget* widget, int ms);
    void applyLook();    // colours for light or dark
    void rebuildTop();   // home and the settings tabs
    QStringList sections() const;
    QString peerAddress() const;   // the keyboard PC a client uses; empty while auto-find is still looking
    void showSheet(QWidget* card);   // a card over a dimmed window; nullptr closes it
    void confirm(const QString& title, const QString& text, const QString& ok, const std::function<void()>& yes);
    void showWizard();
    void finishGuide();
    // after the click handler returns: dialogs opened from it may rebuild the page that holds it
    void runOutside(const std::function<void()>& action);
    // a setting that needs a reconnect changed: counted in the bottom bar until 적용
    void markChanged(bool serverOnly);
    void applyPending();
    void undoPending();
    void updateApplyBar();
    void setRole(bool server);
    void connectTo(const QString& host, QLabel* error);
    QStringList removedScreens() const;
    void removeScreen(const QString& name);   // and never add it again by itself
    void setRemovedScreens(const QStringList& names);

    QWidget* buildPage(const QString& page);
    void buildStage(QVBoxLayout* stage);
    void buildControls(QVBoxLayout* box);
    void buildFooter(QHBoxLayout* bar);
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
    void useCode(const QString& code);
    void checkPeer(QLabel* status, bool first);
    void buildLog(QVBoxLayout* page);
    void buildGeneral(QVBoxLayout* page);
    void buildAdvanced(QVBoxLayout* page);

    QString titleOf(const QString& page) const;
    // looked up on every use: a swap or the layout dialog replaces the screen list
    Screen* findScreen(const QString& name);
    bool serverRole() const;
    bool serverOnlyNotice(QVBoxLayout* page);

    MainWindow& m_Main;
    bool m_Dark = false;   // what applyLook() last used
    QWidget* m_Home = nullptr;
    QWidget* m_Stage = nullptr;   // these three are rebuilt by rebuildTop()
    QWidget* m_Controls = nullptr;
    QWidget* m_Footer = nullptr;
    QWidget* m_Settings = nullptr;
    QWidget* m_Header = nullptr;   // back + title
    QWidget* m_Tabs = nullptr;     // hidden on a sub page
    QPushButton* m_Back = nullptr;
    QLabel* m_Title = nullptr;
    QScrollArea* m_Scroll = nullptr;
    QWidget* m_ApplyBar = nullptr;
    QLabel* m_ApplyText = nullptr;
    QStringList m_Stack;   // [tab, sub page...]
    QString m_LayoutSelected;   // the PC picked in the layout tab
    bool m_Placed = false;
    bool m_WizardShown = false;
    QPointer<QWidget> m_Slide;   // the cover playing a page slide, if any
    QPointer<QWidget> m_Sheet;   // the dimmed overlay holding a sheet or the first-run guide
    QTimer* m_RestartTimer = nullptr;   // the new-PC sheet: moves restart once the clicking stops
    int m_Pending = 0;
    bool m_PendingServerOnly = true;
    QMap<QString, QVariant> m_Applied;   // every setting as the running core got it
    bool m_RefreshPending = false;
};
