#!/bin/sh
set -eu

if [ "$#" -ne 3 ]; then
    printf 'Usage: %s WINDOWS_BUILD_ROOT QT_PREFIX VCPKG_ROOT\n' "$0" >&2
    printf 'Use WSL paths on mounted Windows drives, such as /mnt/c/Qt.\n' >&2
    exit 2
fi

project=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
mkdir -p "$1"
build_root=$(CDPATH='' cd -- "$1" && pwd)
qt_prefix=$(wslpath -w "$2")
vcpkg_root=$(wslpath -w "$3")
for path in "$(wslpath -w "$build_root")" "$qt_prefix" "$vcpkg_root"; do
    case "$path" in
        [A-Za-z]:\\*) ;;
        *) printf 'Use a path on a mounted Windows drive: %s\n' "$path" >&2; exit 2 ;;
    esac
done

stage="$build_root/source"
mkdir -p "$stage"
rsync -rc --delete --exclude=/build-windows/ \
    --include=/CMakeLists.txt --include=/vcpkg.json \
    --include='/core/***' --include='/cli/***' --include='/desktop/***' \
    --include='/tests/***' --include=/scripts/ --include=/scripts/build-windows.ps1 \
    --exclude='*' "$project/" "$stage/"

powershell=$(command -v powershell.exe || printf '%s' /mnt/c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe)
cd "$stage"
exec "$powershell" -NoProfile -ExecutionPolicy Bypass -File "$(wslpath -w scripts/build-windows.ps1)" \
    -QtPrefix "$qt_prefix" -VcpkgRoot "$vcpkg_root"
