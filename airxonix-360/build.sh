#!/usr/bin/env bash
set -euo pipefail

cd -- "$(dirname -- "${BASH_SOURCE[0]}")"
sdk_root="$HOME/.local/share/signal-yard-xsdk"
sdk=${XSDK_ROOT:-"$sdk_root/xsdk"}
toolchain=${XSDK_TOOLCHAIN:-"$sdk_root/toolchain"}
if [[ ! -f "$sdk/cmake/xsdk.cmake" || ! -x "$toolchain/bin/powerpc-xsdk-elf-gcc" ]]; then
    printf 'Set XSDK_ROOT and XSDK_TOOLCHAIN to the XSDK checkout and compiler prefix.\n' >&2
    exit 1
fi

python3 stage_assets.py .. build/assets
python3 upscale_ui.py build/assets build/assets/ui.argb
make -C "$sdk" -j "${BUILD_JOBS:-8}" TOOLCHAIN="$toolchain/bin/powerpc-xsdk-elf-" build/libxsdk.a build/host/libxsc.so
cmake -S . -B build/objects -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$sdk/cmake/xsdk.cmake" -DXSDK_TOOLCHAIN="$toolchain"
cmake --build build/objects
install -m 644 build/objects/airxonix-title.xex build/airxonix-title.xex
install -m 644 build/objects/airxonix.xex build/airxonix.xex
install -m 644 "$sdk/LICENSE" build/XSDK-LICENSE.txt
install -m 644 "$sdk/THIRD_PARTY_NOTICES.md" build/THIRD-PARTY-NOTICES.md
