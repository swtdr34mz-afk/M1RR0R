#!/bin/bash
# Builds M1RR0R for Windows on Linux (needs g++-mingw-w64-x86-64 nasm make nsis libsimde-dev git curl unzip).
# Result: dist/M1RR0R-<version>-Windows-Setup.exe and dist/M1RR0R-<version>-Windows.zip
set -euo pipefail
cd "$(dirname "$0")"
VERSION=$(cat VERSION)
OBS=30.0.2       # headers: the plugin runs in this OBS and every newer one
FFMPEG=n7.1.6    # only its H.264 decoder, built in, so an OBS update with other FFmpeg files changes nothing
SCRCPY=5.2       # = SCRCPY_VERSION in src/plugin.cpp
SCRCPY_SHA=$(cat packaging/scrcpy.sha256)
X=x86_64-w64-mingw32
W=$PWD/build; mkdir -p "$W" dist
get() { [ -d "$W/$1" ] || git -c advice.detachedHead=false clone -q --depth 1 -b "$2" "$3" "$W/$1"; }
get obs "$OBS" https://github.com/obsproject/obs-studio
get ffmpeg "$FFMPEG" https://github.com/FFmpeg/FFmpeg
grep -q "SCRCPY_VERSION \"$SCRCPY\"" src/plugin.cpp

if [ ! -f "$W/ff/lib/libavcodec.a" ]; then
  mkdir -p "$W/ffb"; (cd "$W/ffb"
  ../ffmpeg/configure --prefix="$W/ff" --arch=x86_64 --target-os=mingw32 --cross-prefix=$X- --enable-cross-compile \
    --disable-everything --disable-programs --disable-doc --disable-avdevice --disable-avformat --disable-avfilter \
    --disable-swscale --disable-swresample --disable-postproc --disable-network --disable-autodetect \
    --enable-w32threads --disable-pthreads --enable-decoder=h264 --enable-static --disable-shared >/dev/null
  make -j"$(nproc)" install >/dev/null 2>"$W/ffmpeg.log")
fi
Z=$W/scrcpy.zip
[ -f "$Z" ] || curl -fsSL -o "$Z" "https://github.com/Genymobile/scrcpy/releases/download/v$SCRCPY/scrcpy-win64-v$SCRCPY.zip"
echo "$SCRCPY_SHA  $Z" | sha256sum -c --quiet
rm -rf "$W/scrcpy" && unzip -qo "$Z" -d "$W/scrcpy"; S=$W/scrcpy/scrcpy-win64-v$SCRCPY

# simde without the rest of /usr/include; obsconfig.h is made by OBS' own build and only needs to exist
mkdir -p "$W/inc"; ln -sfn /usr/include/simde "$W/inc/simde"; : > "$W/inc/obsconfig.h"
IFS=. read -r MA MI <<< "$VERSION"
sed "s/@MA@/$MA/g;s/@MI@/$MI/g;s/@V@/$VERSION/g" packaging/version.rc.in > "$W/version.rc"
$X-windres "$W/version.rc" -O coff -o "$W/version.o"
CXX="$X-g++ -std=c++17 -O2 -Wall -Wextra -DM1RR0R_VERSION=\"$VERSION\" -D_WIN32_WINNT=0x0A00 -isystem $W/obs/libobs -isystem $W/inc -I$W/ff/include"
$CXX -c src/adb.cpp -o "$W/adb.o"
$CXX -c src/plugin.cpp -o "$W/plugin.o"
# import library for obs.dll from the functions that are really used
$X-nm -u "$W/plugin.o" | awk '{print $2}' | sed 's/^__imp_//' | grep -E '^(obs_|gs_|blog$|bfree$|os_|video_format_|text_lookup_|bmalloc|base_)' | sort -u > "$W/used"
{ echo "LIBRARY obs.dll"; echo EXPORTS; cat "$W/used"; } > "$W/obs.def"
$X-dlltool -d "$W/obs.def" -l "$W/libobs.dll.a"
P=$W/M1RR0R; rm -rf "$P"; mkdir -p "$P/bin/64bit" "$P/data/adb"
$X-g++ -shared -s -static -o "$P/bin/64bit/M1RR0R.dll" "$W"/{adb,plugin,version}.o "$W/ff/lib/libavcodec.a" "$W/ff/lib/libavutil.a" \
  "$W/libobs.dll.a" packaging/M1RR0R.def -lws2_32 -lbcrypt 2>&1 || exit 1
cp -r data/locale data/cards "$P/data/"
cp "$S/scrcpy-server" "$P/data/scrcpy-server"
cp "$S"/{adb.exe,AdbWinApi.dll,AdbWinUsbApi.dll} "$P/data/adb/"
cp LICENSE "$P/data/LICENSE.txt"; cp packaging/THIRD-PARTY.txt "$P/data/"; cp "$S/LICENSE.txt" "$P/data/LICENSE-scrcpy.txt"
cp "$W/ffmpeg/COPYING.LGPLv2.1" "$P/data/LICENSE-FFmpeg.txt"
rm -f dist/*
(cd "$W" && zip -qr "$OLDPWD/dist/M1RR0R-$VERSION-Windows.zip" M1RR0R)
makensis -V2 -DVERSION="$VERSION" -DSRC="$P" -DOUT="$PWD/dist/M1RR0R-$VERSION-Windows-Setup.exe" packaging/setup.nsi
ls -la dist
