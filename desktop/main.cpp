#include "window.hpp"
#include "preferences.hpp"

#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFont>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QCryptographicHash>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QSettings>
#include <QStyleFactory>
#include <QSystemTrayIcon>
#include <QTimer>

#include <memory>

#if defined(UNITODO_XCB) && QT_CONFIG(xcb)
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusServiceWatcher>
#endif

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

#if defined(UNITODO_XCB) && QT_CONFIG(xcb)
constexpr auto tray_watcher_service = "org.kde.StatusNotifierWatcher";

bool x11_tray_available() {
    if (!qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("GNOME", Qt::CaseInsensitive)) {
        return QSystemTrayIcon::isSystemTrayAvailable();
    }
    // GNOME can have a legacy XEmbed tray before its StatusNotifier host is ready.
    const auto bus = QDBusConnection::sessionBus();
    return bus.interface() && bus.interface()->isServiceRegistered(tray_watcher_service).value();
}
#endif

QString fs_name(const std::filesystem::path& path) {
#ifdef _WIN32
    return QString::fromStdWString(path.wstring());
#else
    return QString::fromStdString(todo::path_text(path));
#endif
}

std::filesystem::path fs_path(const QString& path) {
#ifdef _WIN32
    return path.toStdWString();
#else
    return todo::utf8_path(path.toUtf8().toStdString());
#endif
}

QIcon make_icon() {
    QPixmap image(64, 64);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(QColor("#1d332a"));
    painter.setPen(Qt::NoPen);
    painter.drawRoundedRect(QRectF(1, 1, 62, 62), 15, 15);
    painter.setPen(QPen(QColor("#9ce9c6"), 5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawRoundedRect(QRectF(16, 16, 32, 32), 7, 7);
    painter.drawPolyline(QPolygonF({QPointF(23, 32), QPointF(30, 39), QPointF(42, 25)}));
    return QIcon(image);
}

bool send_to_existing(const QString& server, const QString& command) {
    QLocalSocket socket;
    socket.connectToServer(server);
    if (!socket.waitForConnected(300)) return false;
    socket.write(command.toUtf8() + '\n');
    socket.flush();
    if (socket.bytesToWrite()) socket.waitForBytesWritten(1000);
    socket.disconnectFromServer();
    return true;
}

#ifdef _WIN32
class Hotkeys : public QAbstractNativeEventFilter {
public:
    Hotkeys(todo::Window& window, QSystemTrayIcon& tray) : window_(window), tray_(tray) {
        QSettings settings;
        if (settings.value("globalHotkeys", true).toBool()) {
            const auto focus = todo::configured_focus_shortcut();
            const auto quick = QKeySequence::fromString(
                "Meta+Alt+" + settings.value("quickKey", "N").toString(), QKeySequence::PortableText);
            if (register_key(focus_id_, focus)) focus_ = focus;
            else if (focus == todo::default_focus_shortcut()) {
                const QKeySequence fallback(Qt::META | Qt::ALT | Qt::Key_U);
                if (register_key(focus_id_, fallback)) focus_ = fallback;
            }
            if (register_key(quick_id_, quick)) quick_ = quick;
            window_.set_windows_focus_handler([this](const auto& shortcut) { update_focus(shortcut); });
            update_labels();
        }
        qApp->installNativeEventFilter(this);
    }

    ~Hotkeys() override {
        qApp->removeNativeEventFilter(this);
        if (!focus_.isEmpty()) UnregisterHotKey(nullptr, focus_id_);
        if (!quick_.isEmpty()) UnregisterHotKey(nullptr, quick_id_);
    }

    bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override {
        const auto* event = static_cast<MSG*>(message);
        if (event->message != WM_HOTKEY) return false;
        const bool quick = event->wParam == quick_id_;
        if (!quick && event->wParam != static_cast<WPARAM>(focus_id_)) return false;
        const auto& shortcut = quick ? quick_ : focus_;
        if (shortcut.isEmpty()) return false;
        if (!window_.capture_windows_shortcut(shortcut)) window_.dispatch(quick ? "quick" : "show");
        return true;
    }

private:
    static UINT virtual_key(Qt::Key key) {
        if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9)) return key;
        if (key >= Qt::Key_F1 && key <= Qt::Key_F24) return VK_F1 + (key - Qt::Key_F1);
        switch (key) {
            case Qt::Key_Space: return VK_SPACE;
            case Qt::Key_Tab: return VK_TAB;
            case Qt::Key_Return:
            case Qt::Key_Enter: return VK_RETURN;
            case Qt::Key_Left: return VK_LEFT;
            case Qt::Key_Right: return VK_RIGHT;
            case Qt::Key_Up: return VK_UP;
            case Qt::Key_Down: return VK_DOWN;
            case Qt::Key_Home: return VK_HOME;
            case Qt::Key_End: return VK_END;
            case Qt::Key_PageUp: return VK_PRIOR;
            case Qt::Key_PageDown: return VK_NEXT;
            case Qt::Key_Insert: return VK_INSERT;
            case Qt::Key_Delete: return VK_DELETE;
            case Qt::Key_Backspace: return VK_BACK;
            default: return 0;
        }
    }

    static bool register_key(int id, const QKeySequence& shortcut) {
        if (!todo::valid_focus_shortcut(shortcut)) return false;
        auto combination = shortcut[0];
        auto modifiers = combination.keyboardModifiers();
        UINT flags = 0;
        if (modifiers.testFlag(Qt::ControlModifier)) flags |= MOD_CONTROL;
        if (modifiers.testFlag(Qt::AltModifier)) flags |= MOD_ALT;
        if (modifiers.testFlag(Qt::ShiftModifier)) flags |= MOD_SHIFT;
        if (modifiers.testFlag(Qt::MetaModifier)) flags |= MOD_WIN;
        auto key = virtual_key(combination.key());
        return key && flags && RegisterHotKey(nullptr, id, flags | MOD_NOREPEAT, key);
    }

    void update_focus(const QKeySequence& shortcut) {
        if (!todo::valid_focus_shortcut(shortcut)) throw todo::InputError("Use a modifier and a key other than Esc");
        if (shortcut == focus_) return;
        const int new_id = focus_id_ == 10 ? 12 : 10;
        if (!register_key(new_id, shortcut)) throw todo::InputError("Shortcut is already assigned or unavailable");
        QSettings settings;
        const auto old = settings.value("focusShortcut");
        settings.setValue("focusShortcut", shortcut.toString(QKeySequence::PortableText));
        settings.sync();
        if (settings.status() != QSettings::NoError) {
            UnregisterHotKey(nullptr, new_id);
            if (old.isValid()) settings.setValue("focusShortcut", old);
            else settings.remove("focusShortcut");
            throw todo::InputError("Could not save the focus shortcut");
        }
        if (!focus_.isEmpty()) UnregisterHotKey(nullptr, focus_id_);
        focus_id_ = new_id;
        focus_ = shortcut;
        update_labels();
    }

    void update_labels() {
        const auto label = [](const QKeySequence& shortcut) {
            return shortcut.isEmpty() ? QStringLiteral("Unavailable") : todo::focus_shortcut_label(shortcut);
        };
        const auto focus = label(focus_);
        const auto quick = label(quick_);
        window_.set_windows_shortcuts(focus_, quick_);
        tray_.setToolTip(QStringLiteral("UniTodo\nShow and focus: %1\nQuick add: %2").arg(focus, quick));
    }

    todo::Window& window_;
    QSystemTrayIcon& tray_;
    static constexpr int quick_id_ = 11;
    int focus_id_ = 10;
    QKeySequence focus_;
    QKeySequence quick_;
};
#endif

}

int main(int argc, char** argv) {
#ifndef _WIN32
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM") &&
        qEnvironmentVariable("XDG_SESSION_TYPE") == "wayland" &&
        qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("GNOME", Qt::CaseInsensitive) &&
        !qEnvironmentVariableIsEmpty("DISPLAY")) {
        qputenv("QT_QPA_PLATFORM", "xcb");
    }
#endif
    QApplication application(argc, argv);
    QApplication::setOrganizationName("UniTodo");
    QApplication::setApplicationName("UniTodo");
    QApplication::setApplicationVersion("0.1.0");
    QApplication::setDesktopFileName("unitodo");
    QApplication::setQuitOnLastWindowClosed(false);
    application.setStyle("Fusion");
    auto font = QApplication::font();
    font.setPointSize(11);
    application.setFont(font);
    auto icon = make_icon();
    application.setWindowIcon(icon);

    QCommandLineParser options;
    options.setApplicationDescription("UniTodo Vim desktop client");
    options.addHelpOption();
    options.addVersionOption();
    options.addOption({"show", "Show the task window"});
    options.addOption({"full", "Show the full task window"});
    options.addOption({"toggle", "Show or focus the task window, or hide it when focused"});
    options.addOption({"pin", "Toggle whether the task window stays on top"});
    options.addOption({"quick", "Open quick add"});
    options.addOption({"background", "Start without opening a window"});
    options.addOption({"data-dir", "Use a separate local data directory", "directory"});
    options.process(application);

    QString command = "show";
    for (const char* option : {"full", "toggle", "pin", "quick", "background"}) {
        if (options.isSet(option)) command = option;
    }

    try {
        auto directory = options.isSet("data-dir") ? fs_path(options.value("data-dir")) : todo::data_directory();
        todo::private_directory(directory);
        directory = std::filesystem::weakly_canonical(directory);
        auto key = QCryptographicHash::hash(fs_name(directory).toUtf8(), QCryptographicHash::Sha256).toHex().left(24);
        auto endpoint = "unitodo-" + QString::fromLatin1(key);
        QLockFile lock(fs_name(directory / "desktop.lock"));
        lock.setStaleLockTime(0);
        if (!lock.tryLock(0)) {
            for (int attempt = 0; attempt < 6; ++attempt) {
                if (send_to_existing(endpoint, command)) return 0;
                if (lock.tryLock(120)) break;
            }
            if (!lock.isLocked()) throw todo::InputError("The existing UniTodo window could not be reached");
        }

        if (!options.isSet("data-dir")) {
            try {
                todo::migrate_login_autostart();
            } catch (const std::exception& error) {
                qWarning("%s", error.what());
            }
        }
        todo::Window window(directory);
        QLocalServer server;
        server.setSocketOptions(QLocalServer::UserAccessOption);
        QLocalServer::removeServer(endpoint);
        if (!server.listen(endpoint)) throw todo::InputError(server.errorString().toStdString());
        QObject::connect(&server, &QLocalServer::newConnection, &window, [&] {
            while (auto* connection = server.nextPendingConnection()) {
                auto receive = [connection, &window] {
                    if (!connection->canReadLine()) return;
                    auto line = connection->readLine(64).trimmed();
                    if (line == "show" || line == "full" || line == "toggle" || line == "pin" ||
                        line == "quick" || line == "background") {
                        window.dispatch(QString::fromLatin1(line));
                    }
                    connection->disconnectFromServer();
                };
                QObject::connect(connection, &QLocalSocket::readyRead, &window, receive);
                QObject::connect(connection, &QLocalSocket::disconnected, connection, &QObject::deleteLater);
                QTimer::singleShot(1500, connection, [connection] { connection->disconnectFromServer(); });
                receive();
            }
        });

        QMenu tray_menu;
        tray_menu.addAction("Show tasks", &window, [&] { window.dispatch("show"); });
        tray_menu.addAction("Quick add", &window, [&] { window.dispatch("quick"); });
        tray_menu.addSeparator();
        tray_menu.addAction("Quit UniTodo", &application, &QApplication::quit);
        std::unique_ptr<QSystemTrayIcon> tray;
        auto create_tray = [&] {
            tray.reset();
            tray = std::make_unique<QSystemTrayIcon>(icon);
            tray->setContextMenu(&tray_menu);
            tray->setToolTip("UniTodo");
            QObject::connect(tray.get(), &QSystemTrayIcon::activated, &window, [&](auto reason) {
                if (reason == QSystemTrayIcon::Trigger) window.dispatch("toggle");
            });
            tray->show();
#if defined(UNITODO_XCB) && QT_CONFIG(xcb)
            if (QGuiApplication::platformName() == "xcb") window.set_tray_available(x11_tray_available());
#endif
        };
#if defined(UNITODO_XCB) && QT_CONFIG(xcb)
        QDBusServiceWatcher tray_watcher;
        if (QGuiApplication::platformName() == "xcb") {
            tray_watcher.setConnection(QDBusConnection::sessionBus());
            tray_watcher.addWatchedService(tray_watcher_service);
            // Qt chooses its X11 tray backend at construction.
            QObject::connect(&tray_watcher, &QDBusServiceWatcher::serviceOwnerChanged, &window, create_tray);
        }
#endif
        create_tray();
#ifdef _WIN32
        Hotkeys hotkeys(window, *tray);
#endif
        window.dispatch(command);
        return application.exec();
    } catch (const std::exception& error) {
        QMessageBox::critical(nullptr, "UniTodo", QString::fromUtf8(error.what()));
        return 1;
    }
}
