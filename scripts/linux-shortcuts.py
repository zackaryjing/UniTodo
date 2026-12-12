#!/usr/bin/python3
import argparse
import shlex

import gi

gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
from gi.repository import Gdk, Gio, Gtk

KEYS = "org.gnome.settings-daemon.plugins.media-keys"
CUSTOM = KEYS + ".custom-keybinding"
ROOT = "/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/"
FOCUS_PATH = ROOT + "unitodo-toggle/"


def accelerator(value):
    key, modifiers = Gtk.accelerator_parse(value)
    if not key:
        prefix, separator, letter = value.rpartition(">")
        if separator and len(letter) == 1:
            name = Gdk.keyval_name(Gdk.unicode_to_keyval(ord(letter.lower())))
            if name:
                key, modifiers = Gtk.accelerator_parse(prefix + separator + name)
    if not key:
        return ""
    return Gtk.accelerator_name(key, modifiers)


def portable_shortcut(binding):
    key, modifiers = Gtk.accelerator_parse(binding)
    if not key:
        return ""
    parts = [name for flag, name in (
        (Gdk.ModifierType.CONTROL_MASK, "Ctrl"), (Gdk.ModifierType.MOD1_MASK, "Alt"),
        (Gdk.ModifierType.SHIFT_MASK, "Shift"), (Gdk.ModifierType.SUPER_MASK | Gdk.ModifierType.META_MASK, "Meta"),
    ) if modifiers & flag]
    codepoint = Gdk.keyval_to_unicode(key)
    name = Gdk.keyval_name(key)
    aliases = {"space": "Space", "Page_Up": "PgUp", "Page_Down": "PgDown", "KP_Enter": "Enter"}
    if name in aliases:
        name = aliases[name]
    elif codepoint and chr(codepoint).isprintable():
        name = chr(codepoint).upper()
    return "+".join(parts + [name])


def main():
    parser = argparse.ArgumentParser(description="Register UniTodo GNOME shortcuts")
    parser.add_argument("binary", help="Absolute path to the installed unitodo executable")
    parser.add_argument("--focus", "--toggle", default="<Super>j")
    parser.add_argument("--quick", default="<Super><Shift>a")
    parser.add_argument("--pin", default="<Super><Shift>o")
    parser.add_argument("--read-focus", action="store_true")
    parser.add_argument("--focus-only", action="store_true")
    parser.add_argument("--preserve-bindings", action="store_true")
    options = parser.parse_args()

    source = Gio.SettingsSchemaSource.get_default()
    if not source.lookup(KEYS, True) or not source.lookup(CUSTOM, True):
        parser.exit(1 if options.read_focus or options.focus_only else 0, "GNOME keyboard settings are unavailable.\n")
    settings = Gio.Settings.new(KEYS)
    paths = list(settings.get_strv("custom-keybindings"))
    if options.read_focus:
        if FOCUS_PATH in paths:
            print(portable_shortcut(Gio.Settings.new_with_path(CUSTOM, FOCUS_PATH).get_string("binding")))
        return
    choices = {
        FOCUS_PATH: ("Focus UniTodo", "--show", options.focus),
        ROOT + "unitodo-quick/": ("UniTodo quick add", "--quick", options.quick),
        ROOT + "unitodo-pin/": ("Toggle UniTodo always on top", "--pin", options.pin),
    }
    if options.focus_only:
        choices = {FOCUS_PATH: choices[FOCUS_PATH]}
    elif options.preserve_bindings:
        for path, (name, argument, binding) in choices.items():
            if path in paths:
                current = Gio.Settings.new_with_path(CUSTOM, path).get_string("binding")
                choices[path] = (name, argument, current or binding)
    used = set()
    for path in paths:
        if path not in choices:
            binding = Gio.Settings.new_with_path(CUSTOM, path).get_string("binding")
            if binding:
                used.add(accelerator(binding))
    schemas = {KEYS, "org.gnome.desktop.wm.keybindings", "org.gnome.shell.keybindings",
               "org.gnome.mutter.keybindings", "org.gnome.mutter.wayland.keybindings"}
    fixed, _ = source.list_schemas(True)
    schemas.update(name for name in fixed if name.startswith("org.gnome.shell.extensions."))
    for name in schemas:
        schema = source.lookup(name, True)
        if schema:
            current = Gio.Settings.new(name)
            for key in schema.list_keys():
                value = current.get_value(key)
                if value.get_type_string() == "as":
                    used.update(accelerator(entry) for entry in value.unpack() if "<" in entry)
                elif value.get_type_string() == "s" and value.get_string().startswith("<"):
                    used.add(accelerator(value.get_string()))

    for path, (_, _, binding) in choices.items():
        normalized = accelerator(binding)
        if not normalized or normalized in used:
            parser.error(f"{binding!r} is invalid or already assigned. Choose another shortcut.")
        if path == FOCUS_PATH:
            key, modifiers = Gtk.accelerator_parse(normalized)
            shortcut_modifiers = (Gdk.ModifierType.CONTROL_MASK | Gdk.ModifierType.MOD1_MASK |
                                  Gdk.ModifierType.SHIFT_MASK | Gdk.ModifierType.SUPER_MASK | Gdk.ModifierType.META_MASK)
            modifier_keys = {Gdk.KEY_Control_L, Gdk.KEY_Control_R, Gdk.KEY_Alt_L, Gdk.KEY_Alt_R,
                             Gdk.KEY_Shift_L, Gdk.KEY_Shift_R, Gdk.KEY_Meta_L, Gdk.KEY_Meta_R,
                             Gdk.KEY_Super_L, Gdk.KEY_Super_R, Gdk.KEY_Hyper_L, Gdk.KEY_Hyper_R,
                             Gdk.KEY_ISO_Level3_Shift}
            if not modifiers & shortcut_modifiers or key == Gdk.KEY_Escape or key in modifier_keys:
                parser.error("Use a modifier and a key other than Esc.")
        used.add(normalized)

    if not settings.is_writable("custom-keybindings"):
        parser.error("GNOME custom shortcuts are read-only")
    for path, (name, argument, binding) in choices.items():
        item = Gio.Settings.new_with_path(CUSTOM, path)
        if not all(item.is_writable(key) for key in ("name", "command", "binding")):
            parser.error("This shortcut is read-only")
        item.set_string("name", name)
        item.set_string("command", shlex.join([options.binary, argument]))
        item.set_string("binding", accelerator(binding))
        if path not in paths:
            paths.append(path)
    settings.set_strv("custom-keybindings", paths)
    Gio.Settings.sync()


if __name__ == "__main__":
    main()
