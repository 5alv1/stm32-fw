/* crc.h - CRC-32 on the chip's CRC unit, the same value zlib's crc32(),
 * Ethernet and `python3 -c 'import zlib'` give.
 *
 *   if (crc32(image, len) != expected) { ... }
 *
 * There is one unit: don't call crc32() from an interrupt and from the code it
 * interrupts. */
#ifndef FW_CRC_H
#define FW_CRC_H

#include <stddef.h>

#include "fw.h"

uint32_t crc32(const void *data, size_t len);

#endif
