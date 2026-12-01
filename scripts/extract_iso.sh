#!/usr/bin/env bash
# Usage: scripts/extract_iso.sh <path-to-EyeToy-Play-USA.iso>
# Extracts the disc into game/ (the runtime mounts cdrom0: on the ELF's directory).
source "$(dirname "$0")/common.sh"
ISO="${1:-}"
[ -f "$ISO" ] || { echo "usage: $0 <iso>"; exit 1; }
mkdir -p "$GAME_DIR"
bsdtar -xf "$ISO" -C "$GAME_DIR"
chmod -R u+w "$GAME_DIR"
[ -f "$ELF" ] || { echo "ELF not found after extraction: $ELF (is this the NTSC-U SCUS-97319 disc?)"; exit 1; }
echo "Extracted to $GAME_DIR"
# The port is built against this disc's executable only.
want=aeba6ae74e01512616f09358543472887563c6e9
have=$(sha1sum "$ELF" | cut -d' ' -f1)
[ "$have" = "$want" ] || { echo "error: $ELF SHA-1 is $have, expected $want (only the NTSC-U SCUS-97319 disc is supported)"; exit 1; }
echo "SCUS_973.19 SHA-1 OK ($have)"
