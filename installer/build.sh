#!/bin/sh
# Builds the installer download for Windows and macOS. Runs on Linux or macOS and needs Go and Python 3 with Pillow.
# usage: build.sh OUTPUT_DIRECTORY
set -eu
version=0.2.1
mkdir -p "$1"
out="$(cd "$1" && pwd)"
cd "$(dirname "$0")"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"${PYTHON:-python3}" ../tools/stage_payload.py payload
export CGO_ENABLED=0
build() { GOOS=$1 GOARCH=$2 go build -trimpath -buildvcs=false -ldflags "-s -w" -o "$work/$3" .; }
build windows amd64 "windows-x64/Hindsight Installer.exe"
build windows arm64 "windows-arm64/Hindsight Installer.exe"
build darwin arm64 "mac-apple-silicon/Hindsight Installer"
build darwin amd64 "mac-intel/Hindsight Installer"
cp ../docs/hindsight.md "$work/README.md"
mkdir "$work/Licenses"
cp ../LICENSE "$work/Licenses/Hindsight.txt"
cp licenses/*.txt "$work/Licenses/"
archive="$out/Hindsight-Installer-v$version.zip"
rm -f "$archive"
(cd "$work" && zip -q -9 -X -r "$archive" .)
unzip -tq "$archive"
