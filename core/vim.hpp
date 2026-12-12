#pragma once

#include "store.hpp"

#include <string_view>

namespace todo {

Filter cycle_filter(Filter current, bool backwards);

enum class Action {
    none, up, down, first, last, page_up, page_down, edit, below, above, remove, toggle,
    undo, move_down, move_up, yank, yank_all, paste, visual, search, next, previous, command, escape, add,
    previous_filter, next_filter, sync
};

class Keymap {
public:
    Action feed(std::string_view key);
    void reset() { prefix_ = {}; }
    std::string_view prefix() const { return prefix_; }

private:
    std::string_view prefix_;
};

class TaskView {
public:
    explicit TaskView(Store& storage) : store(storage) { reload(); }
    void reload(std::string_view prefer = {});
    void select(int index);
    bool navigate(Action action, int page);
    void search(std::string value);
    void toggle_visual();
    void cancel_visual();
    bool visual() const { return !anchor_.empty(); }
    int row() const { return row_; }
    const Task* current() const;
    std::vector<std::string> selected_ids() const;
    std::vector<Task> selected_tasks() const;
    bool is_selected(int index) const;

    Store& store;
    Query query;
    std::vector<Task> tasks;

private:
    int first_selected() const;
    int last_selected() const;
    int anchor_row() const;

    int row_ = -1;
    std::string anchor_;
};

struct Command {
    std::string name;
    std::string argument;
};
Command parse_command(std::string_view text);
bool view_command(TaskView& view, const Command& command);

}
