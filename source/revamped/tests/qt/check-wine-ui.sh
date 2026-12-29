#!/usr/bin/env bash
# Standalone Linux smoke test for the shared Qt code, not a Windows build.
set -euo pipefail
cd "$(dirname "$0")/../../../.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
qt=$(pkg-config --variable=libexecdir Qt6Core)
src=source/modorganizer/src
installer=source/revamped/installer/qtui
read -r -a flags <<<"$(pkg-config --cflags --libs Qt6Widgets)"
# usertheme.cpp only uses uibase for logging. Keep the substitute local to
# this test and compile the production URL resolver unchanged.
cat >"$tmp/log.h" <<'STUB'
#pragma once
namespace MOBase { struct log {
 template<typename... T> static void warn(T&&...) {}
 template<typename... T> static void debug(T&&...) {}
}; }
STUB
"$qt/moc" "$src/usertheme.h" -o "$tmp/moc.cpp"
"${CXX:-c++}" -std=c++20 -fPIC -I"$tmp" "$src/usertheme.cpp" "$tmp/moc.cpp" \
    source/revamped/tests/qt/wine_ui_test.cpp "${flags[@]}" -o "$tmp/check"
"$tmp/check" source/revamped/themes/stylesheets
"$qt/rcc" "$installer/resources.qrc" -o "$tmp/res.cpp"
"${CXX:-c++}" -std=c++17 -fPIC "$installer/main.cpp" "$tmp/res.cpp" \
    "${flags[@]}" -o "$tmp/setup"
# Snapshot only. No installation or access to the user's normal settings.
for theme in dark light; do
    HOME="$tmp" XDG_CONFIG_HOME="$tmp/config" XDG_DATA_HOME="$tmp/data" \
        QT_QPA_PLATFORM=offscreen timeout 15 "$tmp/setup" --host /usr/bin/true \
        --theme "$theme" --snapshot "$tmp/$theme.png"
    test -s "$tmp/$theme.png"
done
if cmp -s "$tmp/light.png" "$tmp/dark.png"; then
    echo "Setup snapshots should differ" >&2
    exit 1
fi
echo "Setup snapshots passed (light and dark, no backend)"
