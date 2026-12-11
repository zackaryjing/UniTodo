#include "clipboard.hpp"

#include "model.hpp"

#ifdef _WIN32
#include <windows.h>

#include <cstring>
#else
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <vector>

extern char** environ;
#endif

namespace todo {
namespace {

#ifdef _WIN32
struct Clipboard {
    Clipboard() {
        for (int tries = 0; tries < 8; ++tries) {
            if (OpenClipboard(nullptr)) return;
            Sleep(12);
        }
        throw InputError("Clipboard is busy");
    }
    ~Clipboard() { CloseClipboard(); }
};

std::wstring wide(std::string_view text) {
    if (text.empty()) return {};
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (!count) throw InputError("Clipboard text is not valid UTF-8");
    std::wstring result(count, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), result.data(), count);
    return result;
}
#else
bool clipboard_command(std::initializer_list<const char*> command, bool writing, std::string& text) {
    int stream[2];
    if (pipe(stream) != 0) return false;
    int child = stream[writing ? 0 : 1];
    int parent = stream[writing ? 1 : 0];
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, child, writing ? STDIN_FILENO : STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&actions, child);
    posix_spawn_file_actions_addclose(&actions, parent);
    std::vector<char*> args;
    for (auto value : command) args.push_back(const_cast<char*>(value));
    args.push_back(nullptr);
    pid_t process = 0;
    int spawn = posix_spawnp(&process, args.front(), &actions, nullptr, args.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(child);
    if (spawn != 0) {
        close(parent);
        return false;
    }
    bool ok = true;
    if (writing) {
        auto remaining = std::string_view(text);
        while (!remaining.empty()) {
            auto size = write(parent, remaining.data(), remaining.size());
            if (size < 0 && errno == EINTR) continue;
            if (size <= 0) { ok = false; break; }
            remaining.remove_prefix(static_cast<std::size_t>(size));
        }
    } else {
        text.clear();
        std::array<char, 8192> bytes{};
        while (true) {
            auto size = read(parent, bytes.data(), bytes.size());
            if (size < 0 && errno == EINTR) continue;
            if (size == 0) break;
            if (size < 0 || text.size() + static_cast<std::size_t>(size) > sync_body_limit) {
                ok = false;
                break;
            }
            text.append(bytes.data(), static_cast<std::size_t>(size));
        }
    }
    close(parent);
    int status = 0;
    pid_t finished;
    do { finished = waitpid(process, &status, 0); } while (finished < 0 && errno == EINTR);
    return ok && finished == process && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
#endif

}

void clipboard_write(std::string_view text) {
#ifdef _WIN32
    auto value = wide(text);
    // Clipboard ownership needs a window handle when the clipboard is emptied.
    HWND window = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                 nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) throw InputError("Cannot open the clipboard");
    bool opened = false;
    for (int tries = 0; tries < 8 && !opened; ++tries) {
        opened = OpenClipboard(window);
        if (!opened) Sleep(12);
    }
    if (!opened) {
        DestroyWindow(window);
        throw InputError("Clipboard is busy");
    }
    auto size = (value.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
    auto* data = memory ? GlobalLock(memory) : nullptr;
    bool success = false;
    if (data) {
        std::memcpy(data, value.c_str(), size);
        GlobalUnlock(memory);
        success = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
    }
    if (!success && memory) GlobalFree(memory);
    CloseClipboard();
    DestroyWindow(window);
    if (!success) throw InputError("Cannot write to the clipboard");
#else
    std::signal(SIGPIPE, SIG_IGN);
    std::string buffer(text);
    if (std::getenv("WAYLAND_DISPLAY") && clipboard_command(
            {"wl-copy", "--type", "text/plain;charset=utf-8"}, true, buffer)) return;
    if (std::getenv("DISPLAY") && clipboard_command(
            {"xclip", "-selection", "clipboard", "-in"}, true, buffer)) return;
    throw InputError("Clipboard unavailable. Install wl-clipboard or xclip in your desktop session.");
#endif
}

std::string clipboard_read() {
#ifdef _WIN32
    Clipboard clipboard;
    auto handle = GetClipboardData(CF_UNICODETEXT);
    if (!handle) return {};
    auto* text = static_cast<const wchar_t*>(GlobalLock(handle));
    if (!text) return {};
    auto size = GlobalSize(handle) / sizeof(wchar_t);
    std::size_t length = 0;
    while (length < size && text[length]) ++length;
    if (length > sync_body_limit) {
        GlobalUnlock(handle);
        throw InputError("Clipboard text is too large");
    }
    auto count = WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(length), nullptr, 0, nullptr, nullptr);
    std::string result(count, '\0');
    if (count) WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(length), result.data(), count, nullptr, nullptr);
    GlobalUnlock(handle);
    return result;
#else
    std::string text;
    if (std::getenv("WAYLAND_DISPLAY") && clipboard_command({"wl-paste", "--no-newline"}, false, text)) return text;
    if (std::getenv("DISPLAY") && clipboard_command({"xclip", "-selection", "clipboard", "-out"}, false, text)) return text;
    throw InputError("No text clipboard is available");
#endif
}

}
