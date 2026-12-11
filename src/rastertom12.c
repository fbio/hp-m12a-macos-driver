/*
 * rastertom12 - CUPS filter for the HP LaserJet Pro M11/M12/M13 (host-based, ZjStream)
 *
 * Produces the same ZjStream as HP's official Windows driver (verified byte for
 * byte against a page "printed to file" with that driver):
 *   - 2 bits per pixel (11 = black, 00 = white); row length in bits rounded
 *     with the HP driver's formula: ((2*W + 128) / 128) * 128
 *   - JBIG compression: L0=128, MX=16 in the header, order ILEAVE|SMID,
 *     options 0x5c, and no adaptive-template moves (ATMOVE): the M12a firmware
 *     stops rendering the page at the first ATMOVE marker
 *   - no START_PLANE/END_PLANE chunks, no PJL header
 *   - page parameters in the same order and with the same values as HP's driver
 *
 * Usage (called by CUPS):  rastertom12 job user title copies options [file]
 * License: GPL-2.0-or-later. Uses jbigkit (GPL).
 */
#include <cups/cups.h>
#include <cups/raster.h>
#include <fcntl.h>
#include <jbig.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* ---------- paper sizes ---------- */
/* full sheet at 600 dpi and the HP driver's printable area
 * (margins: 80 px horizontal, 88 px vertical) */
#define MARGIN_X 80
#define MARGIN_Y 88

static int paper_code(unsigned w, unsigned h, unsigned *px, unsigned *py)
{
    struct { unsigned w, h; int code; unsigned px, py; } t[] = {
        {612, 792, 1, 5100, 6600},   /* Letter */
        {612, 1008, 5, 5100, 8400},  /* Legal */
        {522, 756, 7, 4350, 6300},   /* Executive */
        {595, 842, 9, 4960, 7016},   /* A4 */
        {420, 595, 11, 3496, 4960},  /* A5 */
        {516, 729, 13, 4300, 6072},  /* B5 JIS */
        {297, 420, 70, 2480, 3496},  /* A6 */
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++)
        if (abs((int)w - (int)t[i].w) <= 3 && abs((int)h - (int)t[i].h) <= 3) {
            *px = t[i].px; *py = t[i].py;
            return t[i].code;
        }
    fprintf(stderr, "INFO: unknown paper size %ux%u pt, using A4\n", w, h);
    *px = 4960; *py = 7016;
    return 9;
}

/* ---------- ZjStream output (big-endian) ---------- */
static void put32(unsigned v) { putchar(v >> 24); putchar(v >> 16); putchar(v >> 8); putchar(v); }
static void put16(unsigned v) { putchar(v >> 8); putchar(v); }

static void chunk_header(unsigned type, unsigned nitems, unsigned payload, int res_items)
{
    unsigned items_len = nitems * 12;
    put32(16 + items_len + payload);
    put32(type);
    put32(nitems);
    put16(res_items ? items_len : 0);
    putchar('Z'); putchar('Z');
}
static void item(unsigned id, unsigned val)
{
    put32(12); put16(id); putchar(1); putchar(0); put32(val);
}

/* ---------- JBIG output buffer ---------- */
static unsigned char *jb; static size_t jb_len, jb_cap;
static void jb_out(unsigned char *s, size_t n, void *unused)
{
    (void)unused;
    if (jb_len + n > jb_cap) {
        jb_cap = (jb_len + n) * 2 + 65536;
        jb = realloc(jb, jb_cap);
        if (!jb) { fprintf(stderr, "ERROR: out of memory\n"); exit(1); }
    }
    memcpy(jb + jb_len, s, n); jb_len += n;
}

/* gray level 0..255 (0 = black) from the CUPS raster */
static int gray_at(const cups_page_header2_t *h, const unsigned char *row, unsigned x)
{
    unsigned bpc = h->cupsBitsPerColor;
    switch (h->cupsColorSpace) {
    case CUPS_CSPACE_W: case CUPS_CSPACE_SW:
        if (bpc == 8) return row[x];
        if (bpc == 1) return (row[x >> 3] & (0x80 >> (x & 7))) ? 255 : 0;
        break;
    case CUPS_CSPACE_K:
        if (bpc == 8) return 255 - row[x];
        if (bpc == 1) return (row[x >> 3] & (0x80 >> (x & 7))) ? 0 : 255;
        break;
    case CUPS_CSPACE_RGB: case CUPS_CSPACE_SRGB:
        if (bpc == 8) { const unsigned char *p = row + 3 * x; return (p[0] * 30 + p[1] * 59 + p[2] * 11) / 100; }
        break;
    default: break;
    }
    return -1;
}

int main(int argc, char *argv[])
{
    int fd = 0;
    if (argc < 6 || argc > 7) {
        fprintf(stderr, "Usage: %s job user title copies options [file]\n", argv[0]);
        return 1;
    }
    if (argc == 7 && (fd = open(argv[6], O_RDONLY)) < 0) { perror("ERROR: cannot open file"); return 1; }

    cups_raster_t *ras = cupsRasterOpen(fd, CUPS_RASTER_READ);
    if (!ras) { fprintf(stderr, "ERROR: invalid raster stream\n"); return 1; }

    cups_page_header2_t h;
    int page = 0;

    /* start of document: collate=0, duplex=1 (as the HP driver sends) */
    fwrite("JZJZ", 1, 4, stdout);
    chunk_header(0, 2, 0, 1); item(1, 0); item(2, 1);

    while (cupsRasterReadHeader2(ras, &h)) {
        unsigned w = h.cupsWidth, hh = h.cupsHeight;
        if (!w || !hh) continue;
        page++;
        unsigned xdpi = h.HWResolution[0] ? h.HWResolution[0] : 600;
        unsigned ydpi = h.HWResolution[1] ? h.HWResolution[1] : 600;
        if (xdpi != 600 || ydpi != 600)
            fprintf(stderr, "INFO: resolution %ux%u, the printer expects 600x600\n", xdpi, ydpi);

        unsigned fpx, fpy;
        int paper = paper_code(h.PageSize[0], h.PageSize[1], &fpx, &fpy);
        unsigned W = fpx - 2 * MARGIN_X, H = fpy - 2 * MARGIN_Y;  /* HP printable area */
        unsigned RX = ((2 * W + 128) / 128) * 128;                /* bits per row */
        unsigned bpl = RX / 8;

        /* position of the macOS raster on the full sheet, then in the HP area */
        long ox, oy;
        if (h.cupsImagingBBox[2] > h.cupsImagingBBox[0] && h.cupsImagingBBox[3] > h.cupsImagingBBox[1]) {
            ox = (long)(h.cupsImagingBBox[0] * xdpi / 72.0 + 0.5);
            oy = (long)((h.PageSize[1] - h.cupsImagingBBox[3]) * ydpi / 72.0 + 0.5);
        } else { ox = ((long)fpx - (long)w) / 2; oy = ((long)fpy - (long)hh) / 2; }
        ox -= MARGIN_X; oy -= MARGIN_Y;
        fprintf(stderr, "INFO: page %d: raster %ux%u, M12a area %ux%u (row %u bits), offset %+ld,%+ld\n",
                page, w, hh, W, H, RX, ox, oy);

        unsigned char *img = calloc((size_t)bpl, H);
        unsigned char *row = malloc(h.cupsBytesPerLine);
        int *ec = calloc(w + 2, sizeof(int)), *en = calloc(w + 2, sizeof(int));
        if (!img || !row || !ec || !en) { fprintf(stderr, "ERROR: out of memory\n"); return 1; }

        /* Floyd-Steinberg dithering to black and white */
        for (unsigned y = 0; y < hh; y++) {
            if (cupsRasterReadPixels(ras, row, h.cupsBytesPerLine) != h.cupsBytesPerLine)
                memset(row, h.cupsColorSpace == CUPS_CSPACE_K ? 0 : 0xff, h.cupsBytesPerLine);
            long Y = (long)y + oy;
            memset(en, 0, (w + 2) * sizeof(int));
            for (unsigned x = 0; x < w; x++) {
                int g = gray_at(&h, row, x);
                if (g < 0) { fprintf(stderr, "ERROR: unsupported raster (color space %u, %u bits)\n",
                                     h.cupsColorSpace, h.cupsBitsPerColor); return 1; }
                int v = g + ec[x + 1] / 16, black = v < 128, e = v - (black ? 0 : 255);
                ec[x + 2] += e * 7; en[x] += e * 3; en[x + 1] += e * 5; en[x + 2] += e;
                long X = (long)x + ox;
                if (black && X >= 0 && X < (long)W && Y >= 0 && Y < (long)H)
                    img[(size_t)Y * bpl + (X >> 2)] |= 0xC0 >> (2 * (X & 3));   /* 11 = black */
            }
            int *t = ec; ec = en; en = t;
        }
        free(row); free(ec); free(en);

        /* JBIG compression, as in the HP driver */
        unsigned char *planes[1] = { img };
        struct jbg_enc_state s;
        jb_len = 0;
        jbg_enc_init(&s, RX, H, 1, planes, jb_out, NULL);
        jbg_enc_layers(&s, 0);
        /* MX=0: no adaptive-template moves (ATMOVE); the M12a firmware
         * stops printing at the first ATMOVE. */
        jbg_enc_options(&s, JBG_ILEAVE | JBG_SMID, 0x5c, 128, 0, 0);
        jbg_enc_out(&s);
        jbg_enc_free(&s);
        free(img);
        if (jb_len < 20) { fprintf(stderr, "ERROR: JBIG compression failed\n"); return 1; }
        jb[16] = 16;   /* MX=16 in the header, as the HP driver writes */

        /* page parameters, in the HP driver's order */
        chunk_header(2, 13, 0, 1);
        item(0x04, 1);      /* copies */
        item(0x06, 1);      /* media type */
        item(0x03, paper);  /* paper size */
        item(0x07, 1);      /* planes */
        item(0x0c, RX);     /* bits per row */
        item(0x0d, H);      /* rows */
        item(0x08, 600);    /* X resolution */
        item(0x09, 400);    /* Y resolution: the HP driver sends 400 */
        item(0x16, 1);      /* ret */
        item(0x05, 7);      /* tray: automatic */
        item(0x11, W);      /* width in pixels */
        item(0x12, H);      /* height in pixels */
        item(0x10, 2);      /* bits per pixel */

        chunk_header(4, 0, 20, 0);            fwrite(jb, 1, 20, stdout);               /* BIH */
        chunk_header(5, 0, jb_len - 20, 0);   fwrite(jb + 20, 1, jb_len - 20, stdout); /* BID */
        chunk_header(6, 0, 0, 0);             /* end of JBIG */
        chunk_header(3, 0, 0, 0);             /* end of page */
        fflush(stdout);
    }
    cupsRasterClose(ras);
    chunk_header(1, 0, 0, 0);                 /* end of document */
    fflush(stdout);
    if (!page) { fprintf(stderr, "ERROR: no pages received\n"); return 1; }
    fprintf(stderr, "INFO: printed %d page(s)\n", page);
    return 0;
}
