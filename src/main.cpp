// PDF ERA - application entry point.
#include "core/MuCore.h"
#include "core/TextIndex.h"
#include "ui/MainWindow.h"
#include "ui/Theme.h"
#include "ui/Icons.h"
#include "platform/Platform.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMessageBox>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QDataStream>

using namespace era;

static QString serverName()
{
    QString user = qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER", QStringLiteral("user")));
    return QStringLiteral("pdf-era-") + user;
}

// Hand the files to a running instance; true when one answered.
static bool sendToRunningInstance(const QStringList &files)
{
    QLocalSocket s;
    s.connectToServer(serverName());
    if (!s.waitForConnected(300))
        return false;
    QByteArray data;
    QDataStream out(&data, QIODevice::WriteOnly);
    out << files;
    s.write(data);
    s.waitForBytesWritten(1000);
    s.disconnectFromServer();
    return true;
}

int main(int argc, char **argv)
{
    QApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("PDF ERA"));
    QApplication::setOrganizationName(QStringLiteral("PDF ERA"));
    QApplication::setApplicationVersion(QStringLiteral(ERA_VERSION));
    QApplication::setWindowIcon(Icons::appIcon());

    QStringList files;
    const QStringList args = app.arguments();
    bool newInstance = false;
    for (int i = 1; i < args.size(); ++i) {
        if (args[i] == QLatin1String("--new-window"))
            newInstance = true;
        else if (!args[i].startsWith(QLatin1String("--")))
            files << QFileInfo(args[i]).absoluteFilePath();
    }
    if (!newInstance && sendToRunningInstance(files))
        return 0;

    if (platform::isPortable()) {
        const QString data = platform::portableDataDir();
        QDir().mkpath(data);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, data);
        TextIndex::setCacheDir(data + QStringLiteral("/index"));
        platform::installCrashHandler(data + QStringLiteral("/crashes"));
        platform::refreshOpenWithPath();
    } else {
        platform::installCrashHandler(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                                      + QStringLiteral("/crashes"));
    }

    try {
        initMuPdf();
    } catch (const MuError &e) {
        QMessageBox::critical(nullptr, QStringLiteral("PDF ERA"), QString::fromStdString(e.what()));
        return 1;
    }

    QSettings st;
    const bool dark = st.value(QStringLiteral("ui/theme"), QStringLiteral("dark")).toString() != QLatin1String("light");
    Theme::apply(dark ? Theme::Dark : Theme::Light);

    MainWindow w;
    platform::setDarkTitleBar(&w, dark);
    w.show();

    QLocalServer server;
    QLocalServer::removeServer(serverName());
    server.listen(serverName());
    QObject::connect(&server, &QLocalServer::newConnection, &w, [&server, &w] {
        QLocalSocket *c = server.nextPendingConnection();
        QObject::connect(c, &QLocalSocket::readyRead, &w, [c, &w] {
            QDataStream in(c->readAll());
            QStringList f;
            in >> f;
            w.openFiles(f);
            if (w.isMinimized())
                w.showNormal();
            w.raise();
            w.activateWindow();
        });
        QObject::connect(c, &QLocalSocket::disconnected, c, &QObject::deleteLater);
    });

    QTimer::singleShot(0, &w, [&w, files] {
        w.restoreSession();
        w.openFiles(files);
    });
    // Automated UI checks: ERA_SCREENSHOT=<png> [ERA_SCREENSHOT_DELAY=ms] grabs the window and exits.
    const QString shot = qEnvironmentVariable("ERA_SCREENSHOT");
    if (!shot.isEmpty()) {
        const int delay = qEnvironmentVariableIntValue("ERA_SCREENSHOT_DELAY") > 0
                              ? qEnvironmentVariableIntValue("ERA_SCREENSHOT_DELAY") : 4000;
        QTimer::singleShot(delay, &w, [&w, shot] {
            w.grab().save(shot);
            QApplication::quit();
        });
    }
    const int rc = app.exec();
    shutdownMuPdf();
    return rc;
}
