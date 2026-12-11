# HP LaserJet Pro M11/M12/M13 print format notes

These notes describe the byte stream the M12a accepts. They were worked out by comparing a page that HP's official Windows driver "printed to file" with what open-source ZjStream encoders produce. The item names come from the string tables in HP's driver. `src/rastertom12.c` reproduces HP's output for the same bitmap byte for byte.

## Transport

- USB printer class, VID:PID `03f0:942a` (M12a), interface 0, bulk OUT `0x01`, bulk IN `0x81`.
- The printer reports the languages ZJS, PJL, ACL and HTTP. PJL `INFO STATUS` returns `CODE=10403` when idle and `CODE=10023` while processing.
- A job starts **directly** with the 4-byte signature `JZJZ`. Unlike foo2zjs, it has no PJL header and no UEL.

## Chunks

Every chunk is big-endian:

```
u32 size        total chunk size, header included
u32 type
u32 nitems
u16 items_bytes nitems * 12 when items follow, otherwise 0
u8  'Z', 'Z'
items...        nitems × 12 bytes
payload...
```

Each item is: `u32 12`, `u16 id`, `u8 1`, `u8 0`, `u32 value`.

| Type | Chunk |
|---|---|
| 0 | START_DOC |
| 1 | END_DOC |
| 2 | START_PAGE |
| 3 | END_PAGE |
| 4 | JBIG_BIH (20-byte JBIG header) |
| 5 | JBIG_BID (JBIG data) |
| 6 | END_JBIG |
| 9 / 0x0a | START_PLANE / END_PLANE (**not used** by the M12a) |

## Item IDs

| ID | Item | ID | Item |
|---|---|---|---|
| 0x00 | pageCount | 0x0f | quantity |
| 0x01 | collate | 0x10 | videobpp |
| 0x02 | duplex | 0x11 | videoX |
| 0x03 | paper | 0x12 | videoY |
| 0x04 | copies | 0x13 | interlace |
| 0x05 | tray | 0x14 | plane |
| 0x06 | mediaType | 0x15 | palette |
| 0x07 | planes | 0x16 | ret |
| 0x08 | resolutionX | 0x17 | tonersave |
| 0x09 | resolutionY | 0x18 | mediasizeX |
| 0x0a | offsetX | 0x19 | mediasizeY |
| 0x0b | offsetY | 0x1a | mediasizeunits |
| 0x0c | rasterX | 0x1b | chromatic |
| 0x0d | rasterY | 0x70 | outputtray |
| | | 0x71 | quality |

## Job layout (as sent by HP's driver)

```
"JZJZ"
START_DOC   items: collate(1)=0, duplex(2)=1
per page:
  START_PAGE  13 items, in this order:
              copies(4)=1, mediaType(6)=1, paper(3)=<code>, planes(7)=1,
              rasterX(0x0c)=<bits per row>, rasterY(0x0d)=<rows>,
              resolutionX(8)=600, resolutionY(9)=400, ret(0x16)=1, tray(5)=7,
              videoX(0x11)=<width px>, videoY(0x12)=<rows>, videobpp(0x10)=2
  JBIG_BIH    20 bytes
  JBIG_BID    the JBIG data (one chunk is fine; the printer also accepts it split)
  END_JBIG
  END_PAGE
END_DOC
```

The page sends `resolutionY` = 400, but the bitmap itself is 600 × 600 dpi.

Paper codes are Windows DMPAPER values:

| Paper | Code | Printable area (600 dpi) |
|---|---|---|
| Letter | 1 | 4940 × 6424 |
| Legal | 5 | 4940 × 8224 |
| Executive | 7 | 4190 × 6124 |
| A4 | 9 | 4800 × 6840 |
| A5 | 11 | 3336 × 4784 |
| B5 (JIS) | 13 | 4140 × 5896 |
| A6 | 70 | 2320 × 3320 |

The image covers HP's printable area: the full sheet minus 80 px left and right and 88 px top and bottom.

## Bitmap

- **2 bits per pixel**: `11` = black, `00` = white. Treat it as a 1-bit image twice as wide.
- Row length in bits: `RX = ((2*W + 128) / 128) * 128`. For A4, W = 4800 gives RX = 9728.

## JBIG parameters

The BIH is `00 00 01 00 | XD=RX | YD=H | L0=128 | MX=16 MY=0 | order=0x03 (ILEAVE|SMID) | options=0x5c` (LRLTWO|TPDON|TPBON|DPON).

With jbigkit:

```c
jbg_enc_init(&s, RX, H, 1, planes, out, NULL);
jbg_enc_layers(&s, 0);
jbg_enc_options(&s, JBG_ILEAVE | JBG_SMID, 0x5c, 128, 0 /* MX */, 0);
...
bih[16] = 16;   /* advertise MX=16 as HP does */
```

**Important:** the firmware stops rendering at the first **ATMOVE** marker (`FF 06`) in the data. The page then ends after the area already decoded, often only the first line of text. jbigkit emits ATMOVE when it detects periodic patterns, such as dithered grays, if MX > 0. Encode with MX = 0 and patch the advertised MX in the header back to 16.

## What does not work

- foo2zjs `-z2` streams (1 bpp, START_PLANE/END_PLANE, foo2zjs page items): the printer drops off USB at START_PAGE.
