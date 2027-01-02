#!/bin/bash
# Checks our C++ files for compile errors on Linux in seconds, instead of waiting for the build: clang against the game SDK
# and Microsoft's own headers (their NuGet packages, about 830 MB once, into $TOOLS). Finds no linker errors.
#   scripts/syntax-check.sh Code/SplitMenu.cpp ...        needs: clang-18 (clang-cl-18), cmake, curl, unzip, git
# Patched game files too, after one run: /tmp/ms/gen/generated/SplitTurret/*.cpp
set -e
TOOLS=${TOOLS:-/tmp/ms}; SDK=${SDK:-/tmp/sdk}
R=$(cd "$(dirname "$0")/.." && pwd)
KIT=$TOOLS/s/c/Include/10.0.26100.0; VC=$TOOLS/v/lib/native
if [ ! -d "$VC/include" ] || [ ! -d "$KIT" ]; then
    mkdir -p "$TOOLS"; cd "$TOOLS"
    curl -sfo v.zip https://api.nuget.org/v3-flatcontainer/visualcpptools.community.vs2017layout/14.11.25547/visualcpptools.community.vs2017layout.14.11.25547.nupkg
    curl -sfo s.zip https://api.nuget.org/v3-flatcontainer/microsoft.windows.sdk.cpp/10.0.26100.9457/microsoft.windows.sdk.cpp.10.0.26100.9457.nupkg
    unzip -qo v.zip '*/include/*' -d v; unzip -qo s.zip '*/Include/*' -d s; rm v.zip s.zip
    for d in um shared; do (cd "$KIT/$d"; for f in *.*; do l=${f,,}; [ -e "$l" ] || ln -s "$f" "$l"; done); done
fi
if [ ! -d "$SDK/Code" ]; then
    git clone -q https://github.com/ccomrade/c1-mod-sdk "$SDK"
    git -C "$SDK" checkout -q "$(grep -o 'CRYSIS_SDK_COMMIT[^0-9a-f]*[0-9a-f]\{40\}' "$R/CMakeLists.txt" | head -1 | grep -o '[0-9a-f]\{40\}$')"
fi
mkdir -p "$TOOLS/names" "$TOOLS/gen"
printf 'set(crysis_sdk_SOURCE_DIR %s)\nset(CMAKE_BINARY_DIR %s)\nset(CMAKE_CURRENT_SOURCE_DIR %s)\n' "$SDK" "$TOOLS/gen" "$R" > "$TOOLS/gen.cmake"
for patch in Objectives Combat Actor SplitScreen SplitTurret Hover; do echo "include($R/cmake/Patch$patch.cmake)"; done >> "$TOOLS/gen.cmake"
cmake -P "$TOOLS/gen.cmake"
check() { (cd "$R"; clang-cl-18 /Zs /std:c++17 /EHsc /W0 -Wno-everything -ferror-limit=0 -fmsc-version=1911 --target=x86_64-pc-windows-msvc -D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH \
    -D_CRT_SECURE_NO_WARNINGS -DNDEBUG -I"$TOOLS/names" -ICode -I"$TOOLS/gen/generated" -I"$SDK/Code/CryEngine/CryAction" -I"$SDK/Code/CryEngine/CryCommon" -I"$SDK/Code/Mod" -I"$SDK/Code/Mod/Menus" -I"$SDK/Code/Mod/HUD" \
    /imsvc "$VC/include" /imsvc "$VC/atlmfc/include" /imsvc "$KIT/ucrt" /imsvc "$KIT/um" /imsvc "$KIT/shared" /imsvc "$KIT/winrt" "$1" 2>&1) || true; }
bad=0
for file in "$@"; do
    # Windows does not care about capital letters in file names: a link under the name that is asked for.
    for try in 1 2 3 4 5 6 7 8 9 10 11 12; do
        out=$(check "$file")
        name=$(grep -o "fatal error: '[^']*' file not found" <<<"$out" | head -1 | cut -d"'" -f2 || true)
        [ -n "$name" ] || break
        real=$(find "$SDK/Code" "$KIT" "$VC/include" -iname "$(basename "$name")" | head -1)
        [ -n "$real" ] || break
        mkdir -p "$TOOLS/names/$(dirname "$name")"; ln -sf "$real" "$TOOLS/names/$name"
    done
    # Two places of the SDK that only Microsoft's compiler accepts.
    out=$(grep 'error' <<<"$out" | grep -v 'IGameFramework.h(31[123],\|ScreenEffects.h(30,\|errors\? generated' || true)
    if [ -n "$out" ]; then echo "$file"; echo "$out"; bad=1; else echo "$file: OK"; fi
done
exit $bad
