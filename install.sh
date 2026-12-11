#!/bin/bash
# Driver for the HP LaserJet Pro M12a (and M11/M13) on macOS.
# Generates the same print format as HP's official driver (ZjStream, 2 bits/pixel, JBIG).
# Usage (from the repository folder):  bash install.sh
set -euo pipefail

DEST="/Library/Printers/HP-M12a"
PPD_DIR="/Library/Printers/PPDs/Contents/Resources"
PPD_NAME="HP-LaserJet-Pro-M12a-Mac.ppd"
HERE="$(cd "$(dirname "$0")" && pwd)"

say() { printf '\n==> %s\n' "$*"; }
die() { printf '\nERROR: %s\n' "$*" >&2; exit 1; }
[ "$(uname -s)" = "Darwin" ] || die "this script is for macOS."
[ -f "$HERE/src/rastertom12.c" ] && [ -f "$HERE/ppd/$PPD_NAME" ] || die "run this script from the repository folder (src/ and ppd/ are missing)."

say "1/5 Checking tools (Xcode Command Line Tools and Homebrew)"
if ! xcode-select -p >/dev/null 2>&1; then
  xcode-select --install || true
  die "Install the Command Line Tools from the window that just opened, then run this script again."
fi
BREW="$(command -v brew || echo /opt/homebrew/bin/brew)"
[ -x "$BREW" ] || die "Homebrew is required (https://brew.sh)."

say "2/5 Installing the jbigkit compression library"
"$BREW" list jbigkit >/dev/null 2>&1 || "$BREW" install jbigkit
JB="$("$BREW" --prefix jbigkit)"
[ -f "$JB/lib/libjbig.a" ] || die "libjbig.a not found in $JB/lib"

WORK="$(mktemp -d /tmp/m12a.XXXXXX)"; trap 'rm -rf "$WORK"' EXIT

say "3/5 Building the rastertom12 filter"
cc -O2 -w -I"$JB/include" -o "$WORK/rastertom12" "$HERE/src/rastertom12.c" "$JB/lib/libjbig.a" -lcups

say "4/5 Installing files (you will be asked for your Mac password)"
sudo mkdir -p "$DEST" "$PPD_DIR"
sudo install -m 755 -o root -g wheel "$WORK/rastertom12" "$DEST/rastertom12"
sudo install -m 644 -o root -g wheel "$HERE/ppd/$PPD_NAME" "$PPD_DIR/$PPD_NAME"

say "5/5 Updating M12a printers that are already set up"
FOUND=""
for q in $(lpstat -p 2>/dev/null | awk '{print $2}' | grep -iE 'laserjet_pro_m1[123]|m12a' || true); do
  sudo lpadmin -p "$q" -P "$PPD_DIR/$PPD_NAME" && sudo cupsenable "$q" && sudo cupsaccept "$q" || true
  echo "    updated: $q"; FOUND="$q"
done
if [ -z "$FOUND" ]; then
  URI="$(lpinfo -v 2>/dev/null | awk '/usb:\/\/HP\/LaserJet%20Pro%20M1[123]/ {print $2; exit}')"
  if [ -n "$URI" ]; then
    sudo lpadmin -p HP_LaserJet_Pro_M12a -E -v "$URI" -P "$PPD_DIR/$PPD_NAME" -D "HP LaserJet Pro M12a" -o printer-is-shared=false
    FOUND=HP_LaserJet_Pro_M12a; echo "    added: $FOUND"
  else
    echo "    No printer found. Connect it via USB, turn it on, then add it in"
    echo "    System Settings > Printers & Scanners > Add Printer,"
    echo "    with Use > Select Software > 'HP LaserJet Pro M12a - Mac'."
  fi
fi
echo
echo "Done. Test page:"
echo "    echo 'HP M12a test from macOS' | lp -d ${FOUND:-PRINTER_NAME}"
