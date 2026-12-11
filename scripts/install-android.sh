#!/bin/sh
set -eu
project=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
cd "$project/android"
./gradlew :app:assembleDebug
if [ -n "${ANDROID_HOME:-}" ] && [ -x "$ANDROID_HOME/platform-tools/adb" ]; then
    "$ANDROID_HOME/platform-tools/adb" install --no-streaming -r app/build/outputs/apk/debug/app-debug.apk
else
    adb install --no-streaming -r app/build/outputs/apk/debug/app-debug.apk
fi
