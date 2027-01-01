#include "ArticleView.h"
#include "Config.h"
#include "Database.h"
#include "MainWindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QLibraryInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLocale>
#include <QMessageBox>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QTranslator>

int main(int argc, char* argv[])
{
    CArticleView::RegisterScheme();

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("mkRssReader"));
    QApplication::setApplicationVersion(QStringLiteral(MKRSSREADER_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("mkRssReader"));
    QIcon icon;
    for (const int nSize : { 16, 24, 32, 48, 64 })
        icon.addFile(QStringLiteral(":/icons/mkRssReader-%1.png").arg(nSize));
    QApplication::setWindowIcon(icon);

    QTranslator translatorQt;
    if (translatorQt.load(QLocale::system(), QStringLiteral("qtbase"), QStringLiteral("_"),
                          QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        QApplication::installTranslator(&translatorQt);
    QTranslator translator;
    if (translator.load(QLocale::system(), QStringLiteral("mkRssReader"), QStringLiteral("_"), QStringLiteral(":/i18n")))
        QApplication::installTranslator(&translator);

    QCommandLineParser parser;
    parser.setApplicationDescription(QCoreApplication::translate("main", "Reads RSS and Atom feeds as newspaper pages."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("files"), QCoreApplication::translate("main", "OPML files to import."), QStringLiteral("[files...]"));
    parser.process(app);
    QStringList aFiles;
    for (const QString& sFile : parser.positionalArguments())
        aFiles.append(QFileInfo(sFile).absoluteFilePath());     // the first instance has another working directory

    // ~/.local/share/mkProjects/mkRssReader.db
    const QString sDataDir = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)).filePath(QStringLiteral("mkProjects"));
    QDir().mkpath(sDataDir);
    const QString sDatabase = QDir(sDataDir).filePath(QStringLiteral("mkRssReader.db"));

    // Only one instance per database: a second start hands over its files and brings the window to the front
    const QString sServer = QStringLiteral("mkRssReader-%1").arg(QString::number(qHash(sDatabase, 0), 16));
    {
        QLocalSocket socket;
        socket.connectToServer(sServer);
        if (socket.waitForConnected(300)) {
            if (!aFiles.isEmpty()) {
                socket.write(aFiles.join(QChar(0)).toUtf8());
                while (socket.bytesToWrite() > 0 && socket.waitForBytesWritten(3000)) { }
            }
            return 0;
        }
    }
    QLocalServer::removeServer(sServer);    // left over after a crash
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    server.listen(sServer);

    // ~/.config/mkProjects/mkRssReader.conf
    const QString sConfigDir = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)).filePath(QStringLiteral("mkProjects"));
    QDir().mkpath(sConfigDir);
    QSettings settings(QDir(sConfigDir).filePath(QStringLiteral("mkRssReader.conf")), QSettings::IniFormat);
    CConfig config;
    config.Load(settings);

    CDatabase db;
    QString sError;
    if (!db.Open(sDatabase, &sError)) {
        QMessageBox::critical(nullptr, QStringLiteral("mkRssReader"),
            QCoreApplication::translate("main", "The database cannot be opened:\n%1\n%2").arg(sDatabase, sError));
        return 1;
    }

    CMainWindow window(settings, config, db);
    QObject::connect(&server, &QLocalServer::newConnection, &window, [&]() {
        window.setWindowState(window.windowState() & ~Qt::WindowMinimized);
        window.show();
        window.raise();
        window.activateWindow();
        while (QLocalSocket* pSocket = server.nextPendingConnection()) {
            // The list of files is complete when the other side has closed the connection
            const auto Finish = [pSocket, &window]() {
                const QByteArray data = pSocket->readAll();
                pSocket->deleteLater();
                if (!data.isEmpty())
                    QTimer::singleShot(0, &window, [&window, data]() { window.OpenFiles(QString::fromUtf8(data).split(QChar(0))); });
            };
            if (pSocket->state() == QLocalSocket::UnconnectedState)
                Finish();
            else
                QObject::connect(pSocket, &QLocalSocket::disconnected, &window, Finish);
        }
    });
    window.show();
    QTimer::singleShot(0, &window, [&window, aFiles]() {
        window.Start();
        window.OpenFiles(aFiles);
    });
    return app.exec();
}
