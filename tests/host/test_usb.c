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
    uint8_t data[1024];
    uint8_t *buf;                       /* where a receive goes */
    uint16_t room;
} eps[2][8];
static uint8_t address;
static uint32_t inits;

static struct endpoint *ep_at(uint8_t ep)
{
    CHECK((ep & 0x0Fu) < 8u && (ep & 0x70u) == 0u);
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

static uint32_t reserved;
static bool no_room, frames_on, connected = true, waking;
static uint32_t wakeups;

bool usb_dcd_ep_alloc(uint8_t ep, enum usb_ep_type type, uint16_t packet)
{
    (void)type;
    (void)packet;
    (void)ep_at(ep);
    reserved++;
    return !no_room;
}

void usb_dcd_connect(bool on)
{
    connected = on;
}

void usb_dcd_frames(bool on)
{
    frames_on = on;
}

void usb_dcd_wakeup(bool on)
{
    waking = on;
    wakeups += on;
}

void usb_dcd_ep_close(uint8_t ep)
{
    struct endpoint *e = ep_at(ep);
    e->open = e->pending = e->armed = false;
}

void usb_dcd_ep_open(uint8_t ep, enum usb_ep_type type, uint16_t packet)
{
    (void)type;
    *ep_at(ep) = (struct endpoint){.open = true, .size = packet};
}

void usb_dcd_ep_close_all(void)
{
    reserved = 0;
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

void usb_dcd_ep_receive(uint8_t ep, void *buf, uint16_t room)
{
    struct endpoint *e = ep_at(ep);
    CHECK(!(ep & 0x80u) && e->open && !e->stalled);
    e->buf = buf;
    e->room = room;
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
    if (len && e->room) {
        memcpy(e->buf, data, len < e->room ? len : e->room);
    }
    usb_event_received(ep, len);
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
        uint8_t packet[1024];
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
    for (uint16_t at = 0; at < length; at += 64u) {
        uint16_t n = (uint16_t)(length - at < 64 ? length - at : 64);
        if (eps[1][0].stalled || !give(0u, data + at, n)) {
            return false;
        }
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

/* ------------------------------------- a device of our own, on usb.h ----- */

static const uint8_t own_device_desc[] = {
    USB_DEVICE_DESC(0xFFu, 0u, 0u, 0x1209u, 0x0002u, 0x0100u, 0u, 0u, 0u, 2u),
};
static const uint8_t own_config1[] = {
    9u, 2u, USB_LE16(80u), 2u, 1u, 0u, 0xE0u, 50u, /* self powered, remote wake-up */
    USB_INTERFACE_DESC(0u, 0u, 2u, 0xFFu, 0u, 0u),
    USB_ENDPOINT_DESC(0x03u, USB_XFER_BULK, 32u, 0u),
    USB_ENDPOINT_DESC(0x83u, USB_XFER_INTERRUPT, 16u, 4u),
    USB_INTERFACE_DESC(1u, 0u, 0u, 0xFFu, 0u, 0u),
    USB_INTERFACE_DESC(1u, 1u, 2u, 0xFFu, 0u, 0u),
    USB_ENDPOINT_DESC(0x84u, USB_XFER_ISOCHRONOUS, 100u, 1u),
    USB_ENDPOINT_DESC(0x05u, USB_XFER_ISOCHRONOUS, 100u, 1u),
    USB_INTERFACE_DESC(1u, 2u, 1u, 0xFFu, 0u, 0u),
    USB_ENDPOINT_DESC(0x84u, USB_XFER_ISOCHRONOUS, 300u, 1u),
};
_Static_assert(sizeof own_config1 == 80u, "wTotalLength");
static const uint8_t own_config2[] = {
    USB_CONFIG_DESC(25u, 1u, 7u, 100u),
    USB_INTERFACE_DESC(0u, 0u, 1u, 0xFFu, 0u, 0u),
    USB_ENDPOINT_DESC(0x81u, USB_XFER_BULK, 64u, 0u),
};
static const uint8_t *const own_configs[] = {own_config1, own_config2};

static struct {
    int configured, value, alt_if, alt, sent_ep, sent, received_ep, received, frames, suspends;
    size_t received_len;
    uint8_t blob[300];
    int blobs;
    enum usb_answer later;
    bool reject_data;
} own;

static uint8_t big_reply[200];

static enum usb_answer own_control(struct usb_request *r)
{
    if (r->type == 0x81u && r->request == USB_GET_DESCRIPTOR && r->value == 0x2200u) {
        r->data = big_reply; /* a descriptor asked of an interface, as for HID */
        r->len = sizeof big_reply;
        return USB_ACCEPT;
    }
    if ((r->type & USB_REQ_TYPE) != USB_REQ_VENDOR) {
        return USB_DEFAULT;
    }
    switch (r->request) {
    case 1: /* a small answer in the core's own buffer */
        ((uint8_t *)r->data)[0] = 0x5Au;
        r->len = 1u;
        return USB_ACCEPT;
    case 2: /* a long write */
        if (!r->received) {
            r->data = own.blob;
            r->len = sizeof own.blob;
            return USB_ACCEPT;
        }
        own.blobs++;
        return own.reject_data ? USB_STALL : own.later;
    case 3: /* answered from main */
        return USB_LATER;
    default:
        return USB_STALL;
    }
}

static void own_configured(uint8_t value)
{
    own.configured++;
    own.value = value;
}

static void own_alt(uint8_t interface, uint8_t alt)
{
    own.alt_if = interface;
    own.alt = alt;
}

static void own_sent(uint8_t ep)
{
    own.sent++;
    own.sent_ep = ep;
}

static void own_received(uint8_t ep, size_t len)
{
    own.received++;
    own.received_ep = ep;
    own.received_len = len;
}

static void own_suspended(bool suspended)
{
    (void)suspended;
    own.suspends++;
}

static void own_frame(void)
{
    own.frames++;
}

static const struct usb_device own_device = {
    .device = own_device_desc,
    .configs = own_configs,
    .control = own_control,
    .configured = own_configured,
    .alt_setting = own_alt,
    .sent = own_sent,
    .received = own_received,
    .suspended = own_suspended,
    .frame = own_frame,
};

static void test_own_enumeration(void)
{
    uint8_t d[256];
    usb_event_reset();
    own.configured = 0;
    own.later = USB_ACCEPT;
    CHECK(control_in(0x80u, 6u, 0x0100u, 0u, d, 18u) == 18 && d[17] == 2u);
    CHECK(control_in(0x80u, 6u, 0x0200u, 0u, d, 255u) == 80 && memcmp(d, own_config1, 80u) == 0);
    CHECK(control_in(0x80u, 6u, 0x0201u, 0u, d, 255u) == 25 && d[5] == 7u);
    CHECK(control_in(0x80u, 6u, 0x0202u, 0u, d, 255u) == -1);
    CHECK(!usb_configured() && !usb_write(0x83u, "x", 1u));

    /* No room in the controller: the configuration is refused. */
    no_room = true;
    CHECK(!control_out(0x00u, 9u, 1u, 0u, NULL, 0u) && !usb_configured());
    no_room = false;

    CHECK(control_out(0x00u, 9u, 1u, 0u, NULL, 0u));
    CHECK(usb_configured() && own.value == 1 && own.configured == 1);
    /* Space for every endpoint of every setting; open only those of setting 0. */
    CHECK(reserved == 4u);
    CHECK(ep_at(0x03u)->open && ep_at(0x03u)->size == 32u && ep_at(0x83u)->open);
    CHECK(!ep_at(0x84u)->open && !ep_at(0x05u)->open);
    CHECK(!usb_write(0x84u, "x", 1u));
    CHECK(frames_on);

    CHECK(control_in(0x80u, 0u, 0u, 0u, d, 2u) == 2 && d[0] == 1u); /* self powered */
}

static void test_own_control(void)
{
    uint8_t d[512], data[300];
    for (size_t i = 0; i < sizeof big_reply; i++) {
        big_reply[i] = (uint8_t)(i + 3u);
    }
    for (size_t i = 0; i < sizeof data; i++) {
        data[i] = (uint8_t)(i * 5u);
    }
    CHECK(control_in(0xC0u, 1u, 0u, 0u, d, 4u) == 1 && d[0] == 0x5Au);
    CHECK(control_in(0xC0u, 9u, 0u, 0u, d, 4u) == -1);
    CHECK(control_in(0x81u, 6u, 0x2200u, 0u, d, 512u) == 200 && memcmp(d, big_reply, 200u) == 0);
    CHECK(packets == 4u);

    /* Data from the host over several packets, into the device's own buffer. */
    CHECK(control_out(0x40u, 2u, 0u, 0u, data, 300u));
    CHECK(own.blobs == 1 && memcmp(own.blob, data, 300u) == 0);
    CHECK(control_out(0x40u, 2u, 0u, 0u, data, 128u) && own.blobs == 2);
    setup(0x40u, 2u, 0u, 0u, 301u);
    CHECK(eps[1][0].stalled); /* more than the room offered */
    own.reject_data = true;
    CHECK(!control_out(0x40u, 2u, 0u, 0u, data, 10u) && own.blobs == 3);
    own.reject_data = false;

    /* Answered later: nothing happens on the bus until the device says so. */
    setup(0x40u, 3u, 0u, 0u, 0u);
    CHECK(take(0x80u, d) < 0 && !eps[1][0].stalled);
    usb_control_finish(true, NULL, 0u);
    CHECK(take(0x80u, d) == 0);
    usb_control_finish(true, NULL, 0u); /* no request is waiting any more */
    CHECK(take(0x80u, d) < 0);
    setup(0xC0u, 3u, 0u, 0u, 16u);
    CHECK(take(0x80u, d) < 0);
    usb_control_finish(true, "slow", 4u);
    CHECK(take(0x80u, d) == 4 && memcmp(d, "slow", 4u) == 0 && give(0u, NULL, 0u));
    setup(0x40u, 3u, 0u, 0u, 0u);
    usb_control_finish(false, NULL, 0u);
    CHECK(eps[1][0].stalled);
    /* After the data of a write, too. */
    own.later = USB_LATER;
    setup(0x40u, 2u, 0u, 0u, 8u);
    CHECK(give(0u, data, 8u) && take(0x80u, d) < 0 && !eps[1][0].stalled);
    usb_control_finish(true, NULL, 0u);
    CHECK(take(0x80u, d) == 0);
    own.later = USB_ACCEPT;
    /* A new SETUP abandons a request that was waiting. */
    setup(0x40u, 3u, 0u, 0u, 0u);
    CHECK(control_in(0xC0u, 1u, 0u, 0u, d, 4u) == 1);
    usb_control_finish(true, NULL, 0u);
    CHECK(take(0x80u, d) < 0);
}

static void test_own_transfers(void)
{
    static uint8_t out[100], in[100];
    uint8_t d[1024];
    for (size_t i = 0; i < sizeof in; i++) {
        in[i] = (uint8_t)(i + 1u);
    }
    /* IN: split into packets of the endpoint's size, one callback at the end. */
    own.sent = 0;
    CHECK(usb_write(0x83u, in, 40u) && usb_busy(0x83u));
    CHECK(!usb_write(0x83u, in, 1u)); /* one at a time */
    CHECK(take(0x83u, d) == 16 && memcmp(d, in, 16u) == 0 && own.sent == 0);
    CHECK(take(0x83u, d) == 16 && memcmp(d, in + 16, 16u) == 0);
    CHECK(take(0x83u, d) == 8 && memcmp(d, in + 32, 8u) == 0);
    CHECK(own.sent == 1 && own.sent_ep == 0x83 && !usb_busy(0x83u) && take(0x83u, d) < 0);
    CHECK(usb_write(0x83u, NULL, 0u) && take(0x83u, d) == 0 && own.sent == 2);
    CHECK(usb_write(0x83u, in, 32u) && take(0x83u, d) == 16 && take(0x83u, d) == 16);
    CHECK(take(0x83u, d) < 0 && own.sent == 3); /* no empty packet by itself */

    /* OUT: ends when full, or at a short packet. */
    own.received = 0;
    CHECK(!ep_at(0x03u)->armed && usb_read(0x03u, out, 96u) && ep_at(0x03u)->armed);
    CHECK(give(0x03u, in, 32u) && own.received == 0);
    CHECK(give(0x03u, in + 32, 32u) && give(0x03u, in + 64, 32u));
    CHECK(own.received == 1 && own.received_len == 96u && memcmp(out, in, 96u) == 0);
    CHECK(!give(0x03u, in, 32u)); /* nobody is reading: NAK */
    CHECK(usb_read(0x03u, out, 96u) && give(0x03u, in, 5u));
    CHECK(own.received == 2 && own.received_len == 5u);
    /* A packet larger than the room left does not write past it. */
    memset(out, 0xEE, sizeof out);
    CHECK(usb_read(0x03u, out, 40u) && give(0x03u, in, 32u) && give(0x03u, in, 32u));
    CHECK(own.received == 3 && own.received_len == 40u && out[40] == 0xEEu);

    /* The wrong direction, endpoint 0 and numbers that do not exist. */
    CHECK(!usb_write(0x03u, in, 1u) && !usb_read(0x83u, out, 1u));
    CHECK(!usb_write(0x80u, in, 1u) && !usb_read(0x00u, out, 1u));
    CHECK(!usb_write(0x8Fu, in, 1u) && !usb_busy(0x8Fu));

    /* A transfer survives a halt, from either side, and finishes after it. */
    CHECK(usb_write(0x83u, in, 40u) && take(0x83u, d) == 16);
    CHECK(control_out(0x02u, 3u, 0u, 0x83u, NULL, 0u) && usb_halted(0x83u));
    CHECK(take(0x83u, d) < 0 && usb_busy(0x83u));
    CHECK(control_out(0x02u, 1u, 0u, 0x83u, NULL, 0u) && !usb_halted(0x83u));
    CHECK(take(0x83u, d) == 16 && memcmp(d, in + 16, 16u) == 0 && take(0x83u, d) == 8);
    usb_halt(0x03u, true);
    CHECK(control_in(0x82u, 0u, 0u, 0x03u, d, 2u) == 2 && d[0] == 1u);
    CHECK(usb_read(0x03u, out, 32u) && !ep_at(0x03u)->armed);
    usb_halt(0x03u, false);
    CHECK(ep_at(0x03u)->armed && give(0x03u, in, 7u) && own.received_len == 7u);

    /* Cancelled: no callback, and the endpoint is free again. */
    int sent = own.sent;
    CHECK(usb_write(0x83u, in, 40u));
    usb_cancel(0x83u);
    CHECK(!usb_busy(0x83u) && take(0x83u, d) < 0 && own.sent == sent);
    CHECK(usb_write(0x83u, in, 3u) && take(0x83u, d) == 3);

    /* It also survives a suspend; nothing new starts during one. */
    int suspends = own.suspends;
    CHECK(usb_write(0x83u, in, 3u));
    usb_event_suspend(true);
    CHECK(!usb_configured() && !usb_read(0x03u, out, 32u) && own.suspends == suspends + 1);
    usb_event_suspend(false);
    CHECK(take(0x83u, d) == 3 && own.suspends == suspends + 2);
}

static void test_own_alt_settings(void)
{
    static uint8_t out[100], in[300];
    uint8_t d[1024];
    CHECK(control_in(0x81u, 10u, 0u, 1u, d, 1u) == 1 && d[0] == 0u);
    CHECK(!control_out(0x01u, 11u, 3u, 1u, NULL, 0u)); /* no such setting */
    CHECK(control_out(0x01u, 11u, 1u, 1u, NULL, 0u));
    CHECK(own.alt_if == 1 && own.alt == 1 && usb_alt(1u) == 1u);
    CHECK(control_in(0x81u, 10u, 0u, 1u, d, 1u) == 1 && d[0] == 1u);
    CHECK(ep_at(0x84u)->open && ep_at(0x84u)->size == 100u && ep_at(0x05u)->open);
    CHECK(ep_at(0x03u)->open); /* the other interface is untouched */

    /* Isochronous: a read is one packet, whatever its length. */
    own.received = 0;
    CHECK(usb_read(0x05u, out, sizeof out) && give(0x05u, in, 100u));
    CHECK(own.received == 1 && own.received_len == 100u);
    /* A packet that missed its frame is queued again. */
    CHECK(usb_write(0x84u, in, 90u));
    ep_at(0x84u)->pending = false;
    usb_event_missed(0x84u);
    CHECK(take(0x84u, d) == 90);

    /* Another setting: other endpoints, and what was running is gone. */
    CHECK(usb_write(0x84u, in, 90u));
    CHECK(control_out(0x01u, 11u, 2u, 1u, NULL, 0u));
    CHECK(ep_at(0x84u)->open && ep_at(0x84u)->size == 300u && !ep_at(0x05u)->open);
    CHECK(!usb_busy(0x84u) && !usb_read(0x05u, out, sizeof out));
    CHECK(usb_write(0x84u, in, 300u) && take(0x84u, d) == 300);
    CHECK(control_out(0x01u, 11u, 0u, 1u, NULL, 0u));
    CHECK(!ep_at(0x84u)->open && usb_alt(1u) == 0u);

    usb_event_frame(1234u);
    CHECK(usb_frame() == 1234u && own.frames == 1);
}

static void test_own_device_state(void)
{
    uint8_t d[64];
    /* The second configuration, by its value. */
    CHECK(!control_out(0x00u, 9u, 2u, 0u, NULL, 0u) && usb_configured());
    CHECK(control_out(0x00u, 9u, 7u, 0u, NULL, 0u) && own.value == 7);
    CHECK(control_in(0x80u, 8u, 0u, 0u, d, 1u) == 1 && d[0] == 7u);
    CHECK(ep_at(0x81u)->open && !ep_at(0x83u)->open);
    /* It does not offer remote wake-up. */
    CHECK(!control_out(0x00u, 3u, 1u, 0u, NULL, 0u));

    /* The first one does, but only once the host has allowed it. */
    CHECK(control_out(0x00u, 9u, 1u, 0u, NULL, 0u));
    usb_event_suspend(true);
    CHECK(!usb_wakeup() && wakeups == 0u);
    usb_event_suspend(false);
    CHECK(control_out(0x00u, 3u, 1u, 0u, NULL, 0u));
    CHECK(control_in(0x80u, 0u, 0u, 0u, d, 2u) == 2 && d[0] == 3u);
    CHECK(!usb_wakeup()); /* not suspended */
    usb_event_suspend(true);
    CHECK(usb_wakeup() && wakeups == 1u && !waking && usb_configured());
    CHECK(control_out(0x00u, 1u, 1u, 0u, NULL, 0u));
    CHECK(control_in(0x80u, 0u, 0u, 0u, d, 2u) == 2 && d[0] == 1u);

    /* Leaving the bus ends the configuration. */
    int calls = own.configured;
    usb_connect(false);
    CHECK(!connected && !usb_configured() && own.configured == calls + 1 && own.value == 0);
    CHECK(!ep_at(0x83u)->open);
    usb_connect(true);
    CHECK(connected);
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
    usb_event_reset();
    usb_setup_device(&own_device, 2u);
    test_own_enumeration();
    test_own_control();
    test_own_transfers();
    test_own_alt_settings();
    test_own_device_state();
    return 0;
}
