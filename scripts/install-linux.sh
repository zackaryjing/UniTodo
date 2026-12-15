#!/bin/sh
set -eu

project=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
build_dir=${1:-"$project/build"}
prefix=${UNITODO_PREFIX:-"$HOME/.local"}
data_home=${XDG_DATA_HOME:-"$HOME/.local/share"}
config_home=${XDG_CONFIG_HOME:-"$HOME/.config"}

if [ ! -x "$build_dir/unitodo" ] || [ ! -x "$build_dir/todo" ]; then
    cmake -S "$project" -B "$build_dir" -DCMAKE_BUILD_TYPE=Release -DUNITODO_SERVER=OFF
    cmake --build "$build_dir" --parallel 4
fi
install -d "$prefix/bin" "$data_home/applications"
install -m 755 -s "$build_dir/todo" "$prefix/bin/todo"
install -m 755 -s "$build_dir/unitodo" "$prefix/bin/unitodo"

# Escape the absolute executable path for the desktop entry Exec field.
desktop_exe=$(python3 -c 'import sys; print(sys.argv[1].replace("\\", "\\\\\\\\").replace(chr(34), "\\\\\"").replace(chr(36), "\\\\$").replace(chr(96), "\\\\`").replace("%", "%%"))' "$prefix/bin/unitodo")
cat > "$data_home/applications/unitodo.desktop" <<DESKTOP
[Desktop Entry]
Type=Application
Name=UniTodo
Comment=Vim task list
Exec="$desktop_exe" --show
Icon=checkbox-checked-symbolic
Terminal=false
Categories=Utility;
StartupWMClass=unitodo
Actions=QuickAdd;

[Desktop Action QuickAdd]
Name=Quick add
Exec="$desktop_exe" --quick
DESKTOP

install -d "$config_home/autostart"
autostart_file="$config_home/autostart/unitodo.desktop"
autostart_hidden=false
if [ -f "$autostart_file" ] && grep -Eiq '^[[:space:]]*(Hidden[[:space:]]*=[[:space:]]*true|X-GNOME-Autostart-enabled[[:space:]]*=[[:space:]]*false)[[:space:]]*$' "$autostart_file"; then
    autostart_hidden=true
fi
cat > "$autostart_file" <<DESKTOP
[Desktop Entry]
Type=Application
Name=UniTodo
Exec="$desktop_exe" --show
TryExec=$prefix/bin/unitodo
Icon=checkbox-checked-symbolic
Terminal=false
Hidden=$autostart_hidden
DESKTOP

case "${XDG_CURRENT_DESKTOP:-}" in
    *GNOME*)
        if [ "${UNITODO_SKIP_SHORTCUTS:-0}" != 1 ]; then
            "$project/scripts/linux-shortcuts.py" "$prefix/bin/unitodo" --preserve-bindings
        fi
        ;;
esac
printf 'Installed %s and %s\n' "$prefix/bin/todo" "$prefix/bin/unitodo"
