#!/bin/sh
# Downloads the Zstandard decompressor, used to install compressed packages (NSZ).
set -e

VERSION=1.5.7
SHA256=eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3

ROOT=$(cd "$(dirname "$0")/.." && pwd)
DEST="$ROOT/third_party/zstd"

if [ -f "$DEST/zstd.h" ]; then
    exit 0
fi

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

echo "Downloading Zstandard $VERSION..."
curl -fsSL -o "$TMP/zstd.tar.gz" "https://github.com/facebook/zstd/releases/download/v$VERSION/zstd-$VERSION.tar.gz"

if command -v sha256sum >/dev/null 2>&1; then
    ACTUAL=$(sha256sum "$TMP/zstd.tar.gz" | cut -d' ' -f1)
else
    ACTUAL=$(shasum -a 256 "$TMP/zstd.tar.gz" | cut -d' ' -f1)
fi
if [ "$ACTUAL" != "$SHA256" ]; then
    echo "Checksum mismatch for Zstandard archive: $ACTUAL" >&2
    exit 1
fi

tar xzf "$TMP/zstd.tar.gz" -C "$TMP"
mkdir -p "$DEST"
SRC="$TMP/zstd-$VERSION"
cp -R "$SRC/lib/common" "$SRC/lib/decompress" "$SRC/lib/zstd.h" "$SRC/lib/zstd_errors.h" "$SRC/LICENSE" "$DEST/"
echo "Zstandard $VERSION installed to third_party/zstd"
