/*
 * m12a-talk - talk directly to an HP printer over USB (libusb)
 * and show its PJL replies. Diagnostic tool.
 *
 *   m12a-talk info            ask for ID and status (@PJL INFO ID / STATUS)
 *   m12a-talk send FILE [s]   send FILE and listen for replies for s seconds (default 60)
 *
 * Build (macOS, Homebrew: brew install libusb pkg-config):
 *   cc -O2 -o m12a-talk m12a-talk.c $(pkg-config --cflags --libs libusb-1.0)
 */
#include <libusb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static libusb_device_handle *dev;
static int iface = -1, ep_out = -1, ep_in = -1;

static int open_printer(void)
{
    libusb_device **list;
    ssize_t n = libusb_get_device_list(NULL, &list);
    for (ssize_t i = 0; i < n && iface < 0; i++) {
        struct libusb_device_descriptor dd;
        libusb_get_device_descriptor(list[i], &dd);
        if (dd.idVendor != 0x03f0) continue;               /* HP */
        struct libusb_config_descriptor *cfg;
        if (libusb_get_active_config_descriptor(list[i], &cfg) != 0) continue;
        for (int k = 0; k < cfg->bNumInterfaces && iface < 0; k++) {
            const struct libusb_interface_descriptor *id = &cfg->interface[k].altsetting[0];
            if (id->bInterfaceClass != 7) continue;        /* printer class */
            int o = -1, in = -1;
            for (int e = 0; e < id->bNumEndpoints; e++) {
                const struct libusb_endpoint_descriptor *ed = &id->endpoint[e];
                if ((ed->bmAttributes & 3) != LIBUSB_TRANSFER_TYPE_BULK) continue;
                if (ed->bEndpointAddress & 0x80) in = ed->bEndpointAddress; else o = ed->bEndpointAddress;
            }
            if (o < 0) continue;
            if (libusb_open(list[i], &dev) != 0) {
                fprintf(stderr, "Found HP printer (%04x:%04x) but cannot open it.\n",
                        dd.idVendor, dd.idProduct);
                continue;
            }
            unsigned char name[128] = "";
            if (dd.iProduct) libusb_get_string_descriptor_ascii(dev, dd.iProduct, name, sizeof name);
            printf("Printer: %s (USB %04x:%04x), interface %d, OUT 0x%02x, IN 0x%02x\n",
                   name, dd.idVendor, dd.idProduct, id->bInterfaceNumber, o, in);
            libusb_set_auto_detach_kernel_driver(dev, 1);
            int r = libusb_claim_interface(dev, id->bInterfaceNumber);
            if (r != 0) {
                fprintf(stderr, "Cannot claim the interface: %s\n"
                        "(is a print job running? try: cancel -a, or cupsdisable QUEUE)\n", libusb_error_name(r));
                libusb_close(dev); dev = NULL;
                continue;
            }
            if (id->bAlternateSetting) libusb_set_interface_alt_setting(dev, id->bInterfaceNumber, id->bAlternateSetting);
            iface = id->bInterfaceNumber; ep_out = o; ep_in = in;
        }
        libusb_free_config_descriptor(cfg);
    }
    libusb_free_device_list(list, 1);
    return iface >= 0 ? 0 : -1;
}

/* Print what the printer sends back in readable form */
static void show(const unsigned char *b, int n)
{
    for (int i = 0; i < n; i++) {
        unsigned char c = b[i];
        if (c == '\n' || c == '\r' || (c >= 32 && c < 127)) putchar(c == '\r' ? '\n' : c);
        else if (c == 0x0c) printf("<FF>\n");
        else printf("<%02x>", c);
    }
    fflush(stdout);
}

static void listen_for(int seconds)
{
    if (ep_in < 0) { printf("(the printer has no return channel)\n"); return; }
    unsigned char buf[4096];
    time_t end = time(NULL) + seconds;
    while (time(NULL) < end) {
        int got = 0;
        int r = libusb_bulk_transfer(dev, ep_in, buf, sizeof buf, &got, 500);
        if (got > 0) show(buf, got);
        if (r != 0 && r != LIBUSB_ERROR_TIMEOUT) { printf("\n[read: %s]\n", libusb_error_name(r)); break; }
    }
}

static int send_buf(const unsigned char *b, size_t n)
{
    size_t off = 0;
    while (off < n) {
        int chunk = (int)((n - off) > 16384 ? 16384 : (n - off)), sent = 0;
        int r = libusb_bulk_transfer(dev, ep_out, (unsigned char *)b + off, chunk, &sent, 20000);
        off += sent;
        /* read replies while sending, so the printer does not stall */
        if (ep_in >= 0) {
            unsigned char in[4096]; int got = 0;
            libusb_bulk_transfer(dev, ep_in, in, sizeof in, &got, 10);
            if (got > 0) show(in, got);
        }
        if (r != 0 && r != LIBUSB_ERROR_TIMEOUT) { printf("\n[write: %s after %zu bytes]\n", libusb_error_name(r), off); return -1; }
        if (r == LIBUSB_ERROR_TIMEOUT && sent == 0) { printf("\n[the printer accepts no more data after %zu bytes]\n", off); return -1; }
    }
    printf("[sent %zu bytes]\n", off);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "Usage: %s info | send FILE [seconds]\n", argv[0]);
        return 1;
    }
    if (libusb_init(NULL) != 0) { fprintf(stderr, "libusb not available\n"); return 1; }
    if (open_printer() != 0) { fprintf(stderr, "No HP printer found on USB.\n"); return 1; }

    if (!strcmp(argv[1], "info")) {
        const char *q = "\033%-12345X@PJL\r\n@PJL INFO ID\r\n@PJL INFO STATUS\r\n@PJL INFO CONFIG\r\n\033%-12345X";
        send_buf((const unsigned char *)q, strlen(q));
        printf("--- printer reply ---\n");
        listen_for(5);
    } else if (!strcmp(argv[1], "send") && argc >= 3) {
        FILE *f = fopen(argv[2], "rb");
        if (!f) { perror(argv[2]); return 1; }
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        unsigned char *b = malloc(n);
        if (!b || fread(b, 1, n, f) != (size_t)n) { fprintf(stderr, "read failed\n"); return 1; }
        fclose(f);
        printf("--- sending %s (%ld bytes) ---\n", argv[2], n);
        send_buf(b, n);
        int s = argc >= 4 ? atoi(argv[3]) : 60;
        printf("--- listening for replies for %d seconds ---\n", s);
        listen_for(s);
    } else {
        fprintf(stderr, "Unknown command\n");
        return 1;
    }
    printf("\n--- done ---\n");
    libusb_release_interface(dev, iface);
    libusb_close(dev);
    libusb_exit(NULL);
    return 0;
}
