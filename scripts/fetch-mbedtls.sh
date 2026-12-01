#!/bin/sh
# Downloads the Mbed TLS sources used for TLS, certificates and hashing.
set -e

VERSION=3.6.8
SHA256=bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b

ROOT=$(cd "$(dirname "$0")/.." && pwd)
DEST="$ROOT/third_party/mbedtls"

if [ -f "$DEST/include/mbedtls/version.h" ]; then
    exit 0
fi

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

echo "Downloading Mbed TLS $VERSION..."
curl -fsSL -o "$TMP/mbedtls.tar.bz2" \
    "https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-$VERSION/mbedtls-$VERSION.tar.bz2"

if command -v sha256sum >/dev/null 2>&1; then
    ACTUAL=$(sha256sum "$TMP/mbedtls.tar.bz2" | cut -d' ' -f1)
else
    ACTUAL=$(shasum -a 256 "$TMP/mbedtls.tar.bz2" | cut -d' ' -f1)
fi
if [ "$ACTUAL" != "$SHA256" ]; then
    echo "Checksum mismatch for Mbed TLS archive: $ACTUAL" >&2
    exit 1
fi

tar xjf "$TMP/mbedtls.tar.bz2" -C "$TMP"
mkdir -p "$DEST"
cp -R "$TMP/mbedtls-$VERSION/include" "$TMP/mbedtls-$VERSION/library" "$TMP/mbedtls-$VERSION/LICENSE" "$DEST/"
echo "Mbed TLS $VERSION installed to third_party/mbedtls"
