#!/usr/bin/env bash
set -euo pipefail
if [[ $# -gt 1 ]]; then echo "Usage: bash platforms/kindle/build.sh [pw5|pw3|colorsoft]" >&2; exit 2; fi
root=$(cd "$(dirname "$0")/../.." && pwd)
source "$root/platforms/kindle/target.sh"
kindle_target "${1:-pw5}"
image=${KOBALT_KINDLE_SDK_IMAGE:-$sdk_image}
[[ -n "$image" ]] || { echo 'PW3 requires a prepared kobuild softfp SDK; set KOBALT_KINDLE_PW3_SDK_IMAGE to its immutable image reference.' >&2; exit 1; }
export DOCKER_CONFIG=${DOCKER_CONFIG:-"$root/build/$fixture/docker-config"}
mkdir -p "$DOCKER_CONFIG"
jobs=${JOBS:-2}
source "$root/platforms/build-container.sh"
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo 'JOBS must be positive' >&2; exit 2; }
engine=${CONTAINER_ENGINE:-docker}
sdk_id=$("$engine" image inspect "$image" --format '{{.Id}}') || {
    echo "Kindle SDK image is unavailable locally: $image. Build it in kobuild or pull it first." >&2; exit 1;
}
info=$("${CMAKE_COMMAND:-cmake}" -P "$root/platforms/source-info.cmake")
KOBALT_BUILD_NUMBER=$(cmake -DPRINT_BUILD_NUMBER=ON -P "$root/platforms/source-info.cmake")
export KOBALT_BUILD_NUMBER
read -r commit modified _ <<< "$info"
cache=$("${CMAKE_COMMAND:-cmake}" -P "$root/dependencies/cache.cmake")
mkdir -p "$cache" "$root/build"
own_build_container "$root/build/$output-run.XXXXXX"
"$engine" run --cidfile "$container_run_dir/container.cid" --pull=never --platform linux/amd64 --init \
    --label kobalt.purpose=kindle-app --user "$(id -u):$(id -g)" -e KOBALT_BUILD_NUMBER -e HOME=/tmp \
    -e KOBALT_KINDLE_TARGET="$target" -e KOBALT_KINDLE_PRESET="$preset" -e KOBALT_KINDLE_OUTPUT="$output" -e JOBS="$jobs" -e CMAKE_BUILD_PARALLEL_LEVEL="$jobs" \
    -e KOBALT_KINDLE_QT=/sdk/qt -e KOBALT_KINDLE_QT_HOST=/sdk/qt-host \
    -e KOBALT_SOURCE_COMMIT="$commit" -e KOBALT_SOURCE_MODIFIED="$modified" -e KOBALT_SDK_ID="$sdk_id" \
    -v "$root:/work" -v "$cache:/dependency-cache" \
    --workdir /work/platforms/kindle "$image" bash -euc '
        mkdir -p /work/build/$KOBALT_KINDLE_OUTPUT
        exec 9>/work/build/$KOBALT_KINDLE_OUTPUT/application.lock
        flock -n 9 || { echo "Kindle output is already in use" >&2; exit 1; }
        cmake --preset "$KOBALT_KINDLE_PRESET" -DKOBALT_DEPENDENCY_JOBS="$JOBS" \
            -DKOBALT_DEPENDENCY_CACHE=/dependency-cache -DKOBALT_SDK_ID="$KOBALT_SDK_ID" \
            -DKOBALT_BUILD_NUMBER="$KOBALT_BUILD_NUMBER" -DKOBALT_COMMIT="$KOBALT_SOURCE_COMMIT" -DKOBALT_COMMIT_MODIFIED="$KOBALT_SOURCE_MODIFIED"
        cmake --build --preset "$KOBALT_KINDLE_PRESET" --parallel "$JOBS"
        cmake --install /work/build/$KOBALT_KINDLE_OUTPUT
        cmake -DBUILD=/work/build/$KOBALT_KINDLE_OUTPUT -DSDK=/sdk -DTARGET="$KOBALT_KINDLE_TARGET" -P package.cmake
        mkdir -p /work/build/$KOBALT_KINDLE_OUTPUT/sdk-platforms
        cp /sdk/qt/plugins/platforms/libqoffscreen.so /work/build/$KOBALT_KINDLE_OUTPUT/sdk-platforms/
    '
