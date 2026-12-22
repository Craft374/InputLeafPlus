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

#include <algorithm>
#include <atomic>
#include <iostream>
#include <thread>
#include <tuple>

#include "MainWindow.h"
#include "TrayPopover.h"
#include "ui_MainWindow.h"

#include "AboutDialog.h"
#if defined(Q_OS_MAC) || defined(Q_OS_WIN)
#include "FileClip.h"
#endif
#include "ScreenName.h"
#include "ServerConfigDialog.h"
#include "SettingsDialog.h"
#include "ZeroconfService.h"
#include "PhoneServer.h"
#include "TabBridge.h"
#include "QUtility.h"
#include "common/DataDirectories.h"
#include "common/common.h"
#if defined(Q_OS_MAC)
#include "platform/OSXInputSourceHotKey.h"
#endif

#include <QtCore>
#include <QtGui>
#include <QtNetwork>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QFileDialog>
#include <QDesktopServices>
#include <QRegularExpression>

#if defined(Q_OS_MAC)
#include <ApplicationServices/ApplicationServices.h>
#endif

#if defined(Q_OS_WIN)
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <Shellapi.h>
#endif

namespace {

static const QString allFilesFilter(QObject::tr("모든 파일 (*.*)"));
#if defined(Q_OS_WIN)
static const char APP_CONFIG_NAME[] = "input-leap.sgc";
static const QString APP_CONFIG_FILTER(QObject::tr("InputLeafPlus 설정 (*.sgc)"));
static const char bonjourDownloadUrl[] = "https://support.apple.com/kb/DL999";
#else
static const char APP_CONFIG_NAME[] = "input-leap.conf";
static const QString APP_CONFIG_FILTER(QObject::tr("InputLeafPlus 설정 (*.conf)"));
#endif
static const QString APP_CONFIG_OPEN_FILTER(APP_CONFIG_FILTER + ";;" + allFilesFilter);
static const QString APP_CONFIG_SAVE_FILTER(APP_CONFIG_FILTER);

#if defined(Q_OS_WIN)
constexpr wchar_t WINDOWS_SERVICE_NAME[] = L"InputLeap";

bool queryWindowsServiceState(DWORD& state, DWORD& error)
{
    state = SERVICE_STOPPED;
    error = ERROR_SUCCESS;

    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (manager == nullptr) {
        error = GetLastError();
        return false;
    }

    SC_HANDLE service = OpenServiceW(manager, WINDOWS_SERVICE_NAME, SERVICE_QUERY_STATUS);
    if (service == nullptr) {
        error = GetLastError();
        CloseServiceHandle(manager);
        return false;
    }

    SERVICE_STATUS_PROCESS status{};
    DWORD bytesNeeded = 0;
    const BOOL queried = QueryServiceStatusEx(
        service, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&status),
        sizeof(status), &bytesNeeded);
    if (queried) {
        state = status.dwCurrentState;
    }
    else {
        error = GetLastError();
    }

    CloseServiceHandle(service);
    CloseServiceHandle(manager);
    return queried != FALSE;
}

bool waitForWindowsServiceState(DWORD expectedState, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    do {
        DWORD state = SERVICE_STOPPED;
        DWORD error = ERROR_SUCCESS;
        if (queryWindowsServiceState(state, error)) {
            if (state == expectedState) {
                return true;
            }
        }
        else if (error == ERROR_SERVICE_DOES_NOT_EXIST) {
            return expectedState == SERVICE_STOPPED;
        }
        QThread::msleep(100);
    } while (timer.elapsed() < timeoutMs);

    return false;
}

bool startWindowsServiceDirectly(DWORD& error)
{
    error = ERROR_SUCCESS;
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (manager == nullptr) {
        error = GetLastError();
        return false;
    }

    SC_HANDLE service = OpenServiceW(
        manager, WINDOWS_SERVICE_NAME, SERVICE_QUERY_STATUS | SERVICE_START);
    if (service == nullptr) {
        error = GetLastError();
        CloseServiceHandle(manager);
        return false;
    }

    const BOOL started = StartServiceW(service, 0, nullptr);
    if (!started) {
        error = GetLastError();
    }

    CloseServiceHandle(service);
    CloseServiceHandle(manager);
    return started != FALSE || error == ERROR_SERVICE_ALREADY_RUNNING;
}

bool stopWindowsServiceDirectly(DWORD& error)
{
    error = ERROR_SUCCESS;
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (manager == nullptr) {
        error = GetLastError();
        return false;
    }

    SC_HANDLE service = OpenServiceW(
        manager, WINDOWS_SERVICE_NAME, SERVICE_QUERY_STATUS | SERVICE_STOP);
    if (service == nullptr) {
        error = GetLastError();
        CloseServiceHandle(manager);
        return error == ERROR_SERVICE_DOES_NOT_EXIST;
    }

    SERVICE_STATUS status{};
    const BOOL stopped = ControlService(service, SERVICE_CONTROL_STOP, &status);
    if (!stopped) {
        error = GetLastError();
    }

    CloseServiceHandle(service);
    CloseServiceHandle(manager);
    return stopped != FALSE || error == ERROR_SERVICE_NOT_ACTIVE;
}

bool runElevated(const QString& executable, const QString& parameters)
{
    SHELLEXECUTEINFOW executeInfo{};
    executeInfo.cbSize = sizeof(executeInfo);
    executeInfo.fMask = SEE_MASK_NOCLOSEPROCESS;
    executeInfo.hwnd = nullptr;
    executeInfo.lpVerb = L"runas";
    executeInfo.lpFile = reinterpret_cast<LPCWSTR>(executable.utf16());
    executeInfo.lpParameters = reinterpret_cast<LPCWSTR>(parameters.utf16());
    executeInfo.nShow = SW_HIDE;

    if (!ShellExecuteExW(&executeInfo)) {
        return false;
    }

    const DWORD waitResult = WaitForSingleObject(executeInfo.hProcess, 30000);
    DWORD exitCode = 1;
    if (waitResult == WAIT_OBJECT_0) {
        GetExitCodeProcess(executeInfo.hProcess, &exitCode);
    }
    CloseHandle(executeInfo.hProcess);
    return waitResult == WAIT_OBJECT_0 && exitCode == 0;
}

bool runElevatedServiceCommand(const wchar_t* command)
{
    wchar_t systemDirectory[MAX_PATH]{};
    if (GetSystemDirectoryW(systemDirectory, MAX_PATH) == 0) {
        return false;
    }

    return runElevated(
        QDir::toNativeSeparators(QString::fromWCharArray(systemDirectory) +
                                 QStringLiteral("/sc.exe")),
        QStringLiteral("%1 InputLeap").arg(QString::fromWCharArray(command)));
}

// The installer only opens the default port (24800) and the service shows no firewall prompt, so
// a Windows PC acting as server with another port is unreachable. Opens it once (one UAC prompt).
void ensureServerFirewallRule(int port)
{
    wchar_t systemDirectory[MAX_PATH]{};
    if (GetSystemDirectoryW(systemDirectory, MAX_PATH) == 0) {
        return;
    }
    const QString netsh = QDir::toNativeSeparators(QString::fromWCharArray(systemDirectory) +
                                                   QStringLiteral("/netsh.exe"));
    const QString name = QStringLiteral("InputLeafPlus server %1").arg(port);
    if (QProcess::execute(netsh, {QStringLiteral("advfirewall"), QStringLiteral("firewall"),
                                  QStringLiteral("show"), QStringLiteral("rule"),
                                  QStringLiteral("name=") + name}) == 0) {
        return;   // already there
    }
    runElevated(netsh, QStringLiteral("advfirewall firewall add rule name=\"%1\" protocol=TCP dir=in "
                                      "localport=%2 action=allow profile=any").arg(name).arg(port));
}

// the daemon that ships next to this executable
QString daemonPath()
{
    return QDir::toNativeSeparators(QCoreApplication::applicationDirPath() +
                                    QStringLiteral("/input-leapd.exe"));
}

// false if the service is missing or still points at another copy of the daemon
// (e.g. a previous installation), which would run stale code.
bool windowsServiceUsesOurDaemon()
{
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (manager == nullptr) {
        return false;
    }

    SC_HANDLE service = OpenServiceW(manager, WINDOWS_SERVICE_NAME, SERVICE_QUERY_CONFIG);
    if (service == nullptr) {
        CloseServiceHandle(manager);
        return false;
    }

    DWORD bytesNeeded = 0;
    QueryServiceConfigW(service, nullptr, 0, &bytesNeeded);
    QByteArray buffer(static_cast<int>(bytesNeeded), 0);
    auto* config = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buffer.data());

    bool matches = false;
    if (bytesNeeded != 0 &&
        QueryServiceConfigW(service, config, bytesNeeded, &bytesNeeded)) {
        // the stored path may be quoted and followed by arguments
        matches = QString::fromWCharArray(config->lpBinaryPathName)
                      .contains(daemonPath(), Qt::CaseInsensitive);
    }

    CloseServiceHandle(service);
    CloseServiceHandle(manager);
    return matches;
}

// registering a service needs administrator rights, so the daemon does it for
// us in a separate elevated process. it also starts the service afterwards.
bool installWindowsService()
{
    DWORD state = SERVICE_STOPPED;
    DWORD error = ERROR_SUCCESS;
    if (queryWindowsServiceState(state, error) && state != SERVICE_STOPPED) {
        if (!stopWindowsServiceDirectly(error) && error == ERROR_ACCESS_DENIED) {
            runElevatedServiceCommand(L"stop");
        }
        waitForWindowsServiceState(SERVICE_STOPPED, 30000);
    }

    return runElevated(daemonPath(), QStringLiteral("/install")) &&
           waitForWindowsServiceState(SERVICE_RUNNING, 30000);
}

bool ensureWindowsServiceRunning()
{
    if (!windowsServiceUsesOurDaemon()) {
        return installWindowsService();
    }

    DWORD state = SERVICE_STOPPED;
    DWORD error = ERROR_SUCCESS;
    if (!queryWindowsServiceState(state, error)) {
        return false;
    }
    if (state == SERVICE_RUNNING) {
        return true;
    }
    if (state == SERVICE_START_PENDING) {
        return waitForWindowsServiceState(SERVICE_RUNNING, 30000);
    }
    if (state == SERVICE_STOP_PENDING &&
        !waitForWindowsServiceState(SERVICE_STOPPED, 30000)) {
        return false;
    }

    if (!startWindowsServiceDirectly(error)) {
        if (error != ERROR_ACCESS_DENIED || !runElevatedServiceCommand(L"start")) {
            return false;
        }
    }
    return waitForWindowsServiceState(SERVICE_RUNNING, 30000);
}
#endif

const char* icon_file_for_connection_state(AppConnectionState state)
{
#if defined(Q_OS_MAC)
    switch (state) {
        default:
        case AppConnectionState::DISCONNECTED: return ":/res/icons/128x128/input-leap-disconnected-mask.png";
        case AppConnectionState::CONNECTING:   return ":/res/icons/128x128/input-leap-disconnected-mask.png";
        case AppConnectionState::CONNECTED:    return ":/res/icons/128x128/input-leap-connected-mask.png";
        case AppConnectionState::TRANSFERRING: return ":/res/icons/128x128/input-leap-transfering-mask.png";
    }
#else
    switch (state) {
        default:
        case AppConnectionState::DISCONNECTED: return ":/res/icons/128x128/input-leap-disconnected.png";
        case AppConnectionState::CONNECTING:   return ":/res/icons/128x128/input-leap-disconnected.png";
        case AppConnectionState::CONNECTED:    return ":/res/icons/128x128/input-leap-connected.png";
        case AppConnectionState::TRANSFERRING: return ":/res/icons/128x128/input-leap-transfering.png";
    }
#endif
}

const char* icon_name_for_connection_state(AppConnectionState state)
{
    switch (state) {
        default:
        case AppConnectionState::DISCONNECTED: return "input-leap-disconnected";
        case AppConnectionState::CONNECTING: return "input-leap-disconnected";
        case AppConnectionState::CONNECTED: return "input-leap-connected";
        case AppConnectionState::TRANSFERRING: return "input-leap-transfering";
    }
}

static const char* APP_LARGE_ICON = ":/res/icons/256x256/input-leap.png";

} // namespace

MainWindow::MainWindow(QSettings& settings, AppConfig& appConfig) :
    ui_{std::make_unique<Ui::MainWindow>()},
    m_Settings(settings),
    m_AppConfig(&appConfig),
    cmd_app_process_(nullptr),
    m_ServerConfig(&m_Settings, 5, 3, m_AppConfig->screenName(), this),
    m_pTempConfigFile(nullptr),
    m_pTrayIcon(nullptr),
    m_pTrayIconMenu(nullptr),
    m_AlreadyHidden(false),
    m_pMenuBar(nullptr),
    main_menu_(nullptr),
    m_pMenuHelp(nullptr),
    m_pZeroconfService(nullptr),
    m_SuppressAutoConfigWarning(false),
    m_SuppressEmptyServerWarning(false),
    m_ExpectedRunningState(kStopped),
    m_pLogWindow(new LogWindow(nullptr))
{
    // explicitly unset DeleteOnClose so the window can be show and hidden
    // repeatedly until InputLeap is finished
    setAttribute(Qt::WA_DeleteOnClose, false);
    // mark the windows as sort of "dialog" window so that tiling window
    // managers will float it by default (X11)
    setAttribute(Qt::WA_X11NetWmWindowTypeDialog, true);

    ui_->setupUi(this);
    m_pPhoneServer = new PhoneServer(this);
    m_pPhoneServer->setInfoProvider([this]() {
        return QJsonObject{
            {QStringLiteral("name"), getScreenName()},
            {QStringLiteral("role"), app_role() == AppRole::Server ? QStringLiteral("server") : QStringLiteral("client")}};
    });
    m_pTabBridge = new TabBridge(this);
    connect(m_pTabBridge, &TabBridge::status, this, [this](const QString& message, bool ok) {
        if (ok) {
            appendLogInfo(message);
        } else {
            appendLogError(message);
        }
        if (m_pTrayIcon) {
            m_pTrayIcon->showMessage(tr("갤럭시 탭"), message,
                                     ok ? QSystemTrayIcon::Information : QSystemTrayIcon::Warning);
        }
    });
    m_pPeerLink = new PeerLink(this);
    m_pPeerLink->setHandler([this](const peerlink::SwapRequest& request) { return handleSwapRequest(request); });
#if defined(Q_OS_MAC) || defined(Q_OS_WIN)
    m_pFileClip = new FileClip([this] {   // no parent: the destructor needs it gone at the right moment
        return fileclip::Peer{peerHosts(), static_cast<quint16>(this->appConfig().peerLinkPort()),
                              this->appConfig().peerLinkEnabled() ? m_pPeerLink->pairingKey() : QByteArray()};
    });
    m_pPeerLink->setFileHandler([this](QTcpSocket* socket, const QByteArray& session, const QByteArray& id) {
        m_pFileClip->serve(socket, session, id);
    });
    connect(m_pFileClip, &FileClip::reached, this, [this](const QString& host) {
        if (this->appConfig().peerAddress() != host) {
            this->appConfig().setPeerAddress(host);
            this->appConfig().saveSettings();
            if (m_pPopover) {
                m_pPopover->keepOnUndo({QStringLiteral("peerAddress")});
            }
        }
    });
    connect(m_pFileClip, &FileClip::notice, this, [this](const QString& text, bool popup) {
        appendLogInfo(text);
        if (popup && m_pTrayIcon) {
            m_pTrayIcon->showMessage(tr("파일 복사"), text, QSystemTrayIcon::Information);
        }
    });
#endif
#if !defined(Q_OS_MAC) && !defined(Q_OS_WIN)
    ui_->m_pButtonQuit->hide();
#endif
    setWindowIcon(QIcon(APP_LARGE_ICON));
    createMenuBar();
    loadSettings();
    initConnections();

    ui_->m_pLabelScreenName->setText(getScreenName());
    ui_->m_pLabelIpAddresses->setText(getIPAddresses());
    updateStatusTitle();
    connect(ui_->m_pButtonCopyIp, &QPushButton::clicked, this, [this]() {
        // the label is HTML with the likely address in bold; copy just that one address
        const QString text = ui_->m_pLabelIpAddresses->text();
        const int bold = text.indexOf(QLatin1String("<b>"));
        const QString ip = bold >= 0 ? text.mid(bold + 3).section(QLatin1String("</b>"), 0, 0)
                                     : text.section(QLatin1String(", "), 0, 0);
        QGuiApplication::clipboard()->setText(ip);
        ui_->m_pButtonCopyIp->setText(tr("복사됨"));
        QTimer::singleShot(1500, ui_->m_pButtonCopyIp, [this]() { ui_->m_pButtonCopyIp->setText(tr("복사")); });
    });
    // wifi/router changes while the app stays open: otherwise Bonjour keeps announcing the old IP
    auto* ipWatch = new QTimer(this);
    connect(ipWatch, &QTimer::timeout, this, [this]() {
        if (getIPAddresses() != ui_->m_pLabelIpAddresses->text()) {
            refreshNetwork();
        }
    });
    ipWatch->start(5000);

#if defined(Q_OS_WIN)
    if (appConfig.processMode() == Service && !ensureWindowsServiceRunning()) {
        appendLogError(QStringLiteral("could not start the InputLeafPlus service"));
    }

    // ipc must always be enabled, so that we can disable command when switching to desktop mode.
    connect(&m_IpcClient, &IpcClient::readLogLine, this, &MainWindow::appendLogRaw);
    connect(&m_IpcClient, &IpcClient::errorMessage, this, &MainWindow::appendLogError);
    connect(&m_IpcClient, &IpcClient::infoMessage, this, &MainWindow::appendLogInfo);
    m_IpcClient.connectToHost();

    // sign-out / shut down: the service outlives this app (Fast Startup even keeps it through
    // power-off) and would keep connecting without it
    connect(qApp, &QGuiApplication::commitDataRequest, this, [this]() {
        if (this->appConfig().processMode() == Service) {
            m_IpcClient.sendCommand(QString(), this->appConfig().elevateMode());
            m_IpcClient.flush();
        }
    });
#endif

    // change default size based on os
#if defined(Q_OS_MAC)
    resize(720, 550);
    setMinimumSize(720, 0);
#elif defined(Q_OS_LINUX)
    resize(700, 530);
    setMinimumSize(700, 0);
#endif

    m_SuppressAutoConfigWarning = true;
    ui_->m_pCheckBoxAutoConfig->setChecked(appConfig.autoConfig());
    m_SuppressAutoConfigWarning = false;

    ui_->m_pComboServerList->hide();
    // resize window to smallest reasonable size
    resize(0, 0);
}

MainWindow::~MainWindow()
{
    m_pPhoneServer->stop();
    m_pTabBridge->stop();
    m_pPeerLink->close();
    delete m_pPopover;
    m_pPopover = nullptr;   // stopping the core below still reports its state

    if (appConfig().processMode() == Desktop) {
        m_ExpectedRunningState = kStopped;
        stopDesktop();
    }
#if defined(Q_OS_MAC) || defined(Q_OS_WIN)
    delete m_pFileClip;   // after the core, which would take the emptied clipboard for a new copy
    m_pFileClip = nullptr;
#endif

    saveSettings();

    delete m_pZeroconfService;

    // LogWindow is created as a sibling of the MainWindow rather than a child
    // so that the main window can be hidden without hiding the log. because of
    // this it does not get properly cleaned up by the QObject system. also by
    // the time this destructor is called the event loop will no longer be able
    // to clean up the LogWindow so ->deleteLater() will not work
    delete m_pLogWindow;
}

void MainWindow::open()
{
    createTrayIcon();

    if (appConfig().getAutoHide()) {
        hide();
    } else {
        showNormal();
    }

    if (!appConfig().autoConfigPrompted()) {
        promptAutoConfig();
    }

    // the old setup wizard is gone; a set-up install must not wait for it (auto-find, pairing do)
    if (appConfig().setupDone() && appConfig().wizardShouldRun()) {
        appConfig().setWizardHasRun();
        appConfig().saveSettings();
        updateZeroconfService();
    }

    updatePhoneServer();
    updatePeerLink();

    // a first run starts from its guide instead
    if (appConfig().setupDone() && appConfig().getAutoStart()) {
        m_SuppressEmptyServerWarning = true;
        start_cmd_app();
        m_SuppressEmptyServerWarning = false;
    } else if (appConfig().processMode() == Service) {
        stopService();   // the service may still run an old command while this window says "off"
    }
}

void MainWindow::setStatus(const QString &status)
{
    if (ui_->m_pStatusLabel->text() == status) {
        return;   // the client's retry loop repeats the same failure every few seconds
    }
    ui_->m_pStatusLabel->setText(status);
    if (m_pPopover) {
        m_pPopover->refresh();   // the home page shows it while not connected
    }
}

void MainWindow::reportProblem(const QString& text)
{
    if (m_Problem == text) {
        return;   // the other PC asks again every second
    }
    m_Problem = text;
    appendLogError(text);
    if (m_pPopover) {
        m_pPopover->refresh();
    }
}

void MainWindow::createTrayIcon()
{
    m_pTrayIconMenu = new QMenu(this);

    m_pTrayIconMenu->addAction(ui_->m_pActionStartCmdApp);
    m_pTrayIconMenu->addAction(ui_->m_pActionStopCmdApp);
    m_pTrayIconMenu->addAction(ui_->m_pActionShowLog);
    m_pTrayIconMenu->addAction(ui_->m_pActionReload);
    m_pTrayIconMenu->addAction(ui_->m_pActionSwapRole);
    m_pTrayIconMenu->addSeparator();

    m_pTrayIconMenu->addAction(ui_->m_pActionMinimize);
    m_pTrayIconMenu->addAction(ui_->m_pActionRestore);
    m_pTrayIconMenu->addSeparator();
    // m_pActionQuit has QuitRole, so on macOS Qt moves it into the app menu and it vanishes from here
    QAction* quit = m_pTrayIconMenu->addAction(ui_->m_pActionQuit->text());
    quit->setMenuRole(QAction::NoRole);
    connect(quit, &QAction::triggered, ui_->m_pActionQuit, &QAction::trigger);
    connect(ui_->m_pActionQuit, &QAction::changed, quit, [this, quit]() { quit->setText(ui_->m_pActionQuit->text()); });

    m_pTrayIcon = new QSystemTrayIcon(this);
    m_pPopover = new TrayPopover(*this);
#if !defined(Q_OS_MAC)
    m_pTrayIcon->setContextMenu(m_pTrayIconMenu);   // right click; a left click opens the popover
#endif
    // macOS pops a context menu up on every click, so it is shown from trayActivated() instead
    m_pTrayIcon->setToolTip("InputLeafPlus");

    connect(m_pTrayIcon, &QSystemTrayIcon::activated, this, &MainWindow::trayActivated);

    set_icon(AppConnectionState::DISCONNECTED);

    m_pTrayIcon->show();
}

void MainWindow::retranslateMenuBar()
{
#ifndef Q_OS_DARWIN
    main_menu_->setTitle(tr("&InputLeafPlus"));
    m_pMenuHelp->setTitle(tr("도움말"));
#else
    m_pMenuHelp->setTitle(tr("파일"));
    main_menu_->setTitle(tr("윈도우"));
#endif

}

void MainWindow::createMenuBar()
{
    m_pMenuBar = new QMenuBar(this);
    main_menu_ = new QMenu("", m_pMenuBar);
    m_pMenuHelp = new QMenu("", m_pMenuBar);
    retranslateMenuBar();

#ifndef Q_OS_DARWIN
    m_pMenuBar->addAction(main_menu_->menuAction());
    m_pMenuBar->addAction(m_pMenuHelp->menuAction());
#else
    m_pMenuBar->addAction(m_pMenuHelp->menuAction());
    m_pMenuBar->addAction(main_menu_->menuAction());
#endif

    main_menu_->addAction(ui_->m_pActionShowLog);
    main_menu_->addAction(ui_->m_pActionSettings);
    main_menu_->addAction(ui_->m_pActionMinimize);
    main_menu_->addAction(ui_->m_pActionSwapRole);
    main_menu_->addSeparator();

#ifndef Q_OS_DARWIN
    main_menu_->addAction(ui_->m_pActionSave);
#endif
    main_menu_->addSeparator();
    main_menu_->addAction(ui_->m_pActionQuit);
    m_pMenuHelp->addAction(ui_->m_pActionAbout);

#ifdef Q_OS_DARWIN
    m_pMenuHelp->addAction(ui_->m_pActionSave);
#endif

    setMenuBar(m_pMenuBar);
}

void MainWindow::loadSettings()
{
    // the next two must come BEFORE loading groupServerChecked and groupClientChecked or
    // disabling and/or enabling the right widgets won't automatically work
    ui_->m_pRadioExternalConfig->setChecked(settings().value("useExternalConfig", false).toBool());
    ui_->m_pRadioInternalConfig->setChecked(settings().value("useInternalConfig", true).toBool());

    ui_->m_pGroupServer->setChecked(settings().value("groupServerChecked", false).toBool());
    ui_->m_pLineEditConfigFile->setText(settings().value("configFile",
                                                    QDir::homePath() + "/" + APP_CONFIG_NAME).toString());
    ui_->m_pGroupClient->setChecked(settings().value("groupClientChecked", true).toBool());
    ui_->m_pLineEditHostname->setText(settings().value("serverHostname").toString());
}

void MainWindow::initConnections()
{
    connect(ui_->m_pActionMinimize, &QAction::triggered, this, &MainWindow::hide);
    connect(ui_->m_pComboServerList, &QComboBox::currentTextChanged, this, &MainWindow::comboServerList_currentIndexChanged);
    connect(ui_->m_pActionRestore, &QAction::triggered, this, &MainWindow::showNormal);
    connect(ui_->m_pActionStartCmdApp, &QAction::triggered, this, &MainWindow::refreshNetwork);
    connect(ui_->m_pActionStartCmdApp, &QAction::triggered, this, &MainWindow::start_cmd_app);
    connect(ui_->m_pActionStopCmdApp, &QAction::triggered, this, &MainWindow::stop_cmd_app);
    connect(ui_->m_pActionShowLog, &QAction::triggered, this, &MainWindow::showLogWindow);
    connect(ui_->m_pActionReload, &QAction::triggered, this, &MainWindow::refreshNetwork);
    connect(ui_->m_pActionReload, &QAction::triggered, this, &MainWindow::restart_cmd_app);
    connect(ui_->m_pActionQuit, &QAction::triggered, this, &MainWindow::quitApplication);
    connect(ui_->m_pActionSwapRole, &QAction::triggered, this, &MainWindow::beginSwap);
    connect(ui_->m_pButtonSwapRole, &QPushButton::clicked, ui_->m_pActionSwapRole, &QAction::trigger);
    connect(ui_->m_pButtonQuit, &QPushButton::clicked, ui_->m_pActionQuit, &QAction::trigger);
}

void MainWindow::quitApplication()
{
    if (m_ShuttingDown) {
        return;
    }
    m_ShuttingDown = true;
    m_pPhoneServer->stop();
    m_pTabBridge->stop();
    m_pPeerLink->close();

#if defined(Q_OS_WIN)
    DWORD state = SERVICE_STOPPED;
    DWORD queryError = ERROR_SUCCESS;
    const bool serviceQueried = queryWindowsServiceState(state, queryError);
    const bool serviceNeedsStop = serviceQueried
        ? state != SERVICE_STOPPED
        : queryError != ERROR_SERVICE_DOES_NOT_EXIST;
    if (serviceNeedsStop) {
        // the waits below block this thread for seconds; a hidden window can't turn "Not Responding"
        const bool wasVisible = isVisible();
        hide();
        m_pTrayIcon->hide();
        const bool shutdownSent = m_IpcClient.sendShutdown();
        DWORD stopError = ERROR_SUCCESS;
        const bool stopRequested = stopWindowsServiceDirectly(stopError);

        bool stopped = false;
        if (stopRequested || shutdownSent) {
            stopped = waitForWindowsServiceState(SERVICE_STOPPED, 30000);
        }
        if (!stopped && runElevatedServiceCommand(L"stop")) {
            stopped = waitForWindowsServiceState(SERVICE_STOPPED, 30000);
        }
        if (!stopped) {
            m_ShuttingDown = false;
            m_pTrayIcon->show();
            if (wasVisible) {
                showNormal();
            }
            QMessageBox::critical(
                this, tr("InputLeafPlus"),
                tr("InputLeafPlus 서비스를 멈추지 못했습니다. 앱을 닫지 않고 둘 테니 다시 시도해 주세요."));
            return;
        }
    }
    m_IpcClient.disconnectFromHost();
#endif

    qApp->quit();
}

void MainWindow::saveSettings()
{
    // program settings
    settings().setValue("groupServerChecked", ui_->m_pGroupServer->isChecked());
    settings().setValue("useExternalConfig", ui_->m_pRadioExternalConfig->isChecked());
    settings().setValue("configFile", ui_->m_pLineEditConfigFile->text());
    settings().setValue("useInternalConfig", ui_->m_pRadioInternalConfig->isChecked());
    settings().setValue("groupClientChecked", ui_->m_pGroupClient->isChecked());
    settings().setValue("serverHostname", ui_->m_pLineEditHostname->text());

    settings().sync();
}

void MainWindow::set_icon(AppConnectionState state)
{
    if (m_pTrayIcon) {
        QIcon icon = QIcon::fromTheme(icon_name_for_connection_state(state),
                                      QIcon(icon_file_for_connection_state(state)));
#if defined(Q_OS_MAC)
        icon.setIsMask(true);
#endif
        m_pTrayIcon->setIcon(icon);
    }
}

void MainWindow::trayActivated(QSystemTrayIcon::ActivationReason reason)
{
    switch (reason) {
    case QSystemTrayIcon::Trigger:
        m_pPopover->toggle();
        break;
    case QSystemTrayIcon::DoubleClick:   // its first click may have hidden the window again
        m_pPopover->showWindow();
        break;
    case QSystemTrayIcon::Context:
#if defined(Q_OS_MAC)
        m_pTrayIconMenu->popup(QCursor::pos());
#endif
        break;
    default:
        break;
    }
}

void MainWindow::logOutput()
{
    if (cmd_app_process_)
    {
        QString text(cmd_app_process_->readAllStandardOutput());
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const auto results = text.split(QRegularExpression("\r|\n|\r\n"));
#else
        const auto results = text.split(QRegExp("\r|\n|\r\n"));
#endif
        for (const auto& line : results) {
            if (!line.isEmpty())
            {
                appendLogRaw(line);
            }
        }
    }
}

void MainWindow::logError()
{
    if (cmd_app_process_)
    {
        appendLogRaw(cmd_app_process_->readAllStandardError());
    }
}

void MainWindow::appendLogInfo(const QString& text)
{
    if (appConfig().logLevel() >= 3) {
        m_pLogWindow->appendInfo(text);
    }
}

void MainWindow::appendLogDebug(const QString& text) {
    if (appConfig().logLevel() >= 4) {
        m_pLogWindow->appendDebug(text);
    }
}

void MainWindow::appendLogError(const QString& text)
{
    m_pLogWindow->appendError(text);
}

void MainWindow::appendLogRaw(const QString& text)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const auto lines = text.split(QRegularExpression("\r|\n|\r\n"));
#else
    const auto lines = text.split(QRegExp("\r|\n|\r\n"));
#endif
    for (const auto& line : lines) {
        if (!line.isEmpty()) {
            m_pLogWindow->appendRaw(line);
            updateFromLogLine(line);
        }
    }
}

void MainWindow::updateFromLogLine(const QString &line)
{
    // TODO: this code makes Andrew cry
    checkConnected(line);
}

void MainWindow::checkConnected(const QString& line)
{
    // the service replays old lines after hello; they must not turn a switched-off app back "on"
    if (m_ExpectedRunningState != kStarted) {
        return;
    }

#if defined(Q_OS_MAC) || defined(Q_OS_WIN)
    if (line.contains(QLatin1String("files copied on the other PC"))) {   // OSXScreen / MSWindowsScreen::setClipboard
        m_pFileClip->filesCopiedOnOtherPc();
    }
#endif

    // The phone page picks gesture keys for the screen under the cursor (Server.cpp logs every
    // switch at INFO; below that level the page falls back to this PC's OS).
    static const QRegularExpression switched(QString::fromLatin1(R"re((?:switch|jump) from ".*" to "(.*)" at -?\d+,-?\d+)re"));
    const QRegularExpressionMatch match = switched.match(line);
    if (match.hasMatch()) {
        updatePhoneScreen(match.captured(1));
        m_ActiveScreen = match.captured(1);
        if (m_pPopover) m_pPopover->refresh();
    } else if (line.contains("started server")) {
        updatePhoneScreen(getScreenName());
        m_ActiveScreen.clear();
    }

    // The role swap needs the other PC's address; take it from the live connection so nobody types it.
    // Server: the core logs every accepted socket (loopback/own addresses = the local tablet bridge).
    // shortcut: with several remote clients the last one to connect wins; fine for the two-PC swap.
    static const QRegularExpression accepted(QStringLiteral(R"(accepted client connection from (\S+))"));
    const QRegularExpressionMatch acceptedMatch = accepted.match(line);
    if (acceptedMatch.hasMatch()) {
        const QString ip = peerlink::ipv4String(QHostAddress(acceptedMatch.captured(1)));   // also "::ffff:a.b.c.d"
        const QHostAddress v4(ip);
        if (!ip.isEmpty() && !v4.isLoopback() && !QNetworkInterface::allAddresses().contains(v4)) {
            m_LivePeerAddress = ip;
        }
    }
    // a PC set to "receiving" that isn't in the layout yet: put it next to this one instead of
    // refusing it forever (Bonjour's add-client dialog only covers auto-found PCs)
    static const QRegularExpression unknown(QStringLiteral(R"re(unrecognised client name "(.+)")re"));
    const QRegularExpressionMatch unknownMatch = unknown.match(line);
    if (unknownMatch.hasMatch()) {
        autoAddScreen(unknownMatch.captured(1));
    }

    // "is dead" = no heartbeat (sleep, Wi-Fi drop); the core never logs "has disconnected" then
    static const QRegularExpression client(QStringLiteral(R"re(client "(.*)" (?:has (connected|disconnected)|is (dead)))re"));
    const QRegularExpressionMatch clientMatch = client.match(line);
    if (app_role() == AppRole::Server && clientMatch.hasMatch()) {
        if (clientMatch.captured(2) == QLatin1String("connected")) {
            m_ConnectedScreens.insert(clientMatch.captured(1));
            m_Problem.clear();
        } else {
            m_ConnectedScreens.remove(clientMatch.captured(1));
        }
        updateStatusTitle();
    } else if (app_role() == AppRole::Client && connection_state() == AppConnectionState::CONNECTED &&
               !m_ClientLostServer &&
               (line.contains(QLatin1String("disconnected from server")) ||
                line.contains(QLatin1String("failed to connect to server")))) {   // the latter after a keep-alive timeout
        // the client keeps retrying; only the headline changes so 중지 keeps working
        m_LivePeerAddress.clear();
        m_ClientLostServer = true;
        updateStatusTitle();
        setStatus(tr("키보드 쓰는 PC와 연결이 끊겼습니다. 다시 연결하는 중입니다..."));
    }

    // TODO: implement ipc connection state messages to replace this hack.
    if (connection_state() == AppConnectionState::CONNECTING && app_role() == AppRole::Client &&
        line.contains("failed to connect to server"))
    {
        // otherwise the retry loop looks like an endless "starting"
        const QString reason = line.mid(line.indexOf("failed to connect to server") + 28).trimmed();
        setStatus(tr("키보드 쓰는 PC에 연결하지 못했습니다 (%1). 그 PC에서 앱이 켜져 있는지, 방화벽, IP·포트(%2)를 확인하세요. 계속 다시 시도합니다.")
                      .arg(reason, hostname() + ":" + QString::number(appConfig().port())));
        return;
    }

    // Windows service: "server status: active" only means the core process runs, not that a client reached its server.
    if (app_role() == AppRole::Client && line.contains("server status: active")) {
        if (connection_state() == AppConnectionState::DISCONNECTED) {
            set_connection_state(AppConnectionState::CONNECTING);
        }
        return;
    }

    if (line.contains("started server") ||
        line.contains("connected to server") ||
        line.contains("server status: active"))
    {
        if (app_role() == AppRole::Client && line.contains("connected to server")) {
            // the address this client was launched with (clientArgs) is the server's
            m_LivePeerAddress = ui_->m_pCheckBoxAutoConfig->isChecked() ? ui_->m_pComboServerList->currentText()
                                                                         : hostname();
            if (m_ClientLostServer) {   // reconnected: set_connection_state() won't refresh an unchanged state
                m_ClientLostServer = false;
                setStatus(tr("키보드 쓰는 PC에 연결되어 있습니다."));
            }
        }
        set_connection_state(AppConnectionState::CONNECTED);
        updateStatusTitle();

    }
}

void MainWindow::restart_cmd_app()
{
    stop_cmd_app();
    start_cmd_app();
}

void MainWindow::proofreadInfo()
{
    AppConnectionState old = connection_state_;
    connection_state_ = AppConnectionState::DISCONNECTED;
    set_connection_state(old);
}

void MainWindow::start_cmd_app()
{
    bool desktopMode = appConfig().processMode() == Desktop;
    bool serviceMode = appConfig().processMode() == Service;

#if defined(Q_OS_WIN)
    if (serviceMode && !ensureWindowsServiceRunning()) {
        set_connection_state(AppConnectionState::DISCONNECTED);
        QMessageBox::warning(
            this, tr("InputLeafPlus"),
            tr("InputLeafPlus 서비스를 시작하지 못했습니다."));
        return;
    }
#endif

    appendLogDebug("starting process");
    m_LivePeerAddress.clear();
    m_ConnectedScreens.clear();
    m_ActiveScreen.clear();
    m_ClientLostServer = false;
    m_Problem.clear();
    m_ExpectedRunningState = kStarted;
    if (m_pPopover) {
        m_pPopover->coreStarted();   // what its 되돌리기 goes back to
    }
    set_connection_state(AppConnectionState::CONNECTING);

    QString app;
    QStringList args;

    // NOTE is the floor: the status comes from NOTE lines ("has connected", "disconnected from server")
    args << "-f" << "--no-tray" << "--debug" << (appConfig().logLevel() < 2 ? QStringLiteral("NOTE") : appConfig().logLevelText());
    if (!appConfig().logCategories().isEmpty()) {
        args << "--log-categories" << appConfig().logCategories();
    }

    args << "--name" << getScreenName();

    if (desktopMode)
    {
        // never leave an old process behind (e.g. the auto-restart timer racing a role swap); it must
        // not re-arm that timer while being stopped.
        const auto expected = m_ExpectedRunningState;
        m_ExpectedRunningState = kStopped;
        stopDesktop();
        m_ExpectedRunningState = expected;
        cmd_app_process_ = new QProcess(this);
    }
    else
    {
        // tell client/server to talk to daemon through ipc.
        args << "--ipc";

#if defined(Q_OS_WIN)
        // tell the client/server to shut down when a ms windows desk
        // is switched; this is because we may need to elevate or not
        // based on which desk the user is in (login always needs
        // elevation, where as default desk does not).
        // Note that this is only enabled when InputLeap is set to elevate
        // 'as needed' (e.g. on a UAC dialog popup) in order to prevent
        // unnecessary restarts when InputLeap was started elevated or
        // when it is not allowed to elevate. In these cases restarting
        // the server is fruitless.
        if (appConfig().elevateMode() == ElevateAsNeeded) {
                args << "--stop-on-desk-switch";
        }
#endif
    }

#if defined(Q_OS_WIN)
    // on windows, the profile directory changes depending on the user that
    // launched the process (e.g. when launched with elevation). setting the
    // profile dir on launch ensures it uses the same profile dir is used
    // no matter how its relaunched.
    args << "--profile-dir" << QString::fromStdString("\"" + inputleap::DataDirectories::profile().u8string() + "\"");
#endif

#if defined(Q_OS_WIN)
    if (app_role() == AppRole::Server) {
        static std::atomic<int> checkedPort{0};   // the rule only needs checking once per port and run
        const int port = appConfig().port();
        if (checkedPort.exchange(port) != port) {
            std::thread([port]() { ensureServerFirewallRule(port); }).detach();
        }
    }
#endif

    if ((app_role() == AppRole::Client && !clientArgs(args, app))
        || (app_role() == AppRole::Server && !serverArgs(args, app)))
    {
        if (app_role() == AppRole::Client && ui_->m_pCheckBoxAutoConfig->isChecked()) {
            // still searching: stay "connecting"; the first server found starts it
            if (serviceMode) {
                stopService();
            }
            return;
        }
        stop_cmd_app();
        return;
    }

    if (desktopMode)
    {
        connect(cmd_app_process_, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this, &MainWindow::cmd_app_finished);
        connect(cmd_app_process_, &QProcess::readyReadStandardOutput, this, &MainWindow::logOutput);
        connect(cmd_app_process_, &QProcess::readyReadStandardError, this, &MainWindow::logError);
    }

    m_pLogWindow->startNewInstance();

    appendLogInfo("starting " + QString(app_role() == AppRole::Server ? "server" : "client"));

    qDebug() << args;

    appendLogDebug(QString("command: %1 %2").arg(app, args.join(" ")));

    appendLogInfo("config file: " + configFilename());
    appendLogInfo("log level: " + appConfig().logLevelText());

    if (appConfig().logToFile())
        appendLogInfo("log file: " + appConfig().logFilename());

    if (desktopMode)
    {
        // not waitForStarted(): that froze the window while antivirus scanned the executable
        connect(cmd_app_process_, &QProcess::errorOccurred, this, [this, app](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                show();
                QMessageBox::warning(this, tr("프로그램을 시작할 수 없음"), QString(tr("실행 파일<br><br>%1<br><br>이(가) 있지만 시작하지 못했습니다. 이 프로그램을 실행할 권한이 있는지 확인하세요.").arg(app)));
            }
        });
        cmd_app_process_->start(app, args);
    }

    if (serviceMode)
    {
        QString command(app + " " + args.join(" "));
        // never remembered: the Windows service must not connect at boot without the app
        m_IpcClient.sendCommand(command, appConfig().elevateMode(), false);
    }
}

void MainWindow::setServerMode(bool isServerMode)
{
    ui_->m_pGroupServer->setChecked(isServerMode);
    ui_->m_pGroupClient->setChecked(!isServerMode);
}

bool MainWindow::clientArgs(QStringList& args, QString& app)
{
    app = appPath(appConfig().client_name());

    if (!QFile::exists(app))
    {
        show();
        QMessageBox::warning(this, tr("클라이언트 프로그램 없음"),
                             tr("InputLeafPlus 클라이언트 실행 파일이 없습니다. 앱을 다시 설치해 주세요."));
        return false;
    }

#if defined(Q_OS_WIN)
    // wrap in quotes so a malicious user can't start \Program.exe as admin.
    app = QString("\"%1\"").arg(app);
#endif

    if (appConfig().logToFile())
    {
        appConfig().persistLogDir();
        args << "--log" << appConfig().logFilenameCmd();
    }

    // check auto config first, if it is disabled or no server detected,
    // use line edit host name if it is not empty
    if (ui_->m_pCheckBoxAutoConfig->isChecked()) {
        if (ui_->m_pComboServerList->count() != 0) {
            QString serverIp = ui_->m_pComboServerList->currentText();
            args << "[" + serverIp + "]:" + QString::number(appConfig().port());
            return true;
        }
        // nothing announced yet: the first server found restarts the client (comboServerList_currentIndexChanged)
        appendLogInfo(tr("서버를 찾는 중입니다. 오래 걸리면 'IP 입력'을 골라 서버 IP를 직접 입력하세요."));
        QTimer::singleShot(0, this, [this]() {
            setStatus(tr("키보드 쓰는 PC를 찾는 중입니다. 오래 걸리면 'IP 직접 입력'을 눌러 IP를 넣으세요."));
        });
        return false;
    } else if (ui_->m_pLineEditHostname->text().isEmpty()) {
        show();
        if (!m_SuppressEmptyServerWarning) {
            QMessageBox::warning(this, tr("서버 IP가 비어 있음"),
                             tr("연결할 서버 PC의 IP 주소를 입력하세요."));
        }
        return false;
    }

    args << "[" + ui_->m_pLineEditHostname->text() + "]:" + QString::number(appConfig().port());

    return true;
}

QString MainWindow::configFilename()
{
    QString filename;
    if (ui_->m_pRadioInternalConfig->isChecked())
    {
        // TODO: no need to use a temporary file, since we need it to
        // be permanent (since it'll be used for Windows services, etc).
        m_pTempConfigFile = new QTemporaryFile();
        if (!m_pTempConfigFile->open())
        {
            QMessageBox::critical(this, tr("설정 파일을 쓸 수 없음"),
                                  tr("InputLeafPlus를 시작하는 데 필요한 임시 설정 파일을 쓰지 못했습니다."));
            return "";
        }

        serverConfig().save(*m_pTempConfigFile);
        filename = m_pTempConfigFile->fileName();

        m_pTempConfigFile->close();
    }
    else
    {
        if (!QFile::exists(ui_->m_pLineEditConfigFile->text()))
        {
            if (QMessageBox::warning(this, tr("설정 파일이 올바르지 않음"),
                tr("서버 설정 파일이 없거나 올바르지 않습니다. 지금 설정 파일을 찾아보시겠습니까?"), QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes
                    || !on_m_pButtonBrowseConfigFile_clicked())
                return "";
        }

        filename = ui_->m_pLineEditConfigFile->text();
    }
    return filename;
}

AppRole MainWindow::app_role() const
{
    return ui_->m_pGroupClient->isChecked() ? AppRole::Client : AppRole::Server;
}

QString MainWindow::hostname() const
{
    return ui_->m_pLineEditHostname->text();
}

QString MainWindow::address()
{
    QString address = appConfig().networkInterface();
    if (!address.isEmpty())
        address = "[" + address + "]";
    return address + ":" + QString::number(appConfig().port());
}

QString MainWindow::appPath(const QString& name)
{
    return appConfig().program_dir() + name;
}

bool MainWindow::serverArgs(QStringList& args, QString& app)
{
    app = appPath(appConfig().server_name());

    if (!QFile::exists(app))
    {
        QMessageBox::warning(this, tr("서버 프로그램 없음"),
                             tr("InputLeafPlus 서버 실행 파일이 없습니다. 앱을 다시 설치해 주세요."));
        return false;
    }

#if defined(Q_OS_WIN)
    // wrap in quotes so a malicious user can't start \Program.exe as admin.
    app = QString("\"%1\"").arg(app);
#endif

    if (appConfig().logToFile())
    {
        appConfig().persistLogDir();

        args << "--log" << appConfig().logFilenameCmd();
    }

#if defined(Q_OS_MAC)
    if (appConfig().getMacMapFunctionKeys()) {
        args << "--mac-map-function-keys";
    }
    if (!appConfig().macLocalInputDevice().isEmpty()) {
        args << "--mac-local-input-device" << appConfig().macLocalInputDevice();
    }
#endif

#if defined(Q_OS_MAC)
    if (appConfig().tabEnabled() && ui_->m_pRadioInternalConfig->isChecked() &&
        serverConfig().ensureScreen(TabBridge::screenName())) {
        appendLogInfo(tr("화면 배치에 갤럭시 탭(%1) 화면을 추가했습니다. 위치는 화면 배치 설정에서 옮길 수 있습니다.")
                          .arg(TabBridge::screenName()));
    }
#endif

    QString configFilename = this->configFilename();
#if defined(Q_OS_WIN)
    // wrap in quotes in case username contains spaces.
    configFilename = QString("\"%1\"").arg(configFilename);
#endif
    args << "-c" << configFilename << "--address" << address();

    return true;
}

void MainWindow::stop_cmd_app()
{
    appendLogDebug("stopping process");

    m_ExpectedRunningState = kStopped;
    // the server waits for its clients to leave, so take the tablet away first
    m_pTabBridge->stop();

    if (appConfig().processMode() == Service)
    {
        stopService();
    }
    else if (appConfig().processMode() == Desktop)
    {
        stopDesktop();
    }

    m_ConnectedScreens.clear();
    m_ClientLostServer = false;
    set_connection_state(AppConnectionState::DISCONNECTED);

    // HACK: deleting the object deletes the physical file, which is
    // bad, since it could be in use by the Windows service!
#if !defined(Q_OS_WIN)
    delete m_pTempConfigFile;
#endif
    m_pTempConfigFile = nullptr;

    // reset so that new connects cause auto-hide.
    m_AlreadyHidden = false;
}

void MainWindow::stopService()
{
    // send empty command to stop service from launching anything.
    m_IpcClient.sendCommand("", appConfig().elevateMode());
}

void MainWindow::stopDesktop()
{
    QMutexLocker locker(&m_StopDesktopMutex);
    if (!cmd_app_process_) {
        return;
    }

    appendLogInfo("stopping InputLeafPlus desktop process");

    if (cmd_app_process_->isOpen()) {
        cmd_app_process_->terminate();
        if (!cmd_app_process_->waitForFinished(2000)) {
            cmd_app_process_->kill();
            cmd_app_process_->waitForFinished(2000);
        }
        cmd_app_process_->close();
    }

    delete cmd_app_process_;
    cmd_app_process_ = nullptr;
#if defined(Q_OS_MAC)
    inputleap::restoreInputSourceHotKeyIfOff();   // in case it was killed on a remote screen
#endif
}

void MainWindow::cmd_app_finished(int exitCode, QProcess::ExitStatus)
{
    if (exitCode == 0) {
        appendLogInfo(QString("process exited normally"));
    }
    else {
        appendLogError(QString("process exited with error code: %1").arg(exitCode));
    }

    if (exitCode == kExitConfig && m_ExpectedRunningState == kStarted) {
        // the same file would be refused again every second
        m_ExpectedRunningState = kStopped;
        set_connection_state(AppConnectionState::DISCONNECTED);
        reportProblem(tr("설정을 읽지 못해 연결을 켜지 못했습니다. PC 이름과 별칭이 영문과 숫자인지, 서로 겹치지 않는지 확인해 주세요. 자세한 이유는 기록에 있습니다."));
        return;
    }

    if (m_ExpectedRunningState == kStarted) {
        QTimer::singleShot(1000, this, [this]() {
            if (m_ExpectedRunningState == kStarted) {   // not switched off meanwhile
                start_cmd_app();
            }
        });
        appendLogInfo(QString("detected process not running, auto restarting"));
    }
    else {
        set_connection_state(AppConnectionState::DISCONNECTED);
    }
}

void MainWindow::set_connection_state(AppConnectionState state)
{
    if (connection_state() == state)
        return;

    if (state == AppConnectionState::CONNECTED || state == AppConnectionState::CONNECTING)
    {
        disconnect(ui_->m_pButtonToggleStart, &QPushButton::clicked, ui_->m_pActionStartCmdApp, &QAction::trigger);
        connect(ui_->m_pButtonToggleStart, &QPushButton::clicked, ui_->m_pActionStopCmdApp, &QAction::trigger);
        ui_->m_pButtonToggleStart->setText(tr("중지"));
        ui_->m_pButtonReload->setEnabled(true);
    }
    else if (state == AppConnectionState::DISCONNECTED)
    {
        disconnect(ui_->m_pButtonToggleStart, &QPushButton::clicked, ui_->m_pActionStopCmdApp, &QAction::trigger);
        connect(ui_->m_pButtonToggleStart, &QPushButton::clicked, ui_->m_pActionStartCmdApp, &QAction::trigger);
        ui_->m_pButtonToggleStart->setText(tr("시작"));
        ui_->m_pButtonReload->setEnabled(false);
        updatePhoneScreen(getScreenName());     // no server = the cursor is on this PC again
    }

    bool connected = false;
    if (state == AppConnectionState::CONNECTED || state == AppConnectionState::TRANSFERRING) {
        connected = true;
    }

    ui_->m_pActionStartCmdApp->setEnabled(state == AppConnectionState::DISCONNECTED);
    ui_->m_pActionStopCmdApp->setEnabled(state != AppConnectionState::DISCONNECTED);

    switch (state)
    {
    case AppConnectionState::CONNECTED:
        setStatus(app_role() == AppRole::Server ? tr("켜져 있습니다. 다른 PC에서 이 PC 주소로 연결하세요.")
                                                : tr("키보드 쓰는 PC에 연결되어 있습니다."));
        break;
    case AppConnectionState::CONNECTING:
        setStatus(tr("시작하는 중입니다..."));
        break;
    case AppConnectionState::DISCONNECTED:
        setStatus(tr("꺼져 있습니다. '시작'을 누르세요."));
        break;
    case AppConnectionState::TRANSFERRING:
        break;
    default:
        break;
    }

    connection_state_ = state;
    updateStatusTitle();
    updateTabBridge();
}

// A server that merely started is still waiting for a client.
int MainWindow::statusLevel() const
{
    const bool connected = connection_state_ == AppConnectionState::TRANSFERRING ||
        (connection_state_ == AppConnectionState::CONNECTED &&
         (app_role() == AppRole::Client ? !m_ClientLostServer : !m_ConnectedScreens.isEmpty()));
    return connected ? 2 : connection_state_ != AppConnectionState::DISCONNECTED ? 1 : 0;
}

void MainWindow::updateStatusTitle()
{
    const bool connected = statusLevel() == 2;
    QString title = tr("꺼짐");
    if (connected) {
        title = tr("연결됨");
    } else if (connection_state_ != AppConnectionState::DISCONNECTED) {
        title = tr("연결 대기 중");
    }
    ui_->pageTitle->setText(title);
    // the colored icons: the macOS menu bar masks are black and vanish in dark mode
    const auto shown = connected ? AppConnectionState::CONNECTED : AppConnectionState::DISCONNECTED;
    set_icon(shown);
    ui_->m_pStatusIcon->setPixmap(QIcon(QString::fromLatin1(icon_file_for_connection_state(shown)).remove(QStringLiteral("-mask")))
                                      .pixmap(40, 40));
    if (m_pPopover) {
        m_pPopover->refresh();
    }
}

void MainWindow::setVisible(bool visible)
{
    // The card window is the whole UI: every show()/showNormal() (start-up, second launch, errors)
    // opens it, and this old form stays hidden, only keeping the settings its widgets hold.
    if (m_pPopover != nullptr) {
        if (visible) {
            m_pPopover->showWindow();
        } else {
            m_pPopover->hide();
            showInDock(false);   // a window never shown gets no Hide event, e.g. "don't open at start-up"
        }
        QMainWindow::setVisible(false);
        return;   // the card window can be closed on its own, so the tray menu's "show" stays usable
    }
    QMainWindow::setVisible(visible);
    showInDock(visible);
    ui_->m_pActionMinimize->setEnabled(visible);
    ui_->m_pActionRestore->setEnabled(!visible);
}

void MainWindow::showInDock(bool shown)
{
#if __MAC_OS_X_VERSION_MIN_REQUIRED >= 1070 // lion
    // dock hide only supported on lion :(
    ProcessSerialNumber psn = { 0, kCurrentProcess };
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    GetCurrentProcess(&psn);
#pragma GCC diagnostic pop
    if (shown)
        TransformProcessType(&psn, kProcessTransformToForegroundApplication);
    else   // menu-bar app: no Dock icon, but the tray popover can still take keyboard focus
        TransformProcessType(&psn, kProcessTransformToUIElementApplication);
#else
    Q_UNUSED(shown);
#endif
}

QString MainWindow::getIPAddresses()
{
    QList<QHostAddress> addresses = QNetworkInterface::allAddresses();

    bool hinted = false;
    QString result;
    for (int i = 0; i < addresses.size(); i++) {
        if (addresses[i].protocol() == QAbstractSocket::IPv4Protocol &&
            addresses[i] != QHostAddress(QHostAddress::LocalHost)) {

            QString address = addresses[i].toString();
            QString format = "%1, ";

            // usually 192.168.x.x is a useful ip for the user, so indicate
            // this by making it bold.
            if (!hinted && address.startsWith("192.168")) {
                hinted = true;
                format = "<b>%1</b>, ";
            }

            result += format.arg(address);
        }
    }

    if (result == "") {
        return tr("알 수 없음");
    }

    // remove trailing comma.
    result.chop(2);

    return result;
}

QString MainWindow::getScreenName()
{
    if (appConfig().screenName() == "") {
        return QHostInfo::localHostName();
    }
    else {
        return appConfig().screenName();
    }
}

void MainWindow::changeEvent(QEvent* event)
{
    if (event != nullptr)
    {
        switch (event->type())
        {
        case QEvent::LanguageChange:
        {
            ui_->retranslateUi(this);
            retranslateMenuBar();

            proofreadInfo();

            break;
        }
        case QEvent::WindowStateChange:
        {
            windowStateChanged();
            break;
        }
        default:
        {
            break;
        }
        }
    }
    // all that do not return are allowing the event to propagate
    QMainWindow::changeEvent(event);
}

bool MainWindow::event(QEvent* event)
{
    if (event->type() == QEvent::LayoutRequest) {
        setFixedSize(sizeHint());
    }
    return QMainWindow::event(event);
}

void MainWindow::updateZeroconfService()
{
    QMutexLocker locker(&m_UpdateZeroconfMutex);

    if (isBonjourRunning()) {
        if (!m_AppConfig->wizardShouldRun()) {
            if (m_pZeroconfService) {
                delete m_pZeroconfService;
                m_pZeroconfService = nullptr;
            }

            if (ui_->m_pCheckBoxAutoConfig->isChecked() || app_role() == AppRole::Server) {
                m_pZeroconfService = new ZeroconfService(this);
            }
        }
    }
}

void MainWindow::serverDetected(const QString name)
{
    m_PeerIpHint = name;
    if (ui_->m_pComboServerList->findText(name) == -1) {
        // Note: the first added item triggers startInputLeap
        ui_->m_pComboServerList->addItem(name);
    }

    if (ui_->m_pComboServerList->count() > 1) {
        ui_->m_pComboServerList->show();
    }
    if (m_pPopover) {
        m_pPopover->refresh();   // lists the servers found
    }
}

void MainWindow::on_m_pGroupClient_toggled(bool on)
{
    ui_->m_pGroupServer->setChecked(!on);
    if (on) {
        updateZeroconfService();
    }
}

void MainWindow::on_m_pGroupServer_toggled(bool on)
{
    ui_->m_pGroupClient->setChecked(!on);
    if (on) {
        updateZeroconfService();
    }
}

bool MainWindow::on_m_pButtonBrowseConfigFile_clicked()
{
    QString fileName = QFileDialog::getOpenFileName(this, tr("InputLeafPlus 설정 파일 선택"), QString(), APP_CONFIG_OPEN_FILTER);

    if (!fileName.isEmpty())
    {
        ui_->m_pLineEditConfigFile->setText(fileName);
        return true;
    }

    return false;
}

bool MainWindow::on_m_pActionSave_triggered()
{
    QString fileName = QFileDialog::getSaveFileName(this, tr("설정을 파일로 저장"), QString(), APP_CONFIG_SAVE_FILTER);

    if (!fileName.isEmpty() && !serverConfig().save(fileName))
    {
        QMessageBox::warning(this, tr("저장 실패"), tr("설정을 파일에 저장하지 못했습니다."));
        return true;
    }

    return false;
}

void MainWindow::on_m_pActionAbout_triggered()
{
    AboutDialog(this, appPath(appConfig().client_name())).exec();
}

void MainWindow::on_m_pActionSettings_triggered()
{
#if defined(Q_OS_MAC)
    const bool oldMapMacFunctionKeys = appConfig().getMacMapFunctionKeys();
    const QString oldMacLocalInputDevice = appConfig().macLocalInputDevice();
#endif
    const auto tabSettings = [this]() {
        return std::make_tuple(appConfig().tabEnabled(), appConfig().tabAddress(), appConfig().tabSpeed());
    };
    const auto oldTabSettings = tabSettings();
    auto dialog = std::make_unique<SettingsDialog>(this, appConfig());
    connect(dialog.get(), &SettingsDialog::requestLanguageChange, this, &MainWindow::requestLanguageChange);
    if (dialog.get()->exec() == QDialog::Accepted) {
        serverConfig().setServerName(appConfig().screenName());
        updatePhoneServer();
        updatePeerLink();
        if (tabSettings() != oldTabSettings) {
            m_pTabBridge->stop();   // picks up a new address or speed
        }
        updateTabBridge();
#if defined(Q_OS_MAC)
        const bool macInputChanged = oldMapMacFunctionKeys != appConfig().getMacMapFunctionKeys() ||
            oldMacLocalInputDevice != appConfig().macLocalInputDevice();
        // a running server only learns about a newly added tablet screen from a fresh config
        const bool tabScreenMissing = appConfig().tabEnabled() && ui_->m_pRadioInternalConfig->isChecked() &&
                                      !serverConfig().hasScreen(TabBridge::screenName());
        if ((macInputChanged || tabScreenMissing) && app_role() == AppRole::Server &&
            m_ExpectedRunningState == kStarted) {
            restart_cmd_app();
        }
#endif
    }
    disconnect(dialog.get(), &SettingsDialog::requestLanguageChange, this, &MainWindow::requestLanguageChange);
}

void MainWindow::updatePhoneServer()
{
    m_pPhoneServer->stop();
    if (!appConfig().phoneEnabled()) {
        return;
    }
    const auto port = static_cast<quint16>(appConfig().phonePort());
    if (!m_pPhoneServer->start(port, appConfig().phonePin())) {
        const QString message = tr("휴대폰 트랙패드를 시작하지 못했습니다: %1").arg(m_pPhoneServer->errorString());
        appendLogError(message);
        if (m_pTrayIcon) {
            m_pTrayIcon->showMessage(tr("휴대폰 트랙패드"), message, QSystemTrayIcon::Warning);
        }
        return;
    }
    appConfig().saveSettings();   // keeps a freshly generated PIN
    appendLogInfo(tr("휴대폰 트랙패드 주소: %1").arg(PhoneServer::localUrls(port).join(QStringLiteral(", "))));
}

void MainWindow::updateTabBridge()
{
#if defined(Q_OS_MAC)
    // the bridge joins the local server, so it lives exactly as long as this Mac is a running server
    const bool wanted = appConfig().tabEnabled() && app_role() == AppRole::Server &&
                        connection_state_ != AppConnectionState::DISCONNECTED && !m_ShuttingDown;
    if (!wanted) {
        m_pTabBridge->stop();
    } else if (!m_pTabBridge->isRunning()) {
        const QString host = appConfig().networkInterface().isEmpty() ? QStringLiteral("127.0.0.1")
                                                                      : appConfig().networkInterface();
        m_pTabBridge->start(appConfig().tabAddress(), host, static_cast<quint16>(appConfig().port()),
                            appConfig().tabSpeed());
    }
#endif
}

void MainWindow::updatePhoneScreen(const QString& activeScreen)
{
    if (activeScreen == getScreenName()) {
        m_pPhoneServer->setActiveScreen(false, {});
        return;
    }
    // The client applies that screen's modifier mapping to every key this server sends, so the
    // phone has to press whichever local modifier turns into the one it means.
    // shortcut: reads the GUI's layout; with "use external config file" the server's may differ.
    const ServerConfig& config = serverConfig();
    const Screen* screen = nullptr;
    for (const Screen& s : config.screens()) {
        if (s.name() == activeScreen) {
            screen = &s;
        }
    }
    m_pPhoneServer->setActiveScreen(true, phone::localModifierKeys([screen](BaseConfig::Modifier m) {
        return screen != nullptr ? screen->modifier(m) : m;
    }));
}

void MainWindow::updatePeerLink()
{
    m_pPeerLink->close();
#if defined(Q_OS_MAC) || defined(Q_OS_WIN)
    m_pFileClip->codeChanged();   // cuts what was opened with the old code
#endif
    if (!appConfig().peerLinkEnabled() || appConfig().wizardShouldRun()) {
        return;
    }
    if (!m_pPeerLink->listen(static_cast<quint16>(appConfig().peerLinkPort()), appConfig().peerPairingCode())) {
        appendLogError(tr("역할 교환 연결을 시작하지 못했습니다: %1").arg(m_pPeerLink->errorString()));
    }
}

QString MainWindow::swapBlocker() const
{
    if (m_SwapInProgress) {
        return tr("이미 역할 교환이 진행 중입니다.");
    }
    if (QApplication::activeModalWidget()) {
        return tr("열려 있는 대화상자를 먼저 닫아 주세요.");
    }
    if (m_AppConfig->wizardShouldRun()) {
        return tr("초기 설정을 먼저 마쳐 주세요.");
    }
    if (app_role() == AppRole::Server && ui_->m_pRadioExternalConfig->isChecked()) {
        return tr("역할 교환은 '내부 설정'을 쓸 때만 가능합니다.");
    }
    return QString();
}

// Replaces the server layout with the one received from the server (named oldServer). Rolls back
// when this PC is not in it.
bool MainWindow::adoptLayout(const QVariantMap& layout, const QString& oldServer, QString* why)
{
    if (layout.isEmpty()) {
        *why = tr("서버의 화면 구성을 받지 못했습니다.");
        return false;
    }
    const QVariantMap old = serverConfig().toVariantMap();
    if (!serverConfig().fromVariantMap(layout, why)) {
        return false;
    }
    if (!serverConfig().hasScreen(getScreenName())) {
        serverConfig().fromVariantMap(old);
        *why = tr("받은 화면 구성에 이 PC('%1')가 없습니다.").arg(getScreenName());
        return false;
    }
    // modifier keys follow the physical keyboard: the old server's PC now receives what the old
    // client got (e.g. Windows Alt sends Command), and this PC as server needs none
    serverConfig().swapModifiers(getScreenName(), oldServer);
    return true;
}

// "192.168.0.5:24800", "[192.168.0.5]" and stray spaces all become a plain host
static QString cleanHost(QString host)
{
    host = host.trimmed();
    if (host.startsWith(QLatin1Char('['))) {
        const int end = host.indexOf(QLatin1Char(']'));
        if (end > 0) {
            host = host.mid(1, end - 1);
        }
    } else if (host.count(QLatin1Char(':')) == 1) {
        host = host.section(QLatin1Char(':'), 0, 0);
    }
    return host.trimmed();
}

QStringList MainWindow::peerHosts() const
{
    // the live connection first, then the freshly announced address (a remembered one goes stale
    // when the wifi changes)
    QStringList hosts;
    for (const QString& candidate : {m_LivePeerAddress, m_PeerIpHint, m_AppConfig->peerAddress(),
                                     app_role() == AppRole::Server ? QString() : hostname()}) {
        const QString host = cleanHost(candidate);
        if (!host.isEmpty() && !hosts.contains(host)) {
            hosts << host;
        }
    }
    return hosts;
}

void MainWindow::openPairingPort()
{
#if defined(Q_OS_WIN)
    std::thread([port = appConfig().peerLinkPort()]() { ensureServerFirewallRule(port); }).detach();
#endif
}

void MainWindow::beginSwap()
{
    const QString title = tr("역할 교환");
    QString why = swapBlocker();
    const bool iAmServer = app_role() == AppRole::Server;
    const QStringList hosts = peerHosts();
    if (why.isEmpty() && !appConfig().peerLinkEnabled()) {
        why = tr("설정 → 일반 → 두 PC 연결 코드에서 '사용'을 먼저 켜 주세요. 두 PC 모두 켜야 합니다.");
    } else if (why.isEmpty() && !peerlink::isValidPairingCode(appConfig().peerPairingCode())) {
        why = tr("설정 → 일반 → 두 PC 연결 코드에서 두 PC에 같은 코드를 넣어 주세요.");
    } else if (why.isEmpty() && hosts.isEmpty()) {
        why = tr("상대 PC를 아직 찾지 못했습니다. 두 PC를 먼저 서버/클라이언트로 연결하면 상대 주소가 자동으로 잡힙니다.");
    }
    if (!why.isEmpty()) {
        QMessageBox::warning(this, title, why);
        return;
    }

    peerlink::SwapRequest request;
    request.fromName = getScreenName();
    request.fromRole = iAmServer ? QStringLiteral("server") : QStringLiteral("client");
    request.port = appConfig().port();
    if (iAmServer) {
        request.layout = serverConfig().toVariantMap();
    }

    m_SwapInProgress = true;
    setStatus(tr("상대 PC에 역할 교환 요청 중..."));
    requestSwapTo(hosts, 0, request, iAmServer);
}

// Tries hosts[index]; when that PC cannot be reached at all, moves on to the next address.
void MainWindow::requestSwapTo(const QStringList& hosts, int index, const peerlink::SwapRequest& request, bool iAmServer)
{
    const QString title = tr("역할 교환");
    const QString host = hosts.at(index);
    m_pPeerLink->requestSwap(host, static_cast<quint16>(appConfig().peerLinkPort()), appConfig().peerPairingCode(), request,
        [this, hosts, index, request, host, iAmServer, title](const peerlink::SwapReply& reply) {
            if (m_ShuttingDown) {
                return;
            }
            if (!reply.ok && reply.unreachable && index + 1 < hosts.size()) {
                requestSwapTo(hosts, index + 1, request, iAmServer);
                return;
            }
            m_SwapInProgress = false;
            QString why = reply.why;
            if (!reply.ok && reply.unreachable) {
                why += tr("\n\n시도한 주소: %1\n두 PC가 같은 와이파이/네트워크에 있고 상대 PC에서도 '역할 교환'이 켜져 있는지 확인하세요. "
                          "두 PC가 서로 연결된 상태에서 누르면 주소가 자동으로 잡힙니다.")
                           .arg(hosts.join(QStringLiteral(", ")));
            }
            if (!reply.ok || (!iAmServer && !adoptLayout(reply.layout, reply.name, &why))) {
                proofreadInfo();   // restores the status text, except when the state is unchanged
                if (connection_state() == AppConnectionState::DISCONNECTED) {
                    setStatus(tr("꺼져 있습니다. '시작'을 누르세요."));
                } else if (connection_state() == AppConnectionState::TRANSFERRING) {
                    setStatus(tr("실행 중입니다."));
                }
                QMessageBox::warning(this, title, why);
                return;
            }
            const QString address = reply.address.isEmpty() ? host : reply.address;
            appConfig().setPeerAddress(address);
            appConfig().saveSettings();
            applyRole(iAmServer ? AppRole::Client : AppRole::Server, address, reply.port);
        });
}

// The PC may have joined another wifi since the app started: re-read our addresses and
// re-announce/re-browse over Bonjour so both sides learn the new ones.
void MainWindow::refreshNetwork()
{
    ui_->m_pLabelIpAddresses->setText(getIPAddresses());
    m_PeerIpHint.clear();
    if (app_role() == AppRole::Client && ui_->m_pCheckBoxAutoConfig->isChecked()) {
        ui_->m_pComboServerList->clear();   // addresses found on the old network
        ui_->m_pComboServerList->hide();
    }
    updateZeroconfService();
}

peerlink::SwapReply MainWindow::handleSwapRequest(const peerlink::SwapRequest& request)
{
    peerlink::SwapReply reply;
    const auto refuse = [&reply](const QString& why) {
        reply.why = why;
        return reply;
    };

    const QString blocker = swapBlocker();
    if (!blocker.isEmpty()) {
        return refuse(blocker);
    }
    const bool iAmServer = app_role() == AppRole::Server;
    if (request.fromRole != (iAmServer ? QStringLiteral("client") : QStringLiteral("server"))) {
        return refuse(tr("두 PC의 역할이 같습니다. 한쪽을 먼저 서버/클라이언트로 맞춰 주세요."));
    }

    reply.name = getScreenName();
    reply.port = appConfig().port();
    if (iAmServer) {
        if (!serverConfig().hasScreen(request.fromName)) {
            return refuse(tr("서버 화면 구성에 '%1' PC가 없습니다").arg(request.fromName));
        }
        if (request.fromAddress.isEmpty()) {
            return refuse(tr("상대 PC의 IPv4 주소를 알 수 없습니다"));
        }
        reply.layout = serverConfig().toVariantMap();
    } else {
        QString why;
        if (!adoptLayout(request.layout, request.fromName, &why)) {
            return refuse(why);
        }
    }

    if (!request.fromAddress.isEmpty()) {
        appConfig().setPeerAddress(request.fromAddress);
        appConfig().saveSettings();
    }
    // switch after the reply has been flushed; no process start/stop inside the PeerLink handler
    m_SwapInProgress = true;
    const AppRole newRole = iAmServer ? AppRole::Client : AppRole::Server;
    QTimer::singleShot(300, this, [this, newRole, request]() {
        applyRole(newRole, request.fromAddress, request.port);
    });
    reply.ok = true;
    return reply;
}

void MainWindow::applyRole(AppRole newRole, const QString& peerHost, int peerPort)
{
    m_SwapInProgress = true;
    const bool toServer = newRole == AppRole::Server;

    // one port setting serves both roles (listen as server, connect as client), so a client that
    // kept its own different port would never reach the new server
    if (!toServer && peerPort > 0 && peerPort != appConfig().port()) {
        appendLogInfo(tr("포트를 상대 PC에 맞춰 %1(으)로 바꿉니다").arg(peerPort));
        appConfig().setPort(peerPort);
    }

    if (toServer) {
        ui_->m_pRadioInternalConfig->setChecked(true);
    } else {
        m_SuppressAutoConfigWarning = true;
        ui_->m_pCheckBoxAutoConfig->setChecked(false);
        m_SuppressAutoConfigWarning = false;
        ui_->m_pLineEditHostname->setText(peerHost);
    }
    setServerMode(toServer);

    saveSettings();
    appConfig().saveSettings();
    serverConfig().saveSettings();
    restart_cmd_app();

    const QString message = toServer ? tr("역할이 바뀌었습니다: 이제 이 PC는 서버입니다")
                                     : tr("역할이 바뀌었습니다: 이제 이 PC는 클라이언트입니다");
    appendLogInfo(message);
    if (m_pTrayIcon) {
        m_pTrayIcon->showMessage(tr("역할 교환"), message, QSystemTrayIcon::Information);
    }
    m_SwapInProgress = false;
}

// A PC set to "receiving" that the layout doesn't know (found by Bonjour, or refused by the server):
// put it next to this one so it connects right away, then ask where it really sits.
void MainWindow::autoAddScreen(const QString name)
{
    if (m_SwapInProgress || app_role() != AppRole::Server || !ui_->m_pRadioInternalConfig->isChecked() ||
        m_ServerConfig.ignoreAutoConfigClient() ||
        settings().value(QStringLiteral("removedScreens")).toStringList().contains(name)) {   // taken out by hand
        return;
    }
    if (!isValidScreenName(name)) {   // in the layout it would keep the server from starting
        reportProblem(tr("'%1' PC의 이름은 쓸 수 없어 연결하지 못했습니다. 그 PC의 설정 → 일반에서 '이 기기 이름'을 영문과 숫자로 바꿔 주세요.").arg(name));
        return;
    }
    if (!m_ServerConfig.ensureScreen(name)) {
        return;
    }
    appendLogInfo(tr("'%1' PC를 화면 배치에 추가했습니다.").arg(name));
    QTimer::singleShot(0, this, [this, name]() {
        if (m_ExpectedRunningState == kStarted) {   // switched off: the new layout applies at the next start
            restart_cmd_app();
        }
        if (m_pPopover != nullptr) {
            m_pPopover->askPlacement(name);
        }
    });
}

void MainWindow::showConfigureServer(const QString& message)
{
    ServerConfigDialog dlg(this, serverConfig(), appConfig().screenName());
    dlg.message(message);
    dlg.exec();
}

void MainWindow::on_m_pButtonConfigureServer_clicked()
{
    showConfigureServer();
}

void MainWindow::on_m_pButtonReload_clicked()
{
    restart_cmd_app();
}

#if defined(Q_OS_WIN)
bool MainWindow::isServiceRunning(QString name)
{
    SC_HANDLE hSCManager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (hSCManager == nullptr) {
        appendLogError(QStringLiteral("failed to open a service controller manager, error: %1")
                           .arg(GetLastError()));
        return false;
    }

    SC_HANDLE hService = OpenServiceW(
        hSCManager, reinterpret_cast<LPCWSTR>(name.utf16()), SERVICE_QUERY_STATUS);
    if (hService == nullptr) {
        appendLogDebug("failed to open service: " + name);
        CloseServiceHandle(hSCManager);
        return false;
    }

    SERVICE_STATUS status;
    const bool running = QueryServiceStatus(hService, &status) &&
                         status.dwCurrentState == SERVICE_RUNNING;

    CloseServiceHandle(hService);
    CloseServiceHandle(hSCManager);
    return running;
}
#else
bool MainWindow::isServiceRunning()
{
    return false;
}
#endif

bool MainWindow::isBonjourRunning()
{
    bool result = false;

#if defined(Q_OS_WIN)
    result = isServiceRunning("Bonjour Service");
#else
    result = true;
#endif

    return result;
}

void MainWindow::offerBonjourDownload()
{
#if defined(Q_OS_WIN)
    int r = QMessageBox::question(
        this, tr("InputLeafPlus"),
        tr("서버 자동 찾기에는 Apple Bonjour가 필요한데 이 PC에서 실행되고 있지 않습니다.\n\n"
           "Bonjour 다운로드 페이지를 열까요? 서버 IP를 직접 입력해도 됩니다."),
        QMessageBox::Yes | QMessageBox::No);

    if (r == QMessageBox::Yes) {
        QDesktopServices::openUrl(QUrl(bonjourDownloadUrl));
    }
#endif
}

void MainWindow::promptAutoConfig()
{
    if (!isBonjourRunning()) {
        m_AppConfig->setAutoConfig(false);
        ui_->m_pCheckBoxAutoConfig->setChecked(false);
        offerBonjourDownload();
    }

    m_AppConfig->setAutoConfigPrompted(true);
}

void MainWindow::comboServerList_currentIndexChanged(QString )
{
    // only when switched on: a server announcing itself must not start a switched-off app
    if (ui_->m_pComboServerList->count() != 0 && m_ExpectedRunningState == kStarted &&
        app_role() == AppRole::Client && ui_->m_pCheckBoxAutoConfig->isChecked()) {
        restart_cmd_app();
    }
}

void MainWindow::on_m_pCheckBoxAutoConfig_toggled(bool checked)
{
    if (!isBonjourRunning() && checked) {
        if (!m_SuppressAutoConfigWarning) {
            offerBonjourDownload();
        } else {
            appendLogError(tr("Bonjour 서비스가 실행 중이 아니라 이번에는 자동 찾기 없이 IP로 연결합니다."));
        }
        // keeps the saved choice: right after login Bonjour may simply not be up yet
        const QSignalBlocker block(ui_->m_pCheckBoxAutoConfig);
        ui_->m_pCheckBoxAutoConfig->setChecked(false);
        return;
    }

    ui_->m_pLineEditHostname->setDisabled(checked);
    appConfig().setAutoConfig(checked);
    updateZeroconfService();

    if (!checked) {
        ui_->m_pComboServerList->clear();
        ui_->m_pComboServerList->hide();
    }
}

void MainWindow::windowStateChanged()
{
    if (windowState() == Qt::WindowMinimized && appConfig().getMinimizeToTray())
        hide();
}

void MainWindow::showLogWindow()
{
    m_pLogWindow->show();
}
