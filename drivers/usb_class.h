/* usb_class.h - between usb_core.c (enumeration) and the one device class in
 * the program, today usb_serial.c. */
#ifndef FW_USB_CLASS_H
#define FW_USB_CLASS_H

#include <stdbool.h>
#include <stdint.h>

struct usb_setup {
    uint8_t type, request; /* bmRequestType, bRequest */
    uint16_t value, index, length;
};

/* Descriptors. The core reads the interfaces and endpoints from the second. */
extern const uint8_t usb_class_device[18];
extern const uint8_t usb_class_configuration[];
extern const char *const usb_class_strings[]; /* string 1 onwards */
extern const uint8_t usb_class_string_count;

void usb_class_reset(void);     /* bus reset, or configuration 0 */
void usb_class_configure(void); /* open the endpoints */
void usb_class_resume(void);
/* A class request. With data for the host, fill `reply` (64 bytes) and set
 * *len. Returning false stalls. */
bool usb_class_setup(const struct usb_setup *s, uint8_t *reply, uint16_t *len);
/* The data of a request from the host, after usb_class_setup() accepted it. */
bool usb_class_data(const struct usb_setup *s, const uint8_t *data, uint16_t len);
void usb_class_received(uint8_t ep, const uint8_t *data, uint16_t len);
void usb_class_sent(uint8_t ep);
/* An endpoint is back in its default state (its halt was ended, or
 * SET_INTERFACE): what the controller held for it is gone. */
void usb_class_halt_cleared(uint8_t ep);

/* A host has selected the configuration and the bus is not suspended. */
bool usb_core_configured(void);
/* The host has halted the endpoint: do not send or receive on it. */
bool usb_core_halted(uint8_t ep);

#endif
