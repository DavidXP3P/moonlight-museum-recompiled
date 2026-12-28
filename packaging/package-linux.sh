#!/bin/sh
# Builds the Linux release: a tarball and, when appimagetool is found, an AppImage of the same
# program, each with recomplauncher.json at its top (RecompLauncher reads it from there).
#
#   packaging/package-linux.sh VERSION [OUT_DIR]
#
# appimagetool: on PATH, or its path in $APPIMAGETOOL.  Build on the oldest system the release
# should run on (the CI uses Ubuntu 22.04, glibc 2.35).  No game files go into either package.
set -eu

version=${1:?usage: package-linux.sh VERSION [OUT_DIR]}
root=$(cd "$(dirname "$0")/.." && pwd)
out=${2:-$root/dist}
name=moonlight-museum-recompiled
build=$root/build-release
stage=$out/.stage

cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$build" -j"$(nproc)" --target "$name"

rm -rf "$stage"
mkdir -p "$stage/tar" "$stage/AppDir/usr/bin" "$stage/AppDir/usr/lib"

# The tarball: the program and its notes at the top.
install -m 755 "$build/$name" "$stage/tar/$name"
strip "$stage/tar/$name"
cp "$root/packaging/README.txt" "$stage/tar/README.txt"
cp "$root/LICENSE" "$stage/tar/LICENSE.txt"
cp "$root/third_party/rcheevos/LICENSE" "$stage/tar/LICENSE-rcheevos.txt"
python3 "$root/packaging/set-program.py" "$root/recomplauncher.json" "$stage/tar/recomplauncher.json" "$name"
tarball=$out/$name-$version-linux-x86_64.tar.gz
tar -C "$stage/tar" -czf "$tarball" .
echo "wrote $tarball"

# The AppImage: the same program, SDL2 inside (libcurl and zlib come with every desktop system).
tool=${APPIMAGETOOL:-$(command -v appimagetool || true)}
if [ -z "$tool" ]; then
    echo "appimagetool not found: no AppImage (set APPIMAGETOOL or put it on PATH)"
    rm -rf "$stage"
    exit 0
fi
app=$stage/AppDir
cp "$stage/tar/$name" "$app/usr/bin/$name"
sdl=$(ldd "$app/usr/bin/$name" | awk '/libSDL2-2\.0\.so/ { print $3 }')
[ -n "$sdl" ] && cp -L "$sdl" "$app/usr/lib/"
cp "$root/packaging/AppRun" "$app/AppRun"
cp "$root/packaging/$name.desktop" "$app/$name.desktop"
cp "$root/packaging/icon.png" "$app/$name.png"
cp "$root/packaging/README.txt" "$stage/tar/LICENSE.txt" "$stage/tar/LICENSE-rcheevos.txt" "$app/"
appimage=$out/$name-$version-linux-x86_64.AppImage
# RecompLauncher unpacks an AppImage into a plain folder and starts the program from there.
python3 "$root/packaging/set-program.py" "$root/recomplauncher.json" "$app/recomplauncher.json" AppRun
ARCH=x86_64 "$tool" --no-appstream "$app" "$appimage"
echo "wrote $appimage"
rm -rf "$stage"
