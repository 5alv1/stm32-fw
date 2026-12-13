#!/bin/sh
# fetch_vendor.sh <vendor-dir> <device-repo>...
#
# Shallow-clones the only third-party code the build needs: ARM's CMSIS core
# headers and ST's device headers for a family. Nothing else from ST.
# Pin versions with CMSIS_REF=<tag> / DEVICE_REF=<tag> (default: latest).
# Already-present repos are left alone; delete one to re-fetch it.
set -eu
dir=$1; shift
mkdir -p "$dir"

clone() { # url dest ref [sparse-path]
    if [ -d "$2/.git" ]; then echo "  have    $2"; return; fi
    echo "  fetch   $1"
    if [ -n "${4:-}" ]; then
        git clone -q --depth 1 --filter=blob:none --sparse ${3:+--branch "$3"} "$1" "$2"
        git -C "$2" sparse-checkout set "$4"
    else
        git clone -q --depth 1 ${3:+--branch "$3"} "$1" "$2"
    fi
}

clone https://github.com/ARM-software/CMSIS_6 "$dir/CMSIS_6" "${CMSIS_REF:-}" CMSIS/Core/Include
for repo in "$@"; do
    clone "https://github.com/STMicroelectronics/$repo" "$dir/$repo" "${DEVICE_REF:-}"
done

# Record exactly what was fetched, for reproducible builds.
{
    for d in "$dir"/*/; do
        [ -d "$d/.git" ] && printf '%s %s\n' "$(basename "$d")" "$(git -C "$d" rev-parse HEAD)"
    done
} > "$dir/VERSIONS"
echo "  wrote   $dir/VERSIONS"
