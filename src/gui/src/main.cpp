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

#define TRAY_RETRY_COUNT 5
#define TRAY_RETRY_WAIT 2000

#include "QInputLeapApplication.h"
#include "MainWindow.h"
#include "AppConfig.h"
#include "SetupWizard.h"

#include <QtCore>
#include <QtGui>
#include <QSettings>
#include <QMessageBox>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>

#if defined(Q_OS_MAC)
#include <Carbon/Carbon.h>
#endif

#ifdef Q_OS_DARWIN
#include <cstdlib>
#endif

#ifdef Q_OS_WIN
#include <windows.h>
#endif

class QThreadImpl : public QThread
{
public:
	static void msleep(unsigned long msecs)
	{
		QThread::msleep(msecs);
	}
};

int waitForTray();

#if defined(Q_OS_MAC)
bool checkMacAssistiveDevices();
#endif

void copy_qsettings(const QSettings &src, QSettings &dst)
{
    const auto keys = src.allKeys();
    for (const auto& key : keys) {
        dst.setValue(key, src.value(key));
    }
}

int main(int argc, char* argv[])
{
#if (defined(WINAPI_XWINDOWS) || \
    (defined(HAVE_LIBPORTAL_INPUTCAPTURE) || \
    defined(HAVE_LIBPORTAL_SESSION_CONNECT_TO_EIS)))
    const auto platformType = QGuiApplication::platformName();

    if (platformType == "xcb") {
        // We're running on X11, all good.
        // Continue running.
    } else if (platformType == "wayland") {
        QMessageBox::information(nullptr, "InputLeafPlus",
                                 "Wayland을 사용 중입니다. InputLeafPlus는 libei를 통해 Wayland를 "
                                 "지원하지만, 일부 데스크톱 환경이나 창 관리자는 아직 지원되지 "
                                 "않을 수 있습니다.");
    }
#endif

#ifdef Q_OS_DARWIN
    /* Workaround for QTBUG-40332 - "High ping when QNetworkAccessManager is instantiated" */
    ::setenv ("QT_BEARER_POLL_TIMEOUT", "-1", 1);
#endif
    QCoreApplication::setOrganizationName("InputLeap");
	QCoreApplication::setOrganizationDomain("github.com");
    QCoreApplication::setApplicationName("InputLeafPlus");

    QInputLeapApplication app(argc, argv);
    QGuiApplication::setApplicationDisplayName(QStringLiteral("InputLeafPlus"));
    if (QFile qss(QStringLiteral(":/res/style.qss")); qss.open(QIODevice::ReadOnly)) {
        app.setStyleSheet(QString::fromUtf8(qss.readAll()));
    }

#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    app.setDesktopFileName(QStringLiteral("io.github.input_leap.input-leap"));
#endif

    // Only one GUI per user: a second launch just asks the running one to show its window,
    // so it never touches the service, IPC or the phone/swap ports.
    const QString instanceKey = QStringLiteral("InputLeafPlus-") +
        qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"));
    QLockFile instanceLock(QDir(QDir::tempPath()).filePath(instanceKey + QStringLiteral(".lock")));
    if (!instanceLock.tryLock(0)) {
#ifdef Q_OS_WIN
        AllowSetForegroundWindow(ASFW_ANY); // only this fresh process may take the foreground; hand it over
#endif
        QLocalSocket probe;
        probe.connectToServer(instanceKey);
        if (probe.waitForConnected(1000) && probe.waitForReadyRead(3000)) {
            return 0; // the running one answered and shows its window
        }
        // No answer: it is busy quitting (stopping the service) or hung. Take over once it is gone.
        if (!instanceLock.tryLock(15000)) {
            QMessageBox::warning(nullptr, "InputLeafPlus",
                                 "이미 실행 중인 InputLeafPlus가 응답하지 않습니다.\n"
                                 "작업 관리자에서 종료한 뒤 다시 실행해 주세요.");
            return 1;
        }
    }
    QLocalServer::removeServer(instanceKey); // stale socket file after a crash (no-op on Windows)
    QLocalServer instanceServer;
    instanceServer.setSocketOptions(QLocalServer::UserAccessOption);
    instanceServer.listen(instanceKey);

#if defined(Q_OS_MAC)
	if (app.applicationDirPath().startsWith("/Volumes/")) {
        // macOS preferences track applications allowed assistive access by path
        // Unfortunately, there's no user-friendly way to allow assistive access
        // to applications that are not in default paths (/Applications),
        // especially if an identically named application already exists in
        // /Applications). Thus we require InputLeap to reside in the /Applications
        // folder
        QMessageBox::information(nullptr, "InputLeafPlus",
                                 "InputLeafPlus를 응용 프로그램 폴더로 옮긴 뒤 그곳에서 실행해 주세요.");
		return 1;
	}

	if (!checkMacAssistiveDevices())
	{
		return 1;
	}
#endif

	int trayAvailable = waitForTray();

	QApplication::setQuitOnLastWindowClosed(false);

	QSettings settings;
    if (settings.allKeys().empty()) {
        QSettings inputLeapSettings{"InputLeap", "InputLeap"};
        if (!inputLeapSettings.allKeys().empty()) {
            copy_qsettings(inputLeapSettings, settings);
        }
        else {
            QSettings barrierSettings{"Debauchee", "Barrier"};
            copy_qsettings(barrierSettings, settings);
        }
    }

	AppConfig appConfig (&settings);

	if (appConfig.getAutoHide() && !trayAvailable)
	{
		// force auto hide to false - otherwise there is no way to get the GUI back
		fprintf(stdout, "System tray not available, force disabling auto hide!\n");
		appConfig.setAutoHide(false);
	}

	app.switchTranslator(appConfig.language());

	MainWindow mainWindow(settings, appConfig);
	SetupWizard setupWizard(mainWindow, true);

	if (appConfig.wizardShouldRun())
	{
		setupWizard.show();
	}
	else
	{
		mainWindow.open();
	}
    QObject::connect(&mainWindow, &MainWindow::requestLanguageChange, &app, &QInputLeapApplication::switchTranslator);
    QObject::connect(&instanceServer, &QLocalServer::newConnection, &mainWindow, [&] {
        while (QLocalSocket* s = instanceServer.nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            s->write("1"); // tells the new launch we are alive
            s->disconnectFromServer();
        }
        QWidget* w = &setupWizard;
        if (setupWizard.isVisible()) {
            setupWizard.showNormal();
            setupWizard.raise();
            setupWizard.activateWindow();
        } else {
            // opens the tray popover; the old form stays hidden and must not take the focus from it
            mainWindow.showNormal();
            for (QWidget* top : QApplication::topLevelWidgets()) {
                if (top->inherits("TrayPopover")) {
                    w = top;
                }
            }
        }
#ifdef Q_OS_WIN
        SetForegroundWindow(reinterpret_cast<HWND>(w->winId()));
#endif
    });
	return app.exec();
}

int waitForTray()
{
	// on linux, the system tray may not be available immediately after logging in,
	// so keep retrying but give up after a short time.
	int trayAttempts = 0;
	while (true)
	{
		if (QSystemTrayIcon::isSystemTrayAvailable())
		{
			break;
		}

		if (++trayAttempts > TRAY_RETRY_COUNT)
		{
			fprintf(stdout, "System tray is unavailable.\n");
			return false;
		}

		QThreadImpl::msleep(TRAY_RETRY_WAIT);
	}
	return true;
}

#if defined(Q_OS_MAC)
bool checkMacAssistiveDevices()
{
#if __MAC_OS_X_VERSION_MIN_REQUIRED >= 1090 // mavericks

	// new in mavericks, applications are trusted individually
	// with use of the accessibility api. this call will show a
	// prompt which can show the security/privacy/accessibility
    // tab, with a list of allowed applications. InputLeap should
	// show up there automatically, but will be unchecked.

	if (AXIsProcessTrusted()) {
		return true;
	}

	const void* keys[] = { kAXTrustedCheckOptionPrompt };
	const void* trueValue[] = { kCFBooleanTrue };
	CFDictionaryRef options = CFDictionaryCreate(nullptr, keys, trueValue, 1, nullptr, nullptr);

	bool result = AXIsProcessTrustedWithOptions(options);
	CFRelease(options);
	return result;

#else

	// now deprecated in mavericks.
	bool result = AXAPIEnabled();
	if (!result) {
		QMessageBox::information(
            nullptr, "InputLeafPlus",
			"시스템 설정 -> 개인정보 보호 및 보안 -> 손쉬운 사용에서 "
            "InputLeafPlus 접근을 허용한 뒤 다시 실행해 주세요.");
	}
	return result;

#endif
}
#endif
