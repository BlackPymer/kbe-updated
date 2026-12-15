/*
 * This source file is part of an OSTIS project. For the latest info, see http://ostis.net
 * Distributed under the MIT License
 * (See accompanying file COPYING.MIT or copy at http://opensource.org/licenses/MIT)
 */

#include "pluginmanager.h"
#include "config.h"
#include "platform.h"
#include "mainwindow.h"
#include "guidedialog.h"
#include "apptheme.h"
#include "collaboration/collabdialog.h"

#include <QApplication>
#include <QTranslator>
#include <QLocale>
#include <QTextCodec>
#include <QFileInfo>
#include <QDir>
#include <QFile>
#include <QSplashScreen>
#include <QMessageBox>
#include <QDebug>
#include <QSettings>
#include <QTimer>
#include <QPixmap>
#include <QIcon>
#include <QSslSocket>


int main(int argc, char *argv[])
{
    // Crisp controls on HiDPI screens (Qt 5; harmless on Qt 6).
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling, true);
    QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps, true);
#endif

    // Ask Qt to use the desktop's native file chooser instead of its built-in
    // one.  The GTK platform theme is the standard implementation on GNOME;
    // other desktops keep their own QT_QPA_PLATFORMTHEME if already set.
#ifdef Q_OS_LINUX
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORMTHEME"))
        qputenv("QT_QPA_PLATFORMTHEME", "gtk3");

    // Qt 5 widgets do not draw client-side decorations.  On Wayland desktops
    // (GNOME in particular) that leaves the window without a title bar, so
    // the minimize/maximize/close buttons disappear and the window cannot be
    // dragged.  XWayland provides the same native frame as the original KBE.
    // Set QT_QPA_PLATFORM=wayland explicitly to opt back into native Wayland.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")
            && qgetenv("XDG_SESSION_TYPE").toLower() == "wayland"
            && !qEnvironmentVariableIsEmpty("DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "xcb");
#endif

    QApplication a(argc, argv);

    a.setOrganizationName("OSTIS");
    a.setOrganizationDomain("ostis.net");
    a.setApplicationName("KBE");
    a.setApplicationDisplayName("KBE Studio");
#if QT_VERSION >= QT_VERSION_CHECK(5, 7, 0)
    QGuiApplication::setDesktopFileName("kbe-studio");
#endif
    a.setWindowIcon(QIcon(":/media/icons/help-about-logo.png"));

    a.setAttribute(Qt::AA_DontShowIconsInMenus, false);

    AppTheme::applySavedTheme();

    QString screenshotPath;
    bool openLiveDialog = false;
    bool hostLive = false;
    bool checkTls = false;
    const QStringList commandLine = a.arguments();
    for (int i = 1; i < commandLine.size(); ++i)
    {
        if (commandLine.at(i) == "--theme" && i + 1 < commandLine.size())
        {
            const QString theme = commandLine.at(++i).toLower();
            AppTheme::setTheme(theme == "dark" ? AppTheme::Dark : AppTheme::Light);
        }
        else if (commandLine.at(i) == "--screenshot" && i + 1 < commandLine.size())
            screenshotPath = commandLine.at(++i);
        else if (commandLine.at(i) == "--live")
            openLiveDialog = true;
        else if (commandLine.at(i) == "--live-host")
        {
            openLiveDialog = true;
            hostLive = true;
        }
        else if (commandLine.at(i) == "--no-update-check")
        {
            a.setProperty("kbe-no-update-check", true);
        }
        else if (commandLine.at(i) == "--check-tls")
        {
            checkTls = true;
        }
    }

    if (checkTls)
    {
        const bool supported = QSslSocket::supportsSsl();
        if (supported)
            qInfo().noquote() << "TLS support: ok ("
                              << QSslSocket::sslLibraryVersionString() << ")";
        else
            qWarning() << "TLS support: unavailable (missing Qt TLS backend or OpenSSL)";
        return supported ? 0 : 1;
    }

    if (!screenshotPath.isEmpty())
        a.setProperty("kbe-screenshot-mode", true);

    QDir binPath(QCoreApplication::applicationDirPath());

    // The macOS package keeps KBE's plugins in Contents/MacOS/plugins, next
    // to the executable.  Qt frameworks and Qt plugins are deployed into the
    // same .app bundle by macdeployqt.
    QDir root_dir = binPath;

    //#if KBE_DEBUG_MODE
    //    root_dir.cdUp();
    //#endif
    Config::pathPlugins = root_dir;
    Config::pathPlugins.cd("plugins");


    // Create splash screen
    //QSplashScreen splash(QPixmap(QFileInfo(QDir(Config::pathMedia), "splash.png").absoluteFilePath()));
    //splash.show();
    //a.processEvents();

    //splash.showMessage("Load Translation", Qt::AlignBottom | Qt::AlignHCenter);


    QTranslator myappTranslator;
    myappTranslator.load(":/media/translations/lang_" + QLocale::system().name() + ".qm");
    a.installTranslator(&myappTranslator);

    //splash.showMessage(a.tr("Create interface"), Qt::AlignBottom | Qt::AlignHCenter);
    MainWindow::getInstance()->show();

    a.processEvents();

    for(int i = 1; i < argc; i++)
    {
        const QString arg = a.arguments().at(i);
        if (arg == "--screenshot" || arg == "--theme")
        {
            ++i; // skip option value
            continue;
        }
        if (arg == "--live" || arg == "--live-host")
            continue;
        if (arg.startsWith("--"))
            continue;

        if (arg.startsWith("kbe://", Qt::CaseInsensitive) ||
            arg.contains("/join?code=", Qt::CaseInsensitive))
        {
            MainWindow::getInstance()->joinFromCommandLine(arg);
            continue;
        }

        MainWindow::getInstance()->load(arg);
    }

    if (openLiveDialog)
    {
        QTimer::singleShot(250, []() {
            QMetaObject::invokeMethod(MainWindow::getInstance(), "onCollaboration");
        });

        if (hostLive)
        {
            QTimer::singleShot(600, []() {
                if (CollabDialog *dialog =
                        MainWindow::getInstance()->findChild<CollabDialog*>())
                    QMetaObject::invokeMethod(dialog, "startHosting");
            });
        }
    }

    if (!screenshotPath.isEmpty())
    {
        const int screenshotDelay = openLiveDialog ? 3200 : 900;
        QTimer::singleShot(screenshotDelay, [&a, screenshotPath]() {
            if (QWidget *window = MainWindow::getInstance())
            {
                QWidget *target = window;
                for (QWidget *top : QApplication::topLevelWidgets())
                    if (top->isVisible() && top->windowTitle() == QObject::tr("Live session"))
                        target = top;

                target->grab().save(screenshotPath);
                if (target != window)
                    window->grab().save(screenshotPath + ".main.png");
                qInfo() << "Screenshot saved to" << screenshotPath;
                target->close();
                window->close();
            }
            a.quit();
        });
    }

    QSettings settings;
    // check if startup dialog property exist
    if (!settings.contains(Config::settingsShowStartupDialog))
        settings.setValue(Config::settingsShowStartupDialog, QVariant(true));

    MainWindow::getInstance()->updateWindowTitle();

    // show startup dialog
//    if (settings.value(SETTINGS_STARTUP_DIALOG_SHOW).toBool())
//    {
//        GuideDialog startDialog(MainWindow::getInstance());
//        startDialog.exec();
//    }

    //splash.finish(&w);
    return a.exec();
}
