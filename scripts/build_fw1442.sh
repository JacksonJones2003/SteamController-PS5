#!/usr/bin/env bash
# Build this fork for PS5 firmware 14.42 using PS5 Payload SDK commit dfcd88c.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
sdk_ref="dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0"
cache="$root/.build-cache"
sdk_src="$cache/ps5-payload-sdk-src"
sdk_prefix="$cache/ps5-payload-sdk-dfcd88c"
artifact_name="SteamController-PS5-fw1442.elf"

if [ -z "${LLVM_CONFIG:-}" ]; then
    if command -v brew >/dev/null 2>&1; then
        LLVM_CONFIG="$(brew --prefix llvm@18)/bin/llvm-config"
    elif command -v llvm-config-18 >/dev/null 2>&1; then
        LLVM_CONFIG="$(command -v llvm-config-18)"
    elif command -v llvm-config >/dev/null 2>&1; then
        LLVM_CONFIG="$(command -v llvm-config)"
    fi
fi
if [ -z "${LLVM_CONFIG:-}" ] || [ ! -x "$LLVM_CONFIG" ]; then
    echo "LLVM_CONFIG must point to an LLVM 18 llvm-config (set LLVM_CONFIG=...)." >&2
    exit 1
fi
export LLVM_CONFIG
export PATH="$(dirname "$LLVM_CONFIG"):$PATH"

if [ ! -d "$sdk_src/.git" ]; then
    mkdir -p "$cache"
    git clone https://github.com/ps5-payload-dev/sdk.git "$sdk_src"
fi
git -C "$sdk_src" fetch --quiet origin
git -C "$sdk_src" checkout --quiet "$sdk_ref"

marker="$sdk_prefix/.sdk-ref"
if [ ! -f "$sdk_prefix/toolchain/prospero.mk" ] || [ ! -f "$marker" ] || [ "$(cat "$marker")" != "$sdk_ref" ]; then
    rm -rf "$sdk_prefix"
    mkdir -p "$sdk_prefix"
    make -C "$sdk_src" clean >/dev/null 2>&1 || true
    make -C "$sdk_src" DESTDIR="$sdk_prefix" install
    printf '%s\n' "$sdk_ref" > "$marker"
fi

export PS5_PAYLOAD_SDK="$sdk_prefix"

make -C "$root/payload" clean
make -C "$root/payload"

mkdir -p "$root/dist"
cp "$root/payload/ghost-control-ps5.elf" "$root/dist/$artifact_name"
(
    cd "$root/dist"
    if command -v shasum >/dev/null 2>&1; then
        shasum -a 256 "$artifact_name"
    else
        sha256sum "$artifact_name"
    fi
) | tee "$root/dist/$artifact_name.sha256"

echo "Built $root/dist/$artifact_name with SDK $sdk_ref"
