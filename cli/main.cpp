#include "clipboard.hpp"
#include "network.hpp"
#ifdef UNITODO_TUI
#include "tui.hpp"
#endif

#include <CLI/CLI.hpp>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

using namespace todo;
namespace fs = std::filesystem;

struct ListOptions {
    bool all = false;
    bool completed = false;
    bool json = false;
    std::string tag;
    std::string sort = "manual";

    Query query(std::string search = {}) const {
        if (all && completed) throw InputError("Choose one of --all and --completed");
        auto filter = all ? Filter::all : completed ? Filter::completed : Filter::pending;
        return {filter, parse_sort(sort), std::move(search), tag};
    }
};

void list_options(CLI::App* command, ListOptions& options) {
    command->add_flag("-a,--all", options.all, "Include completed tasks");
    command->add_flag("--completed", options.completed, "Show completed tasks only");
    command->add_flag("--json", options.json, "Output JSON");
    command->add_option("--tag", options.tag, "Exact tag");
    command->add_option("--sort", options.sort, "manual, created or title");
}

void print_tasks(const std::vector<Task>& tasks, bool json) {
    if (json) {
        auto output = Json::array();
        for (const auto& task : tasks) output.push_back(task_json(task));
        std::cout << output.dump(2) << '\n';
        return;
    }
    for (std::size_t index = 0; index < tasks.size(); ++index) {
        const auto& task = tasks[index];
        std::cout << index + 1 << ' ' << (task.completed ? "[x] " : "[ ] ") << task.title;
        for (const auto& tag : task.tags) std::cout << "  #" << tag;
        std::cout << '\n';
    }
}

std::string task_id(Store& store, std::string_view value, bool all) {
    std::size_t number = 0;
    auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
    if (error == std::errc{} && end == value.data() + value.size()) {
        auto tasks = store.list({all ? Filter::all : Filter::pending, Sort::manual, {}, {}});
        if (number < 1 || number > tasks.size()) throw InputError("Task number is out of range");
        return tasks[number - 1].id;
    }
    auto tasks = store.list({Filter::all, Sort::manual, {}, {}});
    std::string result;
    for (const auto& task : tasks) {
        if (task.id.starts_with(value)) {
            if (!result.empty()) throw InputError("Task ID prefix matches several tasks");
            result = task.id;
        }
    }
    if (result.empty()) throw InputError("Task not found. Use a list number or UUID.");
    return result;
}

std::string input_text(std::istream& stream, std::size_t limit) {
    std::string result;
    char buffer[8192];
    while (stream) {
        stream.read(buffer, sizeof(buffer));
        result.append(buffer, static_cast<std::size_t>(stream.gcount()));
        if (result.size() > limit) throw InputError("Input is too large");
    }
    if (!stream.eof() || stream.bad()) throw InputError("Could not read input");
    return result;
}

int run(int argc, char** argv) {
    CLI::App app{"UniTodo · local-first tasks"};
    app.set_version_flag("--version", "UniTodo 0.1.0");
    app.require_subcommand(0, 1);
    std::string custom_home;
    app.add_option("--data-dir", custom_home, "Use a separate local database and sync configuration");

    ListOptions listing;
    auto* list = app.add_subcommand("list", "List tasks");
    list_options(list, listing);
    ListOptions searching;
    std::string search_text;
    auto* search = app.add_subcommand("search", "Search titles, notes and tags");
    search->add_option("text", search_text)->required();
    list_options(search, searching);

    Draft draft;
    auto* add = app.add_subcommand("add", "Add a task");
    add->add_option("title", draft.title)->required();
    add->add_option("--note", draft.note);
    add->add_option("--tag", draft.tags)->expected(1)->take_all();

    std::string edit_id;
    std::string title;
    std::string note;
    std::vector<std::string> tags;
    bool clear_tags = false;
    bool edit_all = false;
    auto* edit = app.add_subcommand("edit", "Change task fields");
    edit->add_option("task", edit_id)->required();
    auto* title_option = edit->add_option("title", title);
    auto* note_option = edit->add_option("--note", note);
    auto* tags_option = edit->add_option("--tag", tags, "Replace tags")->expected(1)->take_all();
    edit->add_flag("--clear-tags", clear_tags)->excludes(tags_option);
    edit->add_flag("--all", edit_all, "Resolve numbers using the all-tasks list");

    struct Target {
        CLI::App* command;
        std::string id;
        bool all = false;
    };
    Target done{app.add_subcommand("done", "Mark complete"), {}, false};
    Target reopen{app.add_subcommand("reopen", "Mark pending"), {}, true};
    Target toggle{app.add_subcommand("toggle", "Toggle completion"), {}, false};
    Target remove{app.add_subcommand("rm", "Delete a task"), {}, false};
    Target move{app.add_subcommand("move", "Move a task up or down"), {}, false};
    for (auto* target : {&done, &reopen, &toggle, &remove, &move}) {
        target->command->add_option("task", target->id)->required();
        target->command->add_flag("--all", target->all, "Resolve numbers using the all-tasks list");
    }
    std::string direction;
    move.command->add_option("direction", direction)->check(CLI::IsMember({"up", "down"}))->required();

    auto* undo = app.add_subcommand("undo", "Undo the most recent local change");
    auto* sync = app.add_subcommand("sync", "Exchange changes with the server");
    auto* status = app.add_subcommand("status", "Show sync and data status");
    bool status_json = false;
    status->add_flag("--json", status_json);

    std::string export_filter = "all";
    auto* export_md = app.add_subcommand("export", "Write Markdown checkboxes to stdout");
    export_md->add_flag("--md", "Markdown output");
    export_md->add_option("--filter", export_filter, "all, pending or completed");
    std::string copy_filter = "all";
    std::string copy_id;
    auto* copy = app.add_subcommand("copy", "Copy Markdown checkboxes to the clipboard");
    copy->add_option("task", copy_id, "Optional task number from the all-tasks list or UUID");
    copy->add_option("--filter", copy_filter, "all, pending or completed");

    std::string import_file;
    auto* import_md = app.add_subcommand("import", "Import Markdown checkboxes");
    import_md->add_option("file", import_file, "File or - for stdin")->required();
    std::string backup_path;
    auto* backup = app.add_subcommand("backup", "Take a consistent SQLite backup");
    backup->add_option("file", backup_path)->required();
    auto* config = app.add_subcommand("config", "Show or change sync settings");
    auto* setup = config->add_subcommand("set", "Pair this client with a sync URL");
    std::string url;
    std::string ca_path;
    bool token_stdin = false;
    setup->add_option("url", url)->required();
    setup->add_flag("--token-stdin", token_stdin, "Read the bearer token from stdin")->required();
    setup->add_option("--ca", ca_path, "PEM CA certificate when using a private CA");
    auto* disable = config->add_subcommand("disable", "Pause synchronization");
#ifdef UNITODO_TUI
    auto* tui = app.add_subcommand("tui", "Start the Vim terminal interface");
#endif

    CLI11_PARSE(app, argc, argv);
    try {
        auto directory = custom_home.empty() ? data_directory() : todo::utf8_path(custom_home);
        if (*config) {
            if (*setup) {
                Config settings{url, input_text(std::cin, 1024), {}};
                if (!ca_path.empty()) settings.ca = read_file(todo::utf8_path(ca_path), 128 * 1024);
                save_config(directory, std::move(settings));
            } else if (*disable) {
                save_config(directory, {});
            } else {
                auto settings = load_config(directory);
                std::cout << (settings.url.empty() ? "Local only" : settings.url) << '\n';
            }
            return 0;
        }
#ifdef UNITODO_TUI
        if (*tui) {
            run_tui(directory);
            return 0;
        }
#endif
        if (*sync) {
            synchronize(directory);
            std::cout << "Synced\n";
            return 0;
        }
        Store store(directory);
        if (*add) {
            auto created = store.add({draft});
            std::cout << created.front().id << '\n';
        } else if (*edit) {
            auto fields = Json::object();
            if (title_option->count()) fields["title"] = title;
            if (note_option->count()) fields["note"] = note;
            if (tags_option->count() || clear_tags) fields["tags"] = tags;
            if (fields.empty()) throw InputError("Specify a title, --note, --tag or --clear-tags");
            store.edit({task_id(store, edit_id, edit_all)}, fields);
        } else if (*move.command) {
            auto id = task_id(store, move.id, move.all);
            auto tasks = store.list({move.all ? Filter::all : Filter::pending, Sort::manual, {}, {}});
            auto found = std::find_if(tasks.begin(), tasks.end(), [&](const Task& task) { return task.id == id; });
            auto index = found - tasks.begin();
            auto next = index + (direction == "up" ? -1 : 1);
            if (found != tasks.end() && next >= 0 && next < static_cast<std::ptrdiff_t>(tasks.size())) {
                store.move(id, tasks[next].id);
            }
        } else if (*done.command) {
            store.complete({task_id(store, done.id, done.all)}, true);
        } else if (*reopen.command) {
            store.complete({task_id(store, reopen.id, reopen.all)}, false);
        } else if (*toggle.command) {
            store.complete({task_id(store, toggle.id, toggle.all)});
        } else if (*remove.command) {
            store.remove({task_id(store, remove.id, remove.all)});
        } else if (*undo) {
            std::cout << (store.undo() ? "Undone" : "Nothing to undo") << '\n';
        } else if (*status) {
            auto info = store.status();
            auto settings = load_config(directory);
            if (status_json) {
                std::cout << Json{{"data_dir", path_text(directory)}, {"url", settings.url},
                    {"queued", info.queued}, {"cursor", info.cursor}, {"synced_at", info.synced_at}}.dump(2) << '\n';
            } else {
                std::cout << path_text(directory) << '\n';
                if (settings.url.empty()) std::cout << "Local only\n";
                else std::cout << settings.url << " · " << info.queued << " queued · "
                               << (info.synced_at.empty() ? "Waiting for first sync" : info.synced_at) << '\n';
            }
        } else if (*export_md) {
            std::cout << markdown(store.list({parse_filter(export_filter), Sort::manual, {}, {}}));
        } else if (*copy) {
            auto tasks = store.list({parse_filter(copy_filter), Sort::manual, {}, {}});
            if (!copy_id.empty()) {
                auto id = task_id(store, copy_id, true);
                std::erase_if(tasks, [&](const Task& task) { return task.id != id; });
            }
            clipboard_write(markdown(tasks));
            std::cout << "Copied " << tasks.size() << " tasks\n";
        } else if (*import_md) {
            auto text = import_file == "-" ? input_text(std::cin, sync_body_limit) :
                read_file(todo::utf8_path(import_file), sync_body_limit);
            auto imported = store.add(parse_markdown(text));
            std::cout << "Imported " << imported.size() << " tasks\n";
        } else if (*backup) {
            auto file = todo::utf8_path(backup_path);
            store.backup(file);
            std::cout << path_text(file) << '\n';
        } else if (*search) {
            print_tasks(store.list(searching.query(search_text)), searching.json);
        } else {
            print_tasks(store.list(listing.query()), listing.json);
        }
    } catch (const std::exception& issue) {
        std::cerr << "todo: " << issue.what() << '\n';
        return 1;
    }
    return 0;
}

}

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    int count = 0;
    auto* args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (args) {
        std::vector<std::string> words;
        std::vector<char*> pointers;
        words.reserve(count);
        for (int index = 0; index < count; ++index) {
            auto size = WideCharToMultiByte(CP_UTF8, 0, args[index], -1, nullptr, 0, nullptr, nullptr);
            std::string word(size > 0 ? size : 1, '\0');
            if (size > 0) WideCharToMultiByte(CP_UTF8, 0, args[index], -1, word.data(), size, nullptr, nullptr);
            word.pop_back();
            words.push_back(std::move(word));
        }
        LocalFree(args);
        for (auto& word : words) pointers.push_back(word.data());
        pointers.push_back(nullptr);
        return run(count, pointers.data());
    }
#endif
    return run(argc, argv);
}
