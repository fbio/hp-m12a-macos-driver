# HP LaserJet Pro M12a driver for macOS

An unofficial CUPS driver that lets the **HP LaserJet Pro M12a** print from a Mac over USB. It should also work with the M11 and M13 from the same series. HP has never released a macOS driver for these printers.

The M12a is a "host-based" printer. It has no PostScript or PCL interpreter, so the computer must send a fully rendered, JBIG-compressed bitmap in HP's ZjStream format. Earlier open-source attempts (foo2zjs `-z2`) don't work with this model. This driver produces the same byte stream as HP's Windows driver; see [docs/PROTOCOL.md](docs/PROTOCOL.md).

Tested on an M12a connected by USB to an Apple Silicon Mac. It prints text, gray areas and images from any app through **File › Print**.

## Requirements

- macOS (Apple Silicon or Intel)
- Xcode Command Line Tools (`xcode-select --install`)
- [Homebrew](https://brew.sh). The installer uses it to install `jbigkit`.

## Installation

1. Connect the printer via USB and turn it on.
2. Download this repository (**Code › Download ZIP**) and unzip it, or clone it:
   ```bash
   git clone https://github.com/fbio/hp-m12a-macos-driver.git
   ```
3. Run the installer from the repository folder:
   ```bash
   cd hp-m12a-macos-driver
   bash install.sh
   ```
   It builds the filter, installs it to `/Library/Printers/HP-M12a/` and the PPD to `/Library/Printers/PPDs/Contents/Resources/`. It then updates any M12a queue that already exists, or creates a new one.

If no queue gets created, add the printer manually: **System Settings › Printers & Scanners › Add Printer**, select the M12a, then under **Use** pick **Select Software… › HP LaserJet Pro M12a - Mac**.

Quick test from Terminal (`lpstat -p` lists the queue names):
```bash
echo 'HP M12a test from macOS' | lp -d HP_LaserJet_Pro_M12a
```

## Usage notes

- Supported paper sizes: A4, Letter, Legal, Executive, A5, B5 (JIS), A6.
- Resolution is 600 dpi. Grays and images are dithered (Floyd–Steinberg), so they print lighter than solid black, as on any monochrome laser.
- Margins are the same as HP's driver: about 4 mm on every side.
- After a macOS update the driver normally keeps working. If it stops, run `bash install.sh` again.

## Uninstall

```bash
bash uninstall.sh
```
The script lists the queues that use this driver and asks whether to remove them too. It then deletes the driver files. Homebrew's `jbigkit` stays installed; remove it with `brew uninstall jbigkit` if you like.

## Troubleshooting

- **Stuck jobs:** run `cancel -a`, then turn the printer off and on again.
- **Paused queue:** run `cupsenable QUEUE_NAME`.
- **See what the filter receives:** render a PDF to CUPS raster with the driver's PPD, and keep the log:
  ```bash
  cupsfilter -p /Library/Printers/PPDs/Contents/Resources/HP-LaserJet-Pro-M12a-Mac.ppd -m application/vnd.cups-raster FILE.pdf > page.ras 2> log.txt
  ```
- **Talk to the printer directly:** `tools/m12a-talk.c` is a small libusb tool. It sends a file straight to the printer over USB and shows the PJL status replies. Build it with:
  ```bash
  brew install libusb pkg-config
  cc -O2 -o m12a-talk tools/m12a-talk.c $(pkg-config --cflags --libs libusb-1.0)
  ```
  Pause the CUPS queue (`cupsdisable QUEUE_NAME`) before using it.

## Repository layout

| Path | Contents |
|---|---|
| `install.sh`, `uninstall.sh` | Installer and uninstaller |
| `src/rastertom12.c` | CUPS filter: CUPS raster → ZjStream (JBIG, 2 bpp) |
| `ppd/HP-LaserJet-Pro-M12a-Mac.ppd` | Printer description for CUPS/macOS |
| `tools/m12a-talk.c` | USB diagnostic tool (libusb) |
| `docs/PROTOCOL.md` | Notes on the M12a's ZjStream format |

## Disclaimer

This project is not affiliated with or endorsed by HP. "HP" and "LaserJet" are trademarks of HP Inc. Use at your own risk.

## License

GPL-2.0-or-later (see [LICENSE](LICENSE)). The filter links against [jbigkit](https://www.cl.cam.ac.uk/~mgk25/jbigkit/), which is GPL.
