#!/bin/bash
# Removes the HP LaserJet Pro M12a driver for macOS installed by install.sh
# Usage:  bash uninstall.sh
set -uo pipefail

DEST="/Library/Printers/HP-M12a"
PPD="/Library/Printers/PPDs/Contents/Resources/HP-LaserJet-Pro-M12a-Mac.ppd"

[ "$(uname -s)" = "Darwin" ] || { echo "This script is for macOS."; exit 1; }

echo "==> Printer queues using this driver:"
QUEUES=""
for q in $(lpstat -p 2>/dev/null | awk '{print $2}'); do
  if lpoptions -p "$q" 2>/dev/null | grep -q "HP LaserJet Pro M12a - Mac"; then QUEUES="$QUEUES $q"; fi
done
if [ -n "$QUEUES" ]; then
  for q in $QUEUES; do echo "    $q"; done
  read -r -p "Remove them from the printer list too? [y/N] " r
  if [ "$r" = "y" ] || [ "$r" = "Y" ]; then
    for q in $QUEUES; do sudo lpadmin -x "$q" && echo "    removed: $q"; done
  fi
else
  echo "    none"
fi

echo "==> Removing driver files (you will be asked for your Mac password)"
sudo rm -rf "$DEST"
sudo rm -f "$PPD"
echo
echo "Done. Homebrew's jbigkit library is still installed;"
echo "to remove it:  brew uninstall jbigkit"
