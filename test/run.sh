#!/bin/sh
# Builds the calculations for the PC with the NDK's own compiler and runs them in Docker Desktop's WSL.
# Usage: sh test/run.sh test|frame [arguments]. NDK: where the Android NDK is.
set -e
cd "$(dirname "$0")/.."
NDK=${NDK:-$HOME/android-ndk/android-ndk-r27d}
OUT=${OUT:-$PWD/out}
mkdir -p "$OUT"
NAME=$1; shift
"$NDK"/toolchains/llvm/prebuilt/*/bin/clang --target=x86_64-linux-android28 -static -O2 -Wall -Wextra -Wshadow -o "$OUT/$NAME" test/$NAME.c src/core/*.c -lm
case "$(uname -s)" in
MINGW*|MSYS*) MSYS_NO_PATHCONV=1 wsl.exe -d docker-desktop --cd "$(cygpath -w "$OUT")" -e "./$NAME" "$@" ;;
*) (cd "$OUT" && "./$NAME" "$@") ;;
esac
