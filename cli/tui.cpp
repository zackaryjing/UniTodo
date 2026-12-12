#include "tui.hpp"

#include "clipboard.hpp"
#include "network.hpp"
#include "vim.hpp"

#include <ftxui/component/component.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/elements.hpp>

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace todo {
namespace {

enum class InputMode { none, add, above, below, edit, search, command };

std::string key_name(const ftxui::Event& event) {
    using ftxui::Event;
    static const std::pair<Event, std::string_view> named[] = {
        {Event::Escape, "Esc"}, {Event::Return, "Enter"}, {Event::ArrowUp, "Up"},
        {Event::ArrowDown, "Down"}, {Event::CtrlD, "Ctrl+d"}, {Event::CtrlU, "Ctrl+u"},
        {Event::PageUp, "PageUp"}, {Event::PageDown, "PageDown"}, {Event::Home, "Home"},
        {Event::End, "End"}, {Event::Delete, "Delete"}, {Event::Character(' '), "Space"}
    };
    for (const auto& [binding, name] : named) if (event == binding) return std::string(name);
    return event.is_character() ? event.character() : std::string{};
}

}

void run_tui(const std::filesystem::path& directory) {
    using namespace ftxui;
    using namespace std::chrono_literals;
    auto screen = ScreenInteractive::Fullscreen();
    Store storage(directory);
    TaskView view(storage);
    Keymap keys;
    CommandCompletion command_completion;
    InputMode input_mode = InputMode::none;
    std::string text_entry;
    std::string input_id;
    std::string status;
    auto version = storage.data_version();
    int cursor = 0;
    InputOption input_options;
    input_options.cursor_position = &cursor;
    input_options.on_change = [&] { command_completion.reset(); };
    auto input = Input(&text_entry, "Type and press Enter", input_options);

    std::mutex mutex;
    std::condition_variable condition;
    std::string sync_message;
    bool requested = false;
    bool explicit_request = false;
    bool stopping = false;
    auto schedule = [&](bool manual) {
        std::lock_guard guard(mutex);
        requested = true;
        explicit_request |= manual;
        condition.notify_one();
    };
    std::thread worker([&] {
        std::unique_lock guard(mutex);
        while (!stopping) {
            const bool manual = explicit_request;
            requested = false;
            explicit_request = false;
            guard.unlock();
            try {
                if (!load_config(directory).url.empty()) {
                    synchronize(directory);
                    std::lock_guard lock(mutex);
                    sync_message = "Synced";
                } else if (manual) {
                    std::lock_guard lock(mutex);
                    sync_message = "Set up sync with todo config set";
                }
            } catch (const std::exception& error) {
                std::lock_guard lock(mutex);
                sync_message = error.what();
            }
            screen.PostEvent(Event::Custom);
            guard.lock();
            condition.wait_for(guard, 10s, [&] { return requested || stopping; });
        }
    });

    auto change = [&](std::string_view prefer = {}) {
        view.cancel_visual();
        view.reload(prefer);
        status.clear();
        schedule(false);
    };
    auto copy = [&](const std::vector<Task>& tasks) {
        if (tasks.empty()) { status = "No tasks to copy"; return; }
        clipboard_write(markdown(tasks));
        status = "Copied " + std::to_string(tasks.size());
        view.cancel_visual();
    };
    auto command = [&](const Command& command) {
        if (view_command(view, command)) return;
        if (command.name == "q") screen.ExitLoopClosure()();
        else if (command.name == "w" || command.name == "sync") { status = "Syncing…"; schedule(true); }
        else if (command.name == "yank" && command.argument == "all") copy(storage.list({Filter::all, Sort::manual, {}, {}}));
        else if (command.name == "yank" && command.argument.empty()) copy(view.selected_tasks());
        else if (!command.name.empty()) throw InputError("Unknown command: " + command.name);
    };
    auto prompt = [&](InputMode mode) {
        if (mode == InputMode::edit && !view.current()) return;
        input_mode = mode;
        command_completion.reset();
        input_id = view.current() ? view.current()->id : "";
        text_entry = mode == InputMode::edit ? view.current()->title :
            mode == InputMode::search ? view.query.search : "";
        input->TakeFocus();
    };
    auto accept = [&] {
        auto mode = input_mode;
        if (mode == InputMode::edit) {
            storage.edit({input_id}, {{"title", text_entry}});
            change(input_id);
        } else if (mode == InputMode::search) {
            view.search(text_entry);
        } else if (mode == InputMode::command) {
            auto parsed = parse_command(text_entry);
            status.clear();
            command(parsed);
        } else {
            auto anchor = (mode == InputMode::above || mode == InputMode::below) ? input_id : "";
            auto task = storage.add({{text_entry, false, {}, {}}}, anchor, mode == InputMode::above).front();
            if (view.query.filter == Filter::completed) view.query.filter = Filter::pending;
            change(task.id);
        }
        input_mode = InputMode::none;
    };

    auto render = Renderer(input, [&] {
        const auto accent = Color::RGB(151, 222, 191);
        const auto quiet = Color::RGB(153, 175, 167);
        Elements lines;
        for (int index = 0; index < static_cast<int>(view.tasks.size()); ++index) {
            const auto& task = view.tasks[index];
            auto title = text(task.title);
            if (task.completed) title = title | dim | strikethrough;
            auto line = hbox({
                text(view.row() == index ? " › " : "   ") | color(accent),
                text(task.completed ? "[x]  " : "[ ]  ") | color(accent),
                title | flex,
                text(task.tags.empty() ? "" : " #" + task.tags.front() + " ") | color(quiet)
            });
            if (view.is_selected(index)) line = line | bgcolor(Color::RGB(41, 68, 56));
            if (view.row() == index) line = line | focus;
            lines.push_back(std::move(line));
        }
        if (lines.empty()) lines.push_back(text(view.query.search.empty() ? "   No tasks here" : "   No matching tasks") | dim);
        std::string mode = view.visual() ? "VISUAL LINE" : "NORMAL";
        if (input_mode == InputMode::search) mode = "SEARCH";
        else if (input_mode == InputMode::command) mode = "COMMAND";
        else if (input_mode != InputMode::none) mode = "INSERT";
        if (!keys.prefix().empty()) mode += "  " + std::string(keys.prefix());
        auto filter = view.query.filter == Filter::pending ? "Pending" :
                      view.query.filter == Filter::completed ? "Done" : "All";
        Elements body{
            hbox({text(" UniTodo ") | bold | color(accent), filler(),
                  text(std::string(filter) + " · " + std::to_string(view.tasks.size()) + " ") | color(quiet)}),
            separator(),
            vbox(std::move(lines)) | vscroll_indicator | yframe | flex
        };
        if (input_mode != InputMode::none) {
            auto label = input_mode == InputMode::search ? "/" : input_mode == InputMode::command ? ":" : "›";
            body.push_back(hbox({text(std::string(" ") + label + " ") | color(accent), input->Render() | flex}));
        }
        body.push_back(separator());
        body.push_back(hbox({text(" " + mode + " ") | bold | color(accent), filler(),
                            text(status.empty() ? "j/k  a/e  Enter  d  H/L  V  yy  /  R " : status + " ") | color(quiet)}));
        return vbox(std::move(body));
    });

    auto events = CatchEvent(render, [&](Event event) {
        try {
            if (event == Event::Custom) {
                auto previous = storage.data_version();
                if (version != previous) { version = previous; view.reload(); }
                std::lock_guard guard(mutex);
                if (!sync_message.empty()) status = std::move(sync_message);
                sync_message.clear();
                return true;
            }
            if (input_mode != InputMode::none) {
                if (event == Event::Escape) { input_mode = InputMode::none; keys.reset(); return true; }
                if (event == Event::Return) { accept(); return true; }
                if (input_mode == InputMode::command && (event == Event::Tab || event == Event::TabReverse)) {
                    text_entry = command_completion.cycle(text_entry, event == Event::TabReverse);
                    cursor = static_cast<int>(text_entry.size());
                    return true;
                }
                return false;
            }
            auto name = key_name(event);
            auto act = keys.feed(name);
            if (act == Action::previous_filter || act == Action::next_filter) {
                view.query.filter = cycle_filter(view.query.filter, act == Action::previous_filter);
                view.cancel_visual();
                view.reload();
                keys.reset();
                return true;
            }
            if (view.navigate(act, std::max(1, screen.dimy() / 2 - 2))) return true;
            if (view.visual() && keys.prefix() == "y") { keys.reset(); act = Action::yank; }
            switch (act) {
                case Action::add: prompt(InputMode::add); break;
                case Action::below: prompt(InputMode::below); break;
                case Action::above: prompt(InputMode::above); break;
                case Action::edit: prompt(InputMode::edit); break;
                case Action::search: prompt(InputMode::search); break;
                case Action::command: prompt(InputMode::command); break;
                case Action::sync: command({"sync", {}}); break;
                case Action::visual: view.toggle_visual(); break;
                case Action::escape:
                    if (view.visual()) view.cancel_visual();
                    else view.search({});
                    break;
                case Action::toggle: storage.complete(view.selected_ids()); change(); break;
                case Action::remove: storage.remove(view.selected_ids()); change(); break;
                case Action::undo: if (storage.undo()) change(); else status = "Nothing to undo"; break;
                case Action::move_down:
                case Action::move_up: {
                    if (view.query.sort != Sort::manual) throw InputError("Use :sort manual before moving tasks");
                    auto next = view.row() + (act == Action::move_up ? -1 : 1);
                    if (view.current() && next >= 0 && next < static_cast<int>(view.tasks.size())) {
                        storage.move(view.current()->id, view.tasks[next].id);
                        change();
                    }
                    break;
                }
                case Action::yank: copy(view.selected_tasks()); break;
                case Action::yank_all: command({"yank", "all"}); break;
                case Action::paste: {
                    const auto tasks = storage.add(parse_markdown(clipboard_read(), true),
                                                   view.current() ? view.current()->id : "");
                    if (!tasks.empty()) change(tasks.front().id);
                    else status = "Clipboard is empty";
                    break;
                }
                default: return !name.empty();
            }
        } catch (const std::exception& error) {
            status = error.what();
        }
        return true;
    });
    auto stop = [&] {
        {
            std::lock_guard guard(mutex);
            stopping = true;
        }
        condition.notify_one();
        worker.join();
    };
    try {
        screen.Loop(events);
    } catch (...) {
        stop();
        throw;
    }
    stop();
}

}
