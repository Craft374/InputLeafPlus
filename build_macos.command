#!/bin/bash

set -euo pipefail
cd "$(dirname "$0")"

pause_on_exit() {
    status=$?
    trap - EXIT
    echo
    if [ "$status" -eq 0 ]; then
        echo "Build completed: $PWD/build/bundle/InputLeafPlus.app"
    else
        echo "Build failed. See the error above."
    fi
    if [ -t 0 ]; then
        read -r -p "Press Enter to close..." _
    fi
    exit "$status"
}
trap pause_on_exit EXIT

if pgrep -f "$PWD/build/bundle/InputLeafPlus.app/Contents/MacOS/" >/dev/null; then
    echo "InputLeafPlus가 켜져 있습니다. 앱을 완전히 종료한 뒤 다시 실행해 주세요."
    exit 1
fi

if ! xcode-select -p >/dev/null 2>&1; then
    echo "Xcode Command Line Tools are required. Run: xcode-select --install"
    exit 1
fi

if ! command -v brew >/dev/null 2>&1; then
    echo "Homebrew is required: https://brew.sh"
    exit 1
fi

required_packages=(cmake ninja qt)
missing_packages=()
for package in "${required_packages[@]}"; do
    if ! brew list --versions "$package" >/dev/null 2>&1; then
        missing_packages+=("$package")
    fi
done
if [ "${#missing_packages[@]}" -gt 0 ]; then
    brew install "${missing_packages[@]}"
fi

qt_root="$(brew --prefix qt)"
export PATH="$qt_root/bin:$PATH"
export CMAKE_PREFIX_PATH="$qt_root${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
export B_BUILD_TYPE=Release
export B_OSX_DEPLOYMENT_TARGET="$(sw_vers -productVersion | awk -F. '{print $1 "." $2}')"
export B_CMAKE_FLAGS="${B_CMAKE_FLAGS:-} -DCMAKE_OSX_ARCHITECTURES=arm64"

./clean_build.sh
