##
# JS8Net
# Copyright (C) 2026 Chris Olson AC9KH
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNUv3 General Public License as published by
# the Free Software Foundation.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://gnu.org>.

#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE}")/.." && pwd)"
VERSION="${1:-0.1.0}"
ARCH="$(dpkg --print-architecture)"
SO_PATH="$ROOT/build/libjs8bridge.so"

if [[ ! -f "$SO_PATH" ]]; then
  echo "Error: $SO_PATH not found. Run 'cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j' first." >&2
  exit 1
fi

STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT

install -d \
  "$STAGE/DEBIAN" \
  "$STAGE/usr/bin" \
  "$STAGE/usr/lib/js8net" \
  "$STAGE/usr/share/js8net/server" \
  "$STAGE/usr/share/js8net/clients" \
  "$STAGE/lib/systemd/system"

install -m 0755 "$SO_PATH" "$STAGE/usr/lib/js8net/libjs8bridge.so"
install -m 0644 "$ROOT"/server/*.py "$STAGE/usr/share/js8net/server/"
cp -R "$ROOT/clients/default" "$STAGE/usr/share/js8net/clients/"
install -m 0644 "$ROOT/packaging/js8net.service" "$STAGE/lib/systemd/system/js8net.service"

cat <<'LAUNCHER' > "$STAGE/usr/bin/js8net"
#!/usr/bin/env bash
set -euo pipefail
exec python3 /usr/share/js8net/server/js8server.py "$@"
LAUNCHER
chmod 0755 "$STAGE/usr/bin/js8net"

cat <<CONTROL > "$STAGE/DEBIAN/control"
Package: js8net
Version: $VERSION
Section: hamradio
Priority: optional
Architecture: $ARCH
Depends: python3, python3-aiohttp, libhamlib4 | libhamlib2, libasound2
Maintainer: JS8Call-improved Contributors
Description: Headless JS8 transceiver server and HTML5 WebSocket console
 Built on pure C++ JS8Core with a native miniaudio/Hamlib bridge and a
 single-port aiohttp HTTP/WebSocket server for browser-based operation.
CONTROL

cat <<'POSTINST' > "$STAGE/DEBIAN/postinst"
#!/bin/sh
set -e
if ! getent passwd js8net >/dev/null 2>&1; then
  adduser --system --group --no-create-home --home /var/lib/js8net js8net
fi
usermod -aG dialout,audio js8net || true
if command -v systemctl >/dev/null 2>&1; then
  systemctl daemon-reload || true
fi
POSTINST
chmod 0755 "$STAGE/DEBIAN/postinst"

cat <<'PRERM' > "$STAGE/DEBIAN/prerm"
#!/bin/sh
set -e
if command -v systemctl >/dev/null 2>&1; then
  systemctl stop js8net.service || true
  systemctl disable js8net.service || true
fi
PRERM
chmod 0755 "$STAGE/DEBIAN/prerm"

mkdir -p "$ROOT/dist"
OUT="$ROOT/dist/js8net_${VERSION}_${ARCH}.deb"
dpkg-deb --build --root-owner-group "$STAGE" "$OUT"
echo "Built package: $OUT"
