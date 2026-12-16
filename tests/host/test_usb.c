/* USB enumeration and the serial port (drivers/usb_core.c, usb_serial.c), with
 * this file as the controller driver and as the host on the other end. */
#include <string.h>

#include "sim.h"
#include "usb_dcd.h"
#include "usb_serial.h"

/* ------------------------------------------------- the fake controller ---- */

static struct endpoint {
    bool open, stalled, pending, armed; /* pending: a packet waits for the host */
    uint16_t len, size;
    uint32_t resets;                    /* data toggle set back to DATA0 */
    uint8_t data[64];
} eps[2][4];
static uint8_t address;
static uint32_t inits;

static struct endpoint *ep_at(uint8_t ep)
{
    CHECK((ep & 0x0Fu) < 4u && (ep & 0x70u) == 0u);
    return &eps[ep >> 7][ep & 0x0Fu];
}

void usb_dcd_init(uint32_t priority)
{
    (void)priority;
    inits++;
}

void usb_dcd_set_address(uint8_t a)
{
    address = a;
}

void usb_dcd_ep_open(uint8_t ep, enum usb_ep_type type, uint16_t packet)
{
    (void)type;
    *ep_at(ep) = (struct endpoint){.open = true, .size = packet};
}

void usb_dcd_ep_close_all(void)
{
    for (int dir = 0; dir < 2; dir++) {
        memset(&eps[dir][1], 0, sizeof eps[dir] - sizeof eps[dir][0]);
    }
}

void usb_dcd_ep_send(uint8_t ep, const void *data, uint16_t len)
{
    struct endpoint *e = ep_at(ep);
    CHECK((ep & 0x80u) && e->open && !e->pending && len <= e->size);
    CHECK(!e->stalled); /* would end the halt on usb_fs */
    e->pending = true;
    e->len = len;
    if (len) {
        memcpy(e->data, data, len);
    }
}

void usb_dcd_ep_receive(uint8_t ep)
{
    struct endpoint *e = ep_at(ep);
    CHECK(!(ep & 0x80u) && e->open && !e->stalled);
    e->armed = true;
}

void usb_dcd_ep_stall(uint8_t ep, bool on)
{
    struct endpoint *e = ep_at(ep);
    e->stalled = on;
    e->resets += !on;
    e->pending = e->armed = false; /* drops the transfer */
}

/* ------------------------------------------------------------ the host ---- */

static void setup(uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint16_t length)
{
    const uint8_t s[8] = {type, request, (uint8_t)value, (uint8_t)(value >> 8),
                          (uint8_t)index, (uint8_t)(index >> 8),
                          (uint8_t)length, (uint8_t)(length >> 8)};
    for (int dir = 0; dir < 2; dir++) { /* the hardware: SETUP ends stall and data */
        eps[dir][0].stalled = eps[dir][0].pending = eps[dir][0].armed = false;
    }
    usb_event_setup(s);
}

/* Takes a waiting IN packet; its length, or -1 if the endpoint answers NAK. */
static int take(uint8_t ep, uint8_t *to)
{
    struct endpoint *e = ep_at(ep);
    if (!e->pending) {
        return -1;
    }
    e->pending = false;
    int n = e->len;
    memcpy(to, e->data, (size_t)n);
    usb_event_sent(ep);
    return n;
}

/* Sends an OUT packet; false if the endpoint answers NAK. */
static bool give(uint8_t ep, const void *data, uint16_t len)
{
    struct endpoint *e = ep_at(ep);
    if (!e->armed) {
        return false;
    }
    e->armed = false;
    usb_event_received(ep, data, len);
    return true;
}

static uint32_t packets; /* IN packets of the last control_in() */

/* A request with data for the host; the number of bytes, or -1 if stalled. */
static int control_in(uint8_t type, uint8_t request, uint16_t value, uint16_t index,
                      uint8_t *to, uint16_t length)
{
    setup(type, request, value, index, length);
    if (eps[1][0].stalled) {
        return -1;
    }
    int got = 0, n;
    packets = 0;
    do {
        uint8_t packet[64];
        n = take(0x80u, packet);
        CHECK(n >= 0 && got + n <= length);
        memcpy(to + got, packet, (size_t)n);
        got += n;
        packets++;
    } while (n == 64 && got < length);
    CHECK(take(0x80u, to) < 0); /* nothing more */
    CHECK(give(0u, NULL, 0u));  /* status */
    return got;
}

/* A request without data for the host; false if stalled. */
static bool control_out(uint8_t type, uint8_t request, uint16_t value, uint16_t index,
                        const uint8_t *data, uint16_t length)
{
    uint8_t status[64];
    setup(type, request, value, index, length);
    if (eps[1][0].stalled) {
        return false;
    }
    if (length && !give(0u, data, length)) {
        return false;
    }
    if (eps[1][0].stalled) {
        return false;
    }
    CHECK(take(0x80u, status) == 0);
    return true;
}

static void enumerate(void)
{
    uint8_t d[256];
    usb_event_reset();
    CHECK(control_in(0x80u, 6u, 0x0100u, 0u, d, 8u) == 8); /* Windows and Linux start so */
    CHECK(control_out(0x00u, 5u, 42u, 0u, NULL, 0u) && address == 42u);
    CHECK(control_in(0x80u, 6u, 0x0100u, 0u, d, 18u) == 18);
    CHECK(d[0] == 18u && d[1] == 1u && d[4] == 2u && d[7] == 64u && d[17] == 1u);
    CHECK((d[8] | d[9] << 8) == CFG_USB_VID && (d[10] | d[11] << 8) == CFG_USB_PID);
    CHECK(control_in(0x80u, 6u, 0x0200u, 0u, d, 9u) == 9);
    uint16_t total = (uint16_t)(d[2] | d[3] << 8);
    CHECK(control_in(0x80u, 6u, 0x0200u, 0u, d, 255u) == total && total == 67 && packets == 2u);
    /* The descriptors chain up to exactly wTotalLength. */
    uint32_t at = 0, interfaces = 0, endpoints = 0;
    while (at < total) {
        CHECK(d[at] != 0u);
        interfaces += d[at + 1] == 4u;
        endpoints += d[at + 1] == 5u;
        at += d[at];
    }
    CHECK(at == total && interfaces == d[4] && endpoints == 3u);
    CHECK(control_out(0x00u, 9u, 1u, 0u, NULL, 0u));
    CHECK(ep_at(0x81u)->open && ep_at(0x01u)->open && ep_at(0x82u)->open);
    CHECK(ep_at(0x01u)->armed);
}

/* ----------------------------------------------------------- the tests ---- */

static void test_descriptors(void)
{
    uint8_t d[256];
    CHECK(control_in(0x80u, 6u, 0x0300u, 0u, d, 255u) == 4 && d[2] == 0x09u && d[3] == 0x04u);
    int n = control_in(0x80u, 6u, 0x0301u, 0x0409u, d, 255u);
    CHECK(n == 2 + 2 * (int)strlen(CFG_USB_MANUFACTURER) && d[0] == n && d[1] == 3u);
    CHECK(d[2] == (uint8_t)CFG_USB_MANUFACTURER[0] && d[3] == 0u);
    /* The default product name makes exactly one full packet: asked for more,
     * the device ends with an empty one; asked for 64, it does not. */
    n = control_in(0x80u, 6u, 0x0302u, 0x0409u, d, 255u);
    CHECK(n == 2 + 2 * (int)strlen(CFG_USB_PRODUCT));
    CHECK(n != 64 || packets == 2u);
    CHECK(control_in(0x80u, 6u, 0x0302u, 0x0409u, d, 64u) == n && packets == 1u);

    CHECK(control_in(0x80u, 6u, 0x0303u, 0u, d, 255u) == -1); /* no such string */
    CHECK(control_in(0x80u, 6u, 0x0600u, 0u, d, 10u) == -1);  /* device qualifier */
    CHECK(control_in(0x80u, 6u, 0x0201u, 0u, d, 9u) == -1);   /* second configuration */
    CHECK(control_in(0xC0u, 1u, 0u, 0u, d, 4u) == -1);        /* vendor request */
    CHECK(eps[0][0].stalled && eps[1][0].stalled);
    CHECK(control_in(0x80u, 6u, 0x0100u, 0u, d, 18u) == 18);  /* and it recovers */

    /* The host may cut a transfer short with its status packet. */
    setup(0x80u, 6u, 0x0200u, 0u, 255u);
    CHECK(ep_at(0x80u)->pending && give(0u, NULL, 0u));
    CHECK(take(0x80u, d) == 64 && take(0x80u, d) < 0);
}

static void test_requests(void)
{
    uint8_t d[64];
    CHECK(control_in(0x80u, 8u, 0u, 0u, d, 1u) == 1 && d[0] == 1u);
    CHECK(control_in(0x80u, 0u, 0u, 0u, d, 2u) == 2 && d[0] == 0u);
    CHECK(control_in(0x81u, 10u, 0u, 1u, d, 1u) == 1 && d[0] == 0u);
    CHECK(control_in(0x81u, 10u, 0u, 2u, d, 1u) == -1);
    CHECK(control_out(0x01u, 11u, 0u, 1u, NULL, 0u));
    CHECK(!control_out(0x01u, 11u, 1u, 1u, NULL, 0u));
    CHECK(!control_out(0x00u, 9u, 2u, 0u, NULL, 0u));
    CHECK(!control_out(0x00u, 3u, 1u, 0u, NULL, 0u)); /* remote wake-up */

    /* Line coding goes there and back. */
    const uint8_t coding[7] = {0x00u, 0x10u, 0x0Eu, 0x00u, 0u, 0u, 8u};
    CHECK(control_out(0x21u, 0x20u, 0u, 0u, coding, 7u));
    CHECK(control_in(0xA1u, 0x21u, 0u, 0u, d, 7u) == 7 && memcmp(d, coding, 7u) == 0);
    CHECK(!control_out(0x21u, 0x20u, 0u, 0u, coding, 6u));
    CHECK(!control_out(0x21u, 0x20u, 0u, 1u, coding, 7u)); /* wrong interface */
    setup(0x21u, 0x20u, 0u, 0u, 7u);
    CHECK(give(0u, coding, 3u) && eps[1][0].stalled); /* less than announced */
    setup(0x21u, 0x20u, 0u, 0u, 7u);
    CHECK(give(0u, d, 64u) && eps[1][0].stalled); /* more than announced */
    setup(0x00u, 7u, 0x0100u, 0u, 200u);
    CHECK(eps[0][0].stalled); /* more than the core takes */

    CHECK(!usb_serial_connected());
    CHECK(control_out(0x21u, 0x22u, 3u, 0u, NULL, 0u) && usb_serial_connected());
    CHECK(control_out(0x21u, 0x22u, 0u, 0u, NULL, 0u) && !usb_serial_connected());
    CHECK(control_out(0x21u, 0x22u, 1u, 0u, NULL, 0u));
}

static void test_receive(void)
{
    uint8_t packet[64], back[64];
    CHECK(usb_serial_getc() == -1);
    /* Four packets fill the 256 bytes; then the host has to wait. */
    uint8_t sent = 0, expect = 0;
    uint32_t taken = 0;
    while (ep_at(0x01u)->armed) {
        for (int i = 0; i < 64; i++) {
            packet[i] = sent++;
        }
        CHECK(give(0x01u, packet, 64u));
        CHECK(++taken <= CFG_USB_SERIAL_RX_BUF / 64u);
    }
    CHECK(taken == CFG_USB_SERIAL_RX_BUF / 64u);
    for (int i = 0; i < 63; i++) {
        CHECK(usb_serial_getc() == expect++);
    }
    CHECK(!ep_at(0x01u)->armed); /* no room for a whole packet yet */
    CHECK(usb_serial_getc() == expect++ && ep_at(0x01u)->armed);
    for (uint32_t left = (taken - 1u) * 64u; left; left -= 64u) {
        CHECK(usb_serial_read(back, 64u) == FW_OK);
        for (int i = 0; i < 64; i++) {
            CHECK(back[i] == expect++);
        }
    }
    CHECK(usb_serial_getc() == -1);
    CHECK(usb_serial_read(back, 1u) == FW_ERR_TIMEOUT);
}

static uint8_t host_got[2048];
static size_t host_len;
static uint32_t host_packets, host_empty;

/* The host reading: runs while the driver waits. */
static void host_reads(void)
{
    uint8_t packet[64];
    int n = take(0x81u, packet);
    if (n >= 0) {
        CHECK(host_len + (size_t)n <= sizeof host_got);
        memcpy(host_got + host_len, packet, (size_t)n);
        host_len += (size_t)n;
        host_packets++;
        host_empty += n == 0;
    }
}

static void drain(void)
{
    while (ep_at(0x81u)->pending) {
        host_reads();
    }
}

static void reset_host(void)
{
    host_len = host_packets = host_empty = 0;
}

static void test_send(void)
{
    static uint8_t text[1000];
    for (size_t i = 0; i < sizeof text; i++) {
        text[i] = (uint8_t)(i * 7u);
    }

    reset_host();
    CHECK(usb_serial_write("hello", 5u) == FW_OK);
    drain();
    CHECK(host_len == 5u && host_packets == 1u && memcmp(host_got, "hello", 5u) == 0);

    /* A full last packet is followed by an empty one. */
    reset_host();
    CHECK(usb_serial_write(text, 128u) == FW_OK);
    drain();
    CHECK(host_len == 128u && host_empty == 1u && memcmp(host_got, text, 128u) == 0);

    /* More than the buffer holds: write waits for the host. */
    reset_host();
    sim_hw = host_reads;
    CHECK(usb_serial_write(text, sizeof text) == FW_OK);
    CHECK(usb_serial_flush() == FW_OK);
    sim_hw = NULL;
    drain();
    CHECK(host_len == sizeof text && memcmp(host_got, text, sizeof text) == 0);

    /* The host stops reading: a timeout, not a hang; nothing is lost. */
    reset_host();
    CHECK(usb_serial_write(text, sizeof text) == FW_ERR_TIMEOUT);
    CHECK(usb_serial_flush() == FW_ERR_TIMEOUT);
    drain();
    CHECK(host_len >= CFG_USB_SERIAL_TX_BUF && memcmp(host_got, text, host_len) == 0);
}

static void test_halt_suspend_reset(void)
{
    uint8_t d[64];
    reset_host();
    CHECK(control_out(0x02u, 3u, 0u, 0x81u, NULL, 0u) && ep_at(0x81u)->stalled);
    CHECK(control_in(0x82u, 0u, 0u, 0x81u, d, 2u) == 2 && d[0] == 1u);
    CHECK(control_out(0x02u, 1u, 0u, 0x81u, NULL, 0u) && !ep_at(0x81u)->stalled);
    CHECK(control_in(0x82u, 0u, 0u, 0x81u, d, 2u) == 2 && d[0] == 0u);
    CHECK(control_in(0x82u, 0u, 0u, 0x83u, d, 2u) == -1);
    CHECK(!control_out(0x02u, 3u, 0u, 0x03u, NULL, 0u));
    /* A halt in the middle of sending does not leave the port stuck. */
    CHECK(usb_serial_write("a", 1u) == FW_OK);
    CHECK(control_out(0x02u, 3u, 0u, 0x81u, NULL, 0u));
    CHECK(control_out(0x02u, 1u, 0u, 0x81u, NULL, 0u));
    CHECK(usb_serial_write("b", 1u) == FW_OK);
    drain();
    CHECK(host_len >= 1u && host_got[host_len - 1u] == 'b');
    /* A clear-halt for an endpoint that was never halted (hosts send one when
     * they open the port) makes the controller drop the queued packet. */
    reset_host();
    CHECK(usb_serial_write("hello", 5u) == FW_OK);
    CHECK(control_out(0x02u, 1u, 0u, 0x81u, NULL, 0u));
    drain();
    CHECK(host_len == 5u && memcmp(host_got, "hello", 5u) == 0);
    CHECK(control_out(0x02u, 3u, 0u, 0x01u, NULL, 0u) && !ep_at(0x01u)->armed);
    CHECK(control_out(0x02u, 1u, 0u, 0x01u, NULL, 0u) && ep_at(0x01u)->armed);

    usb_event_suspend(true);
    CHECK(!usb_serial_connected() && usb_serial_write("x", 1u) == FW_ERR_NO_HOST);
    usb_event_suspend(false);
    CHECK(usb_serial_connected() && usb_serial_write("x", 1u) == FW_OK);

    /* Unplugged with data queued: it is dropped, and a new host starts clean. */
    CHECK(usb_serial_write("stale", 5u) == FW_OK);
    usb_event_reset();
    CHECK(!usb_serial_connected() && usb_serial_write("x", 1u) == FW_ERR_NO_HOST);
    CHECK(usb_serial_flush() == FW_OK);
    enumerate();
    reset_host();
    CHECK(usb_serial_write("new", 3u) == FW_OK);
    drain();
    CHECK(host_len == 3u && memcmp(host_got, "new", 3u) == 0);

    /* Configuration 0 closes the port. */
    CHECK(control_out(0x00u, 9u, 0u, 0u, NULL, 0u) && !ep_at(0x81u)->open);
    CHECK(usb_serial_write("x", 1u) == FW_ERR_NO_HOST);
}

/* A halted endpoint stays halted whatever the application does, and what it
 * wrote is sent once the halt is over. */
static void test_halt_holds(void)
{
    uint8_t d[64], packet[64] = {0};
    enumerate();
    reset_host();
    CHECK(control_out(0x02u, 3u, 0u, 0x81u, NULL, 0u));
    CHECK(usb_serial_write("held", 4u) == FW_OK);
    CHECK(usb_serial_flush() == FW_ERR_TIMEOUT);
    CHECK(ep_at(0x81u)->stalled && !ep_at(0x81u)->pending);
    usb_event_suspend(true);
    usb_event_suspend(false);
    CHECK(ep_at(0x81u)->stalled && !ep_at(0x81u)->pending);
    CHECK(control_out(0x02u, 1u, 0u, 0x81u, NULL, 0u));
    drain();
    CHECK(host_len == 4u && memcmp(host_got, "held", 4u) == 0);

    /* OUT, halted while the buffer is full: reading makes room, no more. */
    while (ep_at(0x01u)->armed) {
        CHECK(give(0x01u, packet, 64u));
    }
    CHECK(control_out(0x02u, 3u, 0u, 0x01u, NULL, 0u));
    while (usb_serial_getc() >= 0) {
    }
    CHECK(ep_at(0x01u)->stalled && !ep_at(0x01u)->armed);
    CHECK(control_out(0x02u, 1u, 0u, 0x01u, NULL, 0u) && ep_at(0x01u)->armed);
    CHECK(control_in(0x82u, 0u, 0u, 0x01u, d, 2u) == 2 && d[0] == 0u);
}

/* SET_INTERFACE: the endpoints of that interface, and only those, go back to
 * DATA0 and lose their halt. */
static void test_set_interface(void)
{
    uint8_t d[64];
    enumerate();
    reset_host();
    uint32_t out = ep_at(0x01u)->resets, in = ep_at(0x81u)->resets;
    uint32_t notify = ep_at(0x82u)->resets;
    CHECK(control_out(0x01u, 11u, 0u, 1u, NULL, 0u));
    CHECK(ep_at(0x01u)->resets == out + 1u && ep_at(0x81u)->resets == in + 1u);
    CHECK(ep_at(0x82u)->resets == notify && ep_at(0x01u)->armed);
    CHECK(control_out(0x01u, 11u, 0u, 0u, NULL, 0u));
    CHECK(ep_at(0x82u)->resets == notify + 1u && ep_at(0x81u)->resets == in + 1u);

    CHECK(control_out(0x02u, 3u, 0u, 0x81u, NULL, 0u));
    CHECK(usb_serial_write("z", 1u) == FW_OK);
    CHECK(control_out(0x01u, 11u, 0u, 1u, NULL, 0u) && !ep_at(0x81u)->stalled);
    drain();
    CHECK(host_len == 1u && host_got[0] == 'z');
    CHECK(control_in(0x82u, 0u, 0u, 0x81u, d, 2u) == 2 && d[0] == 0u);
}

/* Anything a broken or hostile host might do, in any order. The checks in the
 * fake controller and the sanitiser watch; afterwards enumeration must work. */
static uint32_t seed = 1u;

static uint32_t rnd(uint32_t n)
{
    seed = seed * 1103515245u + 12345u;
    return (seed >> 16) % n;
}

static void test_random(void)
{
    static const uint16_t values[] = {0u, 1u, 2u, 3u, 7u, 8u, 9u, 0x0100u, 0x0200u,
                                      0x0300u, 0x0302u, 0x0409u, 0x81u, 0x82u, 0xFFFFu};
    static const uint8_t types[] = {0x00u, 0x01u, 0x02u, 0x80u, 0x81u, 0x82u, 0x21u, 0xA1u, 0xC0u};
    uint8_t junk[64] = {0};
    usb_event_reset();
    for (uint32_t i = 0; i < 200000u; i++) {
        switch (rnd(12u)) {
        case 0:
        case 1:
        case 2:
            setup(rnd(8u) ? types[rnd(sizeof types)] : (uint8_t)rnd(256u),
                  (uint8_t)(rnd(4u) ? rnd(12u) : 0x20u + rnd(4u)),
                  values[rnd(sizeof values / 2u)], values[rnd(sizeof values / 2u)],
                  rnd(3u) ? values[rnd(sizeof values / 2u)] : (uint16_t)rnd(80u));
            break;
        case 3:
            (void)give(0u, junk, (uint16_t)rnd(65u));
            break;
        case 4:
            (void)give(0x01u, junk, (uint16_t)rnd(65u));
            break;
        case 5:
            (void)take(0x80u, junk);
            break;
        case 6:
            (void)take(0x81u, junk);
            break;
        case 7:
            (void)usb_serial_write(junk, rnd(65u));
            break;
        case 8:
            (void)usb_serial_getc();
            break;
        case 9:
            if (!rnd(50u)) {
                usb_event_reset();
            }
            break;
        case 10:
            if (!rnd(20u)) {
                usb_event_suspend(rnd(2u));
            }
            break;
        default:
            if (!rnd(10u)) { /* enough successful configurations to matter */
                setup(0x00u, 9u, 1u, 0u, 0u);
            }
            break;
        }
    }
    while (usb_serial_getc() >= 0) {
    }
    enumerate();
}

int main(void)
{
    usb_serial_setup(2u);
    CHECK(inits == 1u);
    CHECK(usb_serial_write("x", 1u) == FW_ERR_NO_HOST);
    enumerate();
    test_descriptors();
    test_requests();
    test_receive();
    test_send();
    test_halt_suspend_reset();
    test_halt_holds();
    test_set_interface();
    test_random();
    return 0;
}
