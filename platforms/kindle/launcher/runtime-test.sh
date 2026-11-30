#!/bin/sh
set -eu
SCRIPT_DIR=$(CDPATH='' cd "$(dirname "$0")" && pwd -P)
SCRIPT=$SCRIPT_DIR/check-runtime.sh
mkdir -p "${1:?pass an ignored scratch directory}"
scratch=$(mktemp -d "$1/runtime-test.XXXXXX")
trap 'cmake "-DPATHS=$scratch" -P "$SCRIPT_DIR/../../cleanup.cmake"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
mkdir -p "$scratch/app/launcher" "$scratch/system/lib"
printf 'pw3\n' >"$scratch/app/launcher/runtime-target"
touch "$scratch/system/lib/ld-linux.so.3"
sh "$SCRIPT" "$scratch/app" "$scratch/system"
printf 'pw5\n' >"$scratch/app/launcher/runtime-target"
if sh "$SCRIPT" "$scratch/app" "$scratch/system"; then
    echo 'Hard-float package accepted a softfp-only system.' >&2; exit 1
fi
rm "$scratch/system/lib/ld-linux.so.3"
touch "$scratch/system/lib/ld-linux-armhf.so.3"
sh "$SCRIPT" "$scratch/app" "$scratch/system"
printf 'colorsoft\n' >"$scratch/app/launcher/runtime-target"
sh "$SCRIPT" "$scratch/app" "$scratch/system"
printf 'pw3\n' >"$scratch/app/launcher/runtime-target"
if sh "$SCRIPT" "$scratch/app" "$scratch/system"; then
    echo 'PW3 package accepted a hard-float-only system.' >&2; exit 1
fi
printf 'unknown\n' >"$scratch/app/launcher/runtime-target"
if sh "$SCRIPT" "$scratch/app" "$scratch/system"; then
    echo 'Unknown target accepted.' >&2; exit 1
fi
echo 'Kindle runtime preflight checks passed.'
