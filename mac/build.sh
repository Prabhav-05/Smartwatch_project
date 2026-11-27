#!/bin/sh
# Build an artifact; launching/replacing a running companion is a separate action.
set -eu
project_root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
output=${1:-"$project_root/mac/build/SmartWatchMac.app"}
if [ "$#" -gt 1 ]; then
    echo "Usage: sh mac/build.sh [output.app]" >&2
    exit 2
fi
export DEVELOPER_DIR=${DEVELOPER_DIR:-/Library/Developer/CommandLineTools}
mkdir -p "$output/Contents/MacOS"
cp "$project_root/mac/SmartWatchMac/Info.plist" "$output/Contents/Info.plist"
swiftc -parse-as-library -warnings-as-errors \
    -module-cache-path "${SWIFT_MODULE_CACHE_PATH:-/tmp/smartwatch-mac-build-cache}" \
    "$project_root/mac/SmartWatchMac/SmartWatchMacApp.swift" \
    "$project_root/mac/SmartWatchMac/WatchBLEManager.swift" \
    "$project_root/mac/SmartWatchMac/MediaMonitor.swift" \
    "$project_root/mac/SmartWatchMac/MediaRemote.swift" \
    -framework AppKit -framework CoreBluetooth -framework Foundation \
    -o "$output/Contents/MacOS/SmartWatchMac"
codesign -s - --entitlements "$project_root/mac/SmartWatchMac/SmartWatchMac.entitlements" -f "$output"
codesign --verify --strict "$output"
echo "Built and verified $output"
