#include "vim.hpp"

#include <iostream>
#include <stdexcept>

using namespace todo;

namespace {

void check(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

void verify() {
    Keymap keys;
    check(keys.feed("Space") == Action::none && keys.feed("y") == Action::yank, "Leader y");
    check(keys.feed("Space") == Action::none && keys.feed("p") == Action::paste, "Leader p");
    check(keys.feed("v") == Action::none && keys.feed("a") == Action::none &&
          keys.feed("g") == Action::yank_view, "vag copies the current view");
    check(keys.feed("Space") == Action::none && keys.feed("v") == Action::none &&
          keys.feed("a") == Action::none && keys.feed("g") == Action::yank_view, "Leader vag copies the current view");
    check(keys.feed("V") == Action::visual && keys.feed("Enter") == Action::toggle &&
          keys.feed("d") == Action::remove && keys.feed("R") == Action::sync, "Normal and visual key actions");
    check(keys.feed("v") == Action::none && keys.feed("Esc") == Action::escape &&
          keys.feed("a") == Action::add, "Escape clears a pending prefix");
    check(cycle_filter(Filter::pending, false) == Filter::all && cycle_filter(Filter::all, false) == Filter::completed &&
          cycle_filter(Filter::completed, false) == Filter::pending, "Forward filter cycling");
    check(cycle_filter(Filter::pending, true) == Filter::completed, "Backward filter cycling");

    constexpr CommandInfo desktop[] = {{"import", "[file|text]", "Import Markdown"}, {"settings", "", "Sync settings"}};
    const auto import = parse_command(":im text", desktop);
    check(import.name == "import" && import.argument == "text", "Unique desktop command prefix");
    check(parse_command(":set completed=true", desktop).name == "set", "Exact command takes precedence");
    try {
        parse_command(":se", desktop);
        throw std::runtime_error("Ambiguous command accepted");
    } catch (const InputError&) {}

    CommandCompletion completion;
    auto match = completion.cycle("se", false, desktop);
    check(match == "set", "First completion");
    match = completion.cycle(match, false, desktop);
    check(match == "settings", "Forward completion across command groups");
    check(completion.cycle(match, true, desktop) == "set", "Backward completion");
    check(completion.cycle("im text", false, desktop) == "im text", "Arguments remain editable");
}

}

int main() {
    try {
        verify();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
