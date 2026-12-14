#include "vim.hpp"

#include <algorithm>
#include <array>

namespace todo {

Action Keymap::feed(std::string_view key) {
    const auto previous = prefix_;
    reset();
    if (previous == "g" && key == "g") return Action::first;
    if ((previous == "y" || previous == "Space") && key == "y") return Action::yank;
    if (previous == "va" && key == "g") return Action::yank_view;
    if (previous == "v" && key == "a") {
        prefix_ = "va";
        return Action::none;
    }
    for (std::string_view prefix : {"g", "y", "v", "Space"}) {
        if (key == prefix) {
            prefix_ = prefix;
            return Action::none;
        }
    }
    static constexpr std::pair<std::string_view, Action> bindings[] = {
        {"j", Action::down}, {"k", Action::up}, {"Down", Action::down},
        {"Up", Action::up}, {"Home", Action::first}, {"End", Action::last},
        {"G", Action::last}, {"Ctrl+d", Action::page_down}, {"Ctrl+u", Action::page_up},
        {"PageDown", Action::page_down}, {"PageUp", Action::page_up}, {"e", Action::edit}, {"E", Action::details},
        {"Enter", Action::toggle}, {"o", Action::below}, {"O", Action::above},
        {"u", Action::undo},
        {"H", Action::previous_filter}, {"L", Action::next_filter},
        {"J", Action::move_down}, {"K", Action::move_up}, {"p", Action::paste},
        {"V", Action::visual}, {"/", Action::search}, {"n", Action::next},
        {"N", Action::previous}, {":", Action::command}, {"Esc", Action::escape},
        {"a", Action::add}, {"d", Action::remove}, {"Delete", Action::remove}, {"R", Action::sync}
    };
    for (const auto& [binding, action] : bindings) {
        if (key == binding) return action;
    }
    return Action::none;
}

Filter cycle_filter(Filter current, bool backwards) {
    constexpr std::array filters{Filter::pending, Filter::all, Filter::completed};
    auto index = std::find(filters.begin(), filters.end(), current) - filters.begin();
    return filters[(index + (backwards ? 2 : 1)) % filters.size()];
}

void TaskView::reload(std::string_view prefer) {
    std::string id(prefer);
    if (id.empty() && current()) id = current()->id;
    auto position = row_;
    tasks = store.list(query);
    if (!id.empty()) {
        auto found = std::find_if(tasks.begin(), tasks.end(), [&](const Task& task) { return task.id == id; });
        if (found != tasks.end()) position = static_cast<int>(found - tasks.begin());
    }
    select(position);
    if (anchor_row() == -1) cancel_visual();
}

void TaskView::select(int index) {
    row_ = tasks.empty() ? -1 : std::clamp(index, 0, static_cast<int>(tasks.size()) - 1);
}

bool TaskView::navigate(Action action, int page) {
    switch (action) {
        case Action::up: select(row_ - 1); return true;
        case Action::down: select(row_ + 1); return true;
        case Action::first: select(0); return true;
        case Action::last: select(static_cast<int>(tasks.size()) - 1); return true;
        case Action::page_up: select(row_ - page); return true;
        case Action::page_down: select(row_ + page); return true;
        case Action::next:
        case Action::previous:
            if (!query.search.empty() && !tasks.empty()) {
                const auto count = static_cast<int>(tasks.size());
                select((row_ + count + (action == Action::next ? 1 : -1)) % count);
            }
            return true;
        default: return false;
    }
}

void TaskView::search(std::string value) {
    query.search = std::move(value);
    cancel_visual();
    reload();
    select(0);
}

void TaskView::toggle_visual() {
    if (visual()) cancel_visual();
    else if (current()) anchor_ = current()->id;
}
void TaskView::cancel_visual() { anchor_.clear(); }

const Task* TaskView::current() const {
    return row_ < 0 || row_ >= static_cast<int>(tasks.size()) ? nullptr : &tasks[row_];
}

int TaskView::anchor_row() const {
    if (!visual()) return -1;
    auto index = std::find_if(tasks.begin(), tasks.end(), [&](const Task& task) { return task.id == anchor_; });
    return index == tasks.end() ? -1 : static_cast<int>(index - tasks.begin());
}

int TaskView::first_selected() const {
    auto anchor = anchor_row();
    return anchor < 0 ? row_ : std::min(row_, anchor);
}
int TaskView::last_selected() const { return std::max(row_, anchor_row()); }

std::vector<Task> TaskView::selected_tasks() const {
    if (!current()) return {};
    return {tasks.begin() + first_selected(), tasks.begin() + last_selected() + 1};
}

std::vector<std::string> TaskView::selected_ids() const {
    std::vector<std::string> ids;
    if (current()) {
        for (int index = first_selected(); index <= last_selected(); ++index) ids.push_back(tasks[index].id);
    }
    return ids;
}

bool TaskView::is_selected(int index) const {
    return index >= first_selected() && index <= last_selected();
}

std::span<const CommandInfo> common_commands() {
    static constexpr CommandInfo commands[] = {
        {"filter", "pending|all|completed", "Show tasks by completion state"},
        {"nohl", "", "Clear the task search"},
        {"q", "", "Hide the window or leave the TUI"},
        {"set", "completed=true|false", "Show all tasks or only pending ones"},
        {"sort", "manual|created|title", "Change task order"},
        {"sync", "", "Sync now"},
        {"tag", "[name]", "Filter by tag, or clear the tag filter"},
        {"w", "", "Sync now"},
        {"yank", "[all]", "Copy selected tasks or all tasks as Markdown"},
    };
    return commands;
}

namespace {
std::vector<std::string_view> matching_commands(std::string_view prefix, std::span<const CommandInfo> additional) {
    std::vector<std::string_view> matches;
    for (auto commands : {common_commands(), additional}) {
        for (const auto& command : commands) {
            if (command.name.starts_with(prefix)) matches.push_back(command.name);
        }
    }
    std::sort(matches.begin(), matches.end());
    return matches;
}
}

Command parse_command(std::string_view input, std::span<const CommandInfo> additional_commands) {
    auto text = trim(input);
    if (!text.empty() && text.front() == ':') text = trim(std::string_view(text).substr(1));
    auto split = text.find_first_of(" \t");
    Command command{text.substr(0, split), {}};
    if (split != std::string::npos) command.argument = trim(std::string_view(text).substr(split + 1));
    if (command.name.empty()) return command;

    auto matches = matching_commands(command.name, additional_commands);
    if (std::find(matches.begin(), matches.end(), command.name) != matches.end()) return command;
    if (matches.empty()) throw InputError("Unknown command: " + command.name);
    if (matches.size() > 1) {
        std::string choices(matches.front());
        for (auto match : std::span(matches).subspan(1)) {
            choices += ", ";
            choices += match;
        }
        throw InputError("Ambiguous command: " + command.name + " (" + choices + ")");
    }
    command.name = matches.front();
    return command;
}

void CommandCompletion::reset() {
    matches_.clear();
    completed_.clear();
    index_ = 0;
}

std::string CommandCompletion::cycle(std::string_view input, bool backwards, std::span<const CommandInfo> additional) {
    if (!matches_.empty() && input == completed_) {
        auto step = backwards ? matches_.size() - 1 : 1;
        index_ = (index_ + step) % matches_.size();
    } else {
        reset();
        auto prefix = input;
        if (prefix.starts_with(':')) prefix.remove_prefix(1);
        if (prefix.find_first_of(" \t") != std::string_view::npos) return std::string(input);
        matches_ = matching_commands(prefix, additional);
        if (matches_.empty()) return std::string(input);
        index_ = backwards ? matches_.size() - 1 : 0;
    }
    completed_ = input.starts_with(':') ? ":" : "";
    completed_ += matches_[index_];
    return completed_;
}

bool view_command(TaskView& view, const Command& command) {
    if (command.name == "filter") view.query.filter = parse_filter(command.argument);
    else if (command.name == "sort") view.query.sort = parse_sort(command.argument);
    else if (command.name == "tag") view.query.tag = command.argument;
    else if (command.name == "set" && command.argument == "completed=false") view.query.filter = Filter::pending;
    else if (command.name == "set" && command.argument == "completed=true") view.query.filter = Filter::all;
    else if (command.name == "nohl") {
        view.search({});
        return true;
    } else return false;

    view.cancel_visual();
    view.reload();
    return true;
}

}
