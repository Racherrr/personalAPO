#include "MainWindow.h"
#include "Core/Settings/SettingsStore.h"
#include "InlineEditor.h"
#include "Theme.h"

#include <QApplication>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QMessageBox>
#include <QProcess>
#include <windows.h>

using namespace Qt::StringLiterals;
using ui::dataDirectory;
using ui::Window;

int main(int argc, char** argv)
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    ui::installEditorLabels();
    ui::installStyle();
    ui::setSystemFont();
    app.setWindowIcon(QIcon(":/theme/app.png"));
    const auto directory = dataDirectory();
    if (directory.startsWith('/') || !QDir().mkpath(directory + "/Manager")) return 1;
    DWORD session{};
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    const auto instance = QString("personalAPO.ui.%1.%2").arg(session).arg(qHash(directory));
    const bool launchedByManager = app.arguments().value(1) == "--managed";
    const auto request = app.arguments().value(launchedByManager ? 2 : 1);
    QLockFile lock(directory + "/ui.lock");
    if (!lock.tryLock())
    {
        QLocalSocket socket;
        socket.connectToServer(instance);
        if (!socket.waitForConnected(600)) return 1;
        socket.write((request + '\n').toUtf8());
        socket.flush();
        socket.waitForBytesWritten(600);
        return 0;
    }

#ifdef Q_OS_WIN
    if (!FindWindowW(manager::ManagerWindowClass, nullptr))
    {
        if (launchedByManager) return 0;
        const auto managerExe = QCoreApplication::applicationDirPath() + "/personalAPO.exe";
        if (!QProcess::startDetached(managerExe, {"--background"}, QCoreApplication::applicationDirPath()))
        {
            QMessageBox::warning(nullptr, "personalAPO", u"같은 폴더의 personalAPO.exe를 시작할 수 없습니다."_s);
            return 1;
        }
    }
#endif
    Window window(directory, directory + "/Manager/status-" + QString::number(session) + ".txt", request == "--cycle");
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(instance)) return 1;
    QObject::connect(&server, &QLocalServer::newConnection, &window, [&] {
        while (auto* socket = server.nextPendingConnection())
        {
            auto process = [socket, &window] {
                if (socket->bytesAvailable() > 8192) socket->abort();
                else if (socket->canReadLine())
                {
                    window.activate(QString::fromUtf8(socket->readLine()).trimmed());
                    socket->disconnectFromServer();
                }
            };
            QObject::connect(socket, &QLocalSocket::readyRead, &window, process);
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(1000, socket, [socket] { socket->abort(); });
            process();
        }
    });
#ifdef Q_OS_WIN
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    if (!SetPropW(hwnd, manager::EditorWindowProperty, reinterpret_cast<HANDLE>(1))) return 1;
    if (const auto managerWindow = FindWindowW(manager::ManagerWindowClass, nullptr))
        PostMessageW(managerWindow, RegisterWindowMessageW(manager::UiMessageName), manager::EditorReady, 0);
    else if (launchedByManager) return 0;
#endif
    window.activate(request);
    const auto result = app.exec();
#ifdef Q_OS_WIN
    RemovePropW(hwnd, manager::EditorWindowProperty);
    if (window.managerRequestedExit())
        if (const auto managerWindow = FindWindowW(manager::ManagerWindowClass, nullptr))
            PostMessageW(managerWindow, RegisterWindowMessageW(manager::UiMessageName), manager::EditorClosed, 0);
#endif
    return result;
}
