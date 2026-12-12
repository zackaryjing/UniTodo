#!/usr/bin/python3
import argparse
import shlex

import gi

gi.require_version("Gtk", "3.0")
from gi.repository import Gio, Gtk

KEYS = "org.gnome.settings-daemon.plugins.media-keys"
CUSTOM = KEYS + ".custom-keybinding"
ROOT = "/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/"


def accelerator(value):
    key, modifiers = Gtk.accelerator_parse(value)
    if not key:
        return ""
    return Gtk.accelerator_name(key, modifiers)


def main():
    parser = argparse.ArgumentParser(description="Register UniTodo GNOME shortcuts")
    parser.add_argument("binary", help="Absolute path to the installed unitodo executable")
    parser.add_argument("--focus", "--toggle", default="<Super>j")
    parser.add_argument("--quick", default="<Super><Shift>a")
    parser.add_argument("--pin", default="<Super><Shift>o")
    options = parser.parse_args()

    source = Gio.SettingsSchemaSource.get_default()
    if not source.lookup(KEYS, True) or not source.lookup(CUSTOM, True):
        parser.exit(0, "GNOME keyboard settings are unavailable.\n")
    settings = Gio.Settings.new(KEYS)
    paths = list(settings.get_strv("custom-keybindings"))
    choices = {
        ROOT + "unitodo-toggle/": ("Focus UniTodo", "--show", options.focus),
        ROOT + "unitodo-quick/": ("UniTodo quick add", "--quick", options.quick),
        ROOT + "unitodo-pin/": ("Toggle UniTodo always on top", "--pin", options.pin),
    }
    used = set()
    for path in paths:
        if path not in choices:
            binding = Gio.Settings.new_with_path(CUSTOM, path).get_string("binding")
            if binding:
                used.add(accelerator(binding))
    for name in (KEYS, "org.gnome.desktop.wm.keybindings", "org.gnome.shell.keybindings",
                 "org.gnome.mutter.keybindings", "org.gnome.mutter.wayland.keybindings"):
        schema = source.lookup(name, True)
        if schema:
            current = Gio.Settings.new(name)
            for key in schema.list_keys():
                value = current.get_value(key)
                if value.get_type_string() == "as":
                    used.update(accelerator(entry) for entry in value.unpack() if "<" in entry)

    for _, _, binding in choices.values():
        normalized = accelerator(binding)
        if not normalized or normalized in used:
            parser.error(f"{binding!r} is invalid or already assigned. Choose another shortcut.")
        used.add(normalized)

    for path, (name, argument, binding) in choices.items():
        item = Gio.Settings.new_with_path(CUSTOM, path)
        item.set_string("name", name)
        item.set_string("command", shlex.join([options.binary, argument]))
        item.set_string("binding", binding)
        if path not in paths:
            paths.append(path)
    settings.set_strv("custom-keybindings", paths)
    Gio.Settings.sync()


if __name__ == "__main__":
    main()
