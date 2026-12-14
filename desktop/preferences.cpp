#include "preferences.hpp"

#include "store.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#include <QFileInfo>
#include <QTemporaryDir>

#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <memory>
#endif

namespace todo {
namespace {

#ifdef Q_OS_WIN
QSettings legacy_startup_registry() {
    return QSettings("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run", QSettings::NativeFormat);
}

QString startup_shortcut_path() {
    PWSTR path = nullptr;
    const auto result = SHGetKnownFolderPath(FOLDERID_Startup, KF_FLAG_DONT_VERIFY, nullptr, &path);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> startup(path, CoTaskMemFree);
    if (FAILED(result)) throw InputError("Could not find the Windows Startup folder");
    return QDir(QString::fromWCharArray(startup.get())).filePath("UniTodo.lnk");
}

class ComApartment {
public:
    ComApartment() : result_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {
        if (FAILED(result_) && result_ != RPC_E_CHANGED_MODE) {
            throw InputError("Could not initialize Windows shortcut support");
        }
    }
    ~ComApartment() { if (SUCCEEDED(result_)) CoUninitialize(); }
    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;

private:
    HRESULT result_;
};

constexpr auto release_com = [](auto* object) { object->Release(); };

void write_startup_shortcut(const QString& path) {
    const auto directory = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(directory)) throw InputError("Could not create the Windows Startup folder");
    QTemporaryDir temporary(QDir(directory).filePath("UniTodo.XXXXXX"));
    if (!temporary.isValid()) throw InputError("Could not prepare the Windows startup shortcut");

    const ComApartment com;
    IShellLinkW* shell_link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shell_link)))) {
        throw InputError("Could not create the Windows startup shortcut");
    }
    const std::unique_ptr<IShellLinkW, decltype(release_com)> link(shell_link);
    const auto executable = QDir::toNativeSeparators(QCoreApplication::applicationFilePath()).toStdWString();
    const auto working_directory = QDir::toNativeSeparators(QCoreApplication::applicationDirPath()).toStdWString();
    IPersistFile* persist_file = nullptr;
    if (FAILED(link->SetPath(executable.c_str())) || FAILED(link->SetArguments(L"--background")) ||
        FAILED(link->SetWorkingDirectory(working_directory.c_str())) ||
        FAILED(link->QueryInterface(IID_PPV_ARGS(&persist_file)))) {
        throw InputError("Could not configure the Windows startup shortcut");
    }
    const std::unique_ptr<IPersistFile, decltype(release_com)> file(persist_file);
    const auto staged = QDir::toNativeSeparators(temporary.filePath("UniTodo.lnk")).toStdWString();
    const auto target = QDir::toNativeSeparators(path).toStdWString();
    if (FAILED(file->Save(staged.c_str(), FALSE)) ||
        !MoveFileExW(staged.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        throw InputError("Could not save the Windows startup shortcut");
    }
}
#else
QString autostart_directory() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/autostart";
}
#endif

#ifdef Q_OS_LINUX
QString gnome_shortcuts(const QStringList& options) {
    if (!qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains("GNOME", Qt::CaseInsensitive)) {
        throw InputError("Focus shortcuts are managed by your desktop environment");
    }
    QFile script(":/unitodo/linux-shortcuts.py");
    if (!script.open(QIODevice::ReadOnly)) throw InputError("GNOME shortcut helper is unavailable");
    auto arguments = QStringList{"-c", QString::fromUtf8(script.readAll()), QCoreApplication::applicationFilePath()};
    arguments.append(options);
    QProcess helper;
    helper.start("/usr/bin/python3", arguments);
    if (!helper.waitForStarted(1000) || !helper.waitForFinished(3000)) {
        if (helper.state() != QProcess::NotRunning) {
            helper.kill();
            helper.waitForFinished(500);
        }
        throw InputError("Could not contact GNOME keyboard settings");
    }
    if (helper.exitStatus() != QProcess::NormalExit || helper.exitCode() != 0) {
        auto error = QString::fromUtf8(helper.readAllStandardError()).trimmed().section('\n', -1);
        throw InputError(error.isEmpty() ? "Could not update GNOME keyboard settings" : error.toStdString());
    }
    return QString::fromUtf8(helper.readAllStandardOutput()).trimmed();
}
#endif

}

bool login_autostart_enabled() {
#ifdef Q_OS_WIN
    return QFile::exists(startup_shortcut_path()) || legacy_startup_registry().contains("UniTodo");
#else
    QFile file(autostart_directory() + "/unitodo.desktop");
    if (!file.exists()) return false;
    if (!file.open(QIODevice::ReadOnly)) throw InputError("Could not read the login startup entry");
    static const QRegularExpression disabled(R"(^\s*(?:Hidden\s*=\s*true|X-GNOME-Autostart-enabled\s*=\s*false)\s*$)",
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption);
    return !disabled.match(QString::fromUtf8(file.readAll())).hasMatch();
#endif
}

void set_login_autostart(bool enabled) {
#ifdef Q_OS_WIN
    const auto path = startup_shortcut_path();
    const bool shortcut_existed = QFile::exists(path);
    if (enabled) write_startup_shortcut(path);

    auto legacy = legacy_startup_registry();
    if (legacy.contains("UniTodo")) {
        legacy.remove("UniTodo");
        legacy.sync();
        if (legacy.status() != QSettings::NoError) {
            if (enabled && !shortcut_existed) QFile::remove(path);
            throw InputError("Could not remove the previous Windows login startup entry");
        }
    }
    if (!enabled && shortcut_existed && !QFile::remove(path)) {
        throw InputError("Could not remove the Windows startup shortcut");
    }
#else
    auto directory = autostart_directory();
    if (!QDir().mkpath(directory)) throw InputError("Could not create the login startup directory");
    auto path = QCoreApplication::applicationFilePath();
    path.replace('\\', "\\\\\\\\");
    for (auto ch : {QChar('"'), QChar('`'), QChar('$')}) path.replace(ch, QString("\\\\") + ch);
    path.replace('%', "%%");
    const auto entry = QString("[Desktop Entry]\nType=Application\nName=UniTodo\nExec=\"%1\" --background\n"
        "Icon=checkbox-checked-symbolic\nTerminal=false\nHidden=%2\n").arg(path, enabled ? "false" : "true").toUtf8();
    QSaveFile file(directory + "/unitodo.desktop");
    if (!file.open(QIODevice::WriteOnly) || file.write(entry) != entry.size() || !file.commit()) {
        throw InputError("Could not update the login startup entry");
    }
#endif
}

QKeySequence default_focus_shortcut() {
    return QKeySequence(Qt::META | Qt::Key_J);
}

QString focus_shortcut_label(const QKeySequence& shortcut) {
    auto label = shortcut.toString(QKeySequence::PortableText);
#ifdef Q_OS_WIN
    return label.replace("Meta+", "Win+");
#else
    return label.replace("Meta+", "Super+");
#endif
}

bool valid_focus_shortcut(const QKeySequence& shortcut) {
    if (shortcut.count() != 1) return false;
    const auto combination = shortcut[0];
    constexpr auto modifiers = Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier;
    if (!(combination.keyboardModifiers() & modifiers)) return false;
    switch (combination.key()) {
        case Qt::Key_unknown:
        case Qt::Key_Escape:
        case Qt::Key_Control:
        case Qt::Key_Alt:
        case Qt::Key_AltGr:
        case Qt::Key_Shift:
        case Qt::Key_Meta:
        case Qt::Key_Super_L:
        case Qt::Key_Super_R:
        case Qt::Key_Hyper_L:
        case Qt::Key_Hyper_R: return false;
        default: return combination.key() != 0;
    }
}

QKeySequence configured_focus_shortcut() {
#ifdef Q_OS_WIN
    QSettings settings;
    const auto legacy = settings.value("toggleKey");
    const auto fallback = legacy.isValid() ? "Meta+Alt+" + legacy.toString() : default_focus_shortcut().toString();
    return QKeySequence::fromString(settings.value("focusShortcut", fallback).toString(), QKeySequence::PortableText);
#elif defined(Q_OS_LINUX)
    return QKeySequence::fromString(gnome_shortcuts({"--read-focus"}), QKeySequence::PortableText);
#else
    return {};
#endif
}

#ifdef Q_OS_LINUX
void set_gnome_focus_shortcut(const QKeySequence& shortcut) {
    if (!valid_focus_shortcut(shortcut)) {
        throw InputError("Use a modifier and a key other than Esc");
    }
    auto combination = shortcut[0];
    auto modifiers = combination.keyboardModifiers();
    QString binding;
    if (modifiers.testFlag(Qt::ControlModifier)) binding += "<Control>";
    if (modifiers.testFlag(Qt::AltModifier)) binding += "<Alt>";
    if (modifiers.testFlag(Qt::ShiftModifier)) binding += "<Shift>";
    if (modifiers.testFlag(Qt::MetaModifier)) binding += "<Super>";
    if (binding.isEmpty()) throw InputError("Use Ctrl, Alt, Shift or Super in the shortcut");
    auto key = QKeySequence(combination.key()).toString(QKeySequence::PortableText);
    if (key == "PgUp") key = "Page_Up";
    if (key == "PgDown") key = "Page_Down";
    if (key == "Enter") key = "KP_Enter";
    gnome_shortcuts({"--focus-only", "--focus", binding + key});
}
#endif

}
