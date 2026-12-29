#!/usr/bin/env bash
# Offline Qt test of the actual queue, hash reader and cache. No game, account,
# network service or Wine prefix is required.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/../../../modorganizer/src" && pwd)
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
# Stand in only for MO2's Windows-specific logging, formatting and OS thread
# priority calls. The queue's injectable host is in the test itself.
cat >"$build/log.h" <<'STUB'
#pragma once
namespace MOBase {
struct log {
  template <typename... A> static void info(A&&...) {}
  template <typename... A> static void warn(A&&...) {}
  template <typename... A> static void debug(A&&...) {}
};
}
STUB
cat >"$build/utility.h" <<'STUB'
#pragma once
#include <QString>
namespace MOBase {
inline QString localizedByteSize(qint64 bytes) { return QString::number(bytes); }
}
STUB
cat >"$build/Windows.h" <<'STUB'
#pragma once
constexpr int THREAD_MODE_BACKGROUND_BEGIN = 1, THREAD_MODE_BACKGROUND_END = 2,
              THREAD_PRIORITY_ERROR_RETURN = -1, THREAD_PRIORITY_BELOW_NORMAL = 3;
inline int GetCurrentThread() { return 0; }
inline int GetThreadPriority(int) { return 0; }
inline int SetThreadPriority(int, int) { return 0; }
STUB
moc=${MOC:-"$(pkg-config --variable=libexecdir Qt6Core)/moc"}
"$moc" "$src/wabbajackdownloads.h" -o "$build/moc.cpp"
"${CXX:-c++}" -std=c++20 -fPIC -O0 -I"$build" -I"$src" \
    "$src/wabbajackdownloads.cpp" "$src/wabbajackhash.cpp" \
    "$build/moc.cpp" "$here/wabbajack_queue_test.cpp" \
    $(pkg-config --cflags --libs Qt6Widgets Qt6Network Qt6Concurrent zlib) \
    -o "$build/wabbajack-test"
"$build/wabbajack-test"
