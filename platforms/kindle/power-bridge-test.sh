#!/usr/bin/env bash
set -euo pipefail
[[ $(uname -s) == Linux && $# == 1 ]] || { echo 'Run this check in the Linux verification container with an ignored scratch root.' >&2; exit 2; }
source_dir=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1"
scratch=$(mktemp -d "$1/power-bridge.XXXXXX")
cleanup() {
    local result=$?
    if [[ "$result" == 0 ]]; then
        cmake "-DPATHS=$scratch" -P "$source_dir/../cleanup.cmake"
    else
        echo "Power bridge failure evidence retained in $scratch" >&2
    fi
}
trap cleanup EXIT
trap 'exit 143' TERM
trap 'exit 130' INT
compile_flags=(-std=c11 -Wall -Wextra -Werror -O2)
case "${KOBALT_KINDLE_SANITIZE:-0}" in
    0) ;;
    1) compile_flags+=(-g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer) ;;
    *) echo 'KOBALT_KINDLE_SANITIZE must be 0 or 1' >&2; exit 2 ;;
esac
cc "${compile_flags[@]}" "$source_dir/power_bridge.c" -ldl -o "$scratch/bridge"
cc "${compile_flags[@]}" -shared -fPIC "$source_dir/power_bridge_test.c" -pthread -o "$scratch/liblipc.so.1"
export LD_LIBRARY_PATH="$scratch${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
ulimit -c 0
wait_for_events() {
    for ((attempt = 0; attempt < 300; ++attempt)); do
        [[ $(grep -c '^readyToSuspend$' "$scratch/output" || :) -ge 3 ]] && return 0
        sleep 0.01
    done
    return 1
}
: >"$scratch/output"
wait_for_events | timeout --kill-after=1s 3s "$scratch/bridge" >"$scratch/output" 2>"$scratch/errors"
[[ $(grep -c '^defer:2$' "$scratch/errors") == 2 ]] || { cat "$scratch/errors" >&2; echo 'Suspend deferral repeated within one sleep cycle.' >&2; exit 1; }
[[ $(grep -c '^readyToSuspend$' "$scratch/output") == 3 ]]
grep -q '^ready$' "$scratch/output"
grep -q '^closed$' "$scratch/errors"
for failure in FAKE_DUPLICATE FAKE_SUBSCRIBE_FAIL FAKE_REGISTER_FAIL; do
    result=0
    timeout --kill-after=1s 3s env "$failure=1" "$scratch/bridge" </dev/null >"$scratch/output" 2>"$scratch/errors" || result=$?
    [[ "$result" == 1 ]] && ! grep -q '^ready$' "$scratch/output" || { cat "$scratch/errors" >&2; exit 1; }
    if [[ "$failure" != FAKE_DUPLICATE ]]; then grep -q '^closed$' "$scratch/errors"; fi
done
# Firmware 5.13.5 times out when this live handle queries blanket.
# Readiness must depend on power subscriptions, not overlay-service polling.
timeout --kill-after=1s 3s env FAKE_OVERLAY_TIMEOUT=1 "$scratch/bridge" </dev/null >"$scratch/output" 2>"$scratch/errors"
grep -q '^ready$' "$scratch/output"
if grep -q 'overlay-query-timed-out\|^unload:' "$scratch/errors"; then
    echo 'Power bridge still owns stock screen overlays.' >&2
    exit 1
fi
echo 'Power bridge callback delivery, bounded sleep deferral and startup failure checks passed.'
