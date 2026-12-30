#!/bin/sh
# Fixes to vendored code that Linux ARM64 needs, applied to the checkout before configuring.
# Kept here (not in forks of every submodule) so updating the submodules stays a plain bump.
set -eu
cd "$(dirname "$0")/.."

# Dobby (Augment's hooking library): its arm64 closure bridge reaches its C handler with
# Apple-only relocations (@PAGE/@PAGEOFF) everywhere but Android. Any ELF can use the GOT form
# the Android branch uses.
f=pc/external/augment/vendor/dobby/source/TrampolineBridge/ClosureTrampolineBridge/arm64/closure_bridge_arm64.S
if [ -f "$f" ] && grep -q '^#if defined(__ANDROID__)$' "$f"; then
    sed -i 's/^#if defined(__ANDROID__)$/#if defined(__ANDROID__) || defined(__linux__)/' "$f"
    echo "prepare: Dobby arm64 closure bridge: GOT relocation on Linux"
fi
