#!/bin/sh
# Rebuild the portable BCD from the matching release and dependency sources.
set -eu

project_dir=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
archives=$(CDPATH= cd -- "${1:-$project_dir/release-deps}" && pwd)
output=${2:-"$project_dir/firmware/open/standalone/build/portable"}
mkdir -p -- "$output"
output=$(CDPATH= cd -- "$output" && pwd)
work=$(mktemp -d)
staged=
cleanup() {
    rm -rf -- "$work"
    if [ -n "$staged" ]; then rm -f -- "$staged"; fi
}
trap cleanup EXIT

: "${ARM_C_HEADERS:?absolute path to the ARM-EABI newlib headers}"
: "${RELEASE_VERSION:?release tag}"
: "${BOARD_WEB_VERSION:?version displayed by the firmware}"
: "${BCD_TIMESTAMP:?ISO build timestamp from the release notes}"
: "${BCD_STOCK:?absolute path to the TerraTec 6921 ZIP or BCD}"
case $RELEASE_VERSION in
    *[!A-Za-z0-9._-]*) echo "Invalid release tag." >&2; exit 1 ;;
esac

(cd "$archives" && sha256sum -c SHA256SUMS.txt)
python3 "$project_dir/firmware/open/network/tcp/fetch_lwip.py" \
    --archive "$archives/lwip.tar.gz" --destination "$work/lwip"
python3 "$project_dir/firmware/open/codec/build_libmad.py" --board-service \
    --archive "$archives/libmad_0.16.4.orig.tar.xz" --output "$work/libmad"
faad_dir=""
if [ -f "$archives/faad2-2.11.4.tar.gz" ]; then
    faad_dir="$work/faad"
    python3 "$project_dir/firmware/open/codec/build_faad.py" --board-service \
        --archive "$archives/faad2-2.11.4.tar.gz" --output "$faad_dir"
fi
opus_dir=""
if [ -f "$archives/opus-1.5.2.tar.gz" ]; then
    opus_dir="$work/opus"
    python3 "$project_dir/firmware/open/codec/build_opus.py" --board-service --silk-service \
        --headers "$ARM_C_HEADERS" --archive "$archives/opus-1.5.2.tar.gz" --output "$opus_dir"
fi
python3 "$project_dir/firmware/open/network/build_bearssl.py" --arm \
    --headers "$ARM_C_HEADERS" --archive "$archives/bearssl-0.6.tar.gz" \
    --destination "$work/bearssl"

tar -xf "$archives/b43-tools.tar.gz" -C "$work"
tar -xf "$archives/openfwwf-5.2.tar.gz" -C "$work"
assembler="$work/b43-tools-35fe4385a8d738874ef004fa47c5aa40b2c08b3e/assembler"
make -C "$assembler"
PATH="$assembler:$PATH" make -C "$work/openfwwf-5.2"

make -C "$project_dir/firmware/open/standalone" release \
    "BUILD=$work/build" "LWIP_SRC=$work/lwip" "LIBMAD_DIR=$work/libmad" \
    "FAAD_DIR=$faad_dir" "OPUS_DIR=$opus_dir" \
    "BEARSSL_DIR=$work/bearssl" "BOARD_WLAN_FW_DIR=$work/openfwwf-5.2" \
    "ARM_C_HEADERS=$ARM_C_HEADERS" "RELEASE_VERSION=$RELEASE_VERSION" \
    "BOARD_WEB_VERSION=$BOARD_WEB_VERSION" "BCD_TIMESTAMP=$BCD_TIMESTAMP" \
    "BCD_STOCK=$BCD_STOCK" BOARD_MAC=

name="openNoxon-90elf-v1.4-$RELEASE_VERSION.bcd"
staged=$(mktemp "$output/.bcd.XXXXXX")
cp -- "$work/build/$name" "$staged"
mv -- "$staged" "$output/$name"
staged=
sha256sum "$output/$name"
