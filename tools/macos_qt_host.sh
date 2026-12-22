#!/usr/bin/env bash
# The ARM dependency bundle has Intel-only host tools. Its QML scanner
# needs AVX, so use Qt's matching universal tools with the ARM libraries.
set -euo pipefail

test "$(uname -m)" = arm64
cache="${RUNNER_TEMP}/qt-archives"
dest="${RUNNER_TEMP}/qt-host"
mkdir -p "$cache" "$dest"

extract_module() {
    local module=$1 checksum=$2 package=qt.qt6.653
    if [[ "$module" == qtshadertools ]]; then
        package="$package.qtshadertools"
    fi
    local archive="$cache/$module.7z"
    local base="https://download.qt.io/online/qtsdkrepository/mac_x64/desktop/qt6_653"
    local file="6.5.3-0-202309260341$module-MacOS-MacOS_12-Clang-MacOS-MacOS_12-X86_64-ARM64.7z"
    if [[ ! -f "$archive" ]]; then
        curl -fsSL --retry 3 --retry-all-errors --connect-timeout 15 --max-time 180 \
            "$base/$package.clang_64/$file" -o "$archive"
    fi
    echo "$checksum  $archive" | shasum -a 256 -c -
    tar -xf "$archive" -C "$dest"
}

extract_module qtbase d861a82acfc2015e7fb48c20087a1066e7af31932dd99ba272169b3ae4c8b386
extract_module qtdeclarative 11f4015d779a4a3fea66388c2b47fff5393452fe09328372e0bb7fc4bdedcf31
extract_module qtshadertools 2060330bbb9117b7dad4e1213d80cf2aa0dc952f1d0e62c7bd382d13934ddc5b

host="$dest/6.5.3/macos"
"$host/libexec/moc" -v
"$host/libexec/qmlimportscanner" -rootPath "$host/libexec" > /dev/null
echo "cmake_args=-DQT_HOST_PATH=$host -DQT_HOST_PATH_CMAKE_DIR=$host/lib/cmake" >> "$GITHUB_OUTPUT"
