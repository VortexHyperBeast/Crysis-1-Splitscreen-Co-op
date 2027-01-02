#!/bin/bash
# Compiles the test driver and the launcher on Linux as the build and Windows' PowerShell would (C# 5, .NET Framework), in seconds.
# The reference libraries come from NuGet once, into $TOOLS. Runs nothing.   needs: the dotnet 8 SDK, curl, unzip
set -e
TOOLS=${TOOLS:-/tmp/ms}; cd "$(dirname "$0")/.."
get() {   # package, version
    [ -d "$TOOLS/$1" ] && return
    mkdir -p "$TOOLS"
    curl -sfo "$TOOLS/$1.zip" "https://api.nuget.org/v3-flatcontainer/$1/$2/$1.$2.nupkg"
    unzip -qo "$TOOLS/$1.zip" -d "$TOOLS/$1"; rm "$TOOLS/$1.zip"
}
get microsoft.netframework.referenceassemblies.net48 1.0.3
get nefarius.vigem.client 1.21.256
R=$TOOLS/microsoft.netframework.referenceassemblies.net48/build/.NETFramework/v4.8
PADS=$(find "$TOOLS/nefarius.vigem.client" -name Nefarius.ViGEm.Client.dll | grep netstandard | head -1)
CSC=$(find "$(dirname "$(readlink -f "$(command -v dotnet)")")/sdk" -name csc.dll | head -1)
LIBS=(-r:"$R/mscorlib.dll" -r:"$R/System.dll" -r:"$R/System.Core.dll" -r:"$R/System.Drawing.dll" -r:"$R/System.Management.dll" -r:"$R/System.Windows.Forms.dll")
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
dotnet "$CSC" -nologo -nostdlib+ -langversion:5 -warn:4 -warnaserror+ -target:library -out:"$OUT/driver.dll" "${LIBS[@]}" -r:"$R/Facades/netstandard.dll" -r:"$PADS" scripts/split-drive/*.cs && echo "test driver: OK"
dotnet "$CSC" -nologo -nostdlib+ -langversion:5 -warn:4 -target:winexe -out:"$OUT/launcher.exe" "${LIBS[@]}" Code/Launcher/*.cs && echo "launcher: OK"
