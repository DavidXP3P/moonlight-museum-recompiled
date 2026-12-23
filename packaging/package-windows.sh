#!/bin/sh
# Builds the Windows release in an MSYS2 UCRT64 shell: a zip with the program, the DLLs it needs
# (with their licences) and recomplauncher.json at its top.  No game files go into it.
#
#   packaging/package-windows.sh VERSION [OUT_DIR]
#
# Packages (pacman -S): mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,SDL2,curl,zlib} python zip
set -eu

version=${1:?usage: package-windows.sh VERSION [OUT_DIR]}
root=$(cd "$(dirname "$0")/.." && pwd)
out=${2:-$root/dist}
name=moonlight-museum-recompiled
build=$root/build-windows
stage=$out/.stage-windows

cmake -S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$build" --target "$name"

rm -rf "$stage"
mkdir -p "$stage" "$out"
cp "$build/$name.exe" "$stage/"
strip "$stage/$name.exe"
# Every DLL from the MSYS2 tree the program loads (SDL2, curl and what curl needs).  MSYS2's
# SDL2.dll is sdl2-compat, which loads SDL3.dll only at run time, so ldd can't see that one:
# it and its own DLLs are added by name.
dlls() { ldd "$@" | awk '{ print $3 }' | grep -i '/ucrt64/' | sort -u; }
{
    dlls "$stage/$name.exe"
    for dll in /ucrt64/bin/SDL3.dll; do
        if [ -f "$dll" ]; then echo "$dll"; dlls "$dll"; fi
    done
} | sort -u > "$out/.dlls"
while read -r dll; do cp "$dll" "$stage/"; done < "$out/.dlls"
echo "DLLs in the package:"; (cd "$stage" && ls *.dll)
# The licences of the MSYS2 packages those DLLs come from, in licenses/<package>/.
while read -r dll; do
    pkg=$(pacman -Qqo "$dll" 2>/dev/null) || continue
    [ -d "/ucrt64/share/licenses/$pkg" ] || continue
    mkdir -p "$stage/licenses/$pkg"
    cp -r "/ucrt64/share/licenses/$pkg/." "$stage/licenses/$pkg/"
done < "$out/.dlls"
rm -f "$out/.dlls"
sed 's/$/\r/' "$root/packaging/README.txt" > "$stage/README.txt"
sed 's/$/\r/' "$root/LICENSE" > "$stage/LICENSE.txt"
sed 's/$/\r/' "$root/third_party/rcheevos/LICENSE" > "$stage/LICENSE-rcheevos.txt"
python "$root/packaging/set-program.py" "$root/recomplauncher.json" "$stage/recomplauncher.json" "$name.exe"
zipfile=$out/$name-$version-windows-x64.zip
rm -f "$zipfile"
(cd "$stage" && zip -q -9 -r "$zipfile" .)
echo "wrote $zipfile"
ls "$stage"
rm -rf "$stage"
