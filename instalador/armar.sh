#!/bin/bash
# Arma el instalador y el ZIP (Linux, con nsis y zip): armar.sh <dll> <version> <carpeta de salida> [sufijo del nombre, p. ej. -beta2]
set -e
R="$(cd "$(dirname "$0")/.." && pwd)"; T=$(mktemp -d); D="$T/guestbridge"
mkdir -p "$D/bin/64bit" "$3"; cp "$1" "$D/bin/64bit/guestbridge.dll"; cp "$1" "$D/guestbridge.dll"; cp -r "$R/data" "$D/data"
cp "$R/LICENSE" "$D/data/licencias/GPL-2.0.txt"; cp "$R/instalador/LEEME-README.txt" "$T/"; chmod -R u+rw,go+r "$T"
S="$(cd "$3" && pwd)"
makensis -V${NSISV:-2} -INPUTCHARSET UTF8 -DVERSION="$2" -DORIGEN="$D" -DSALIDA="$S/GuestBridge-$2$4-Setup.exe" "$R/instalador/guestbridge.nsi"
rm -f "$S/GuestBridge-$2$4.zip"; (cd "$T" && zip -qr "$S/GuestBridge-$2$4.zip" guestbridge LEEME-README.txt)
ls -la "$S"/GuestBridge-$2$4*
