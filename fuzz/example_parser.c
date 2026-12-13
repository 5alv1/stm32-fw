/* Example harness that runs rehosted and in place: a tiny length-prefixed
 * message parser, standing in for your own protocol code.
 *
 * FUZZ_SRCS:            (list the .c files under test, e.g. app/nonsecure/parser.c)
 * FUZZ_MODES: rehost target
 */
#include "fuzz.h"

#define NAME_MAX_LEN 16u

/* Message: <length> <name bytes>. Returns the length kept, or -1. */
static int parse_name(const uint8_t *msg, size_t size, char name[NAME_MAX_LEN])
{
    if (size < 1u) {
        return -1;
    }
    size_t len = msg[0];
    /* Both checks matter: drop one and the fuzzer finds it. */
    if (len > size - 1u || len >= NAME_MAX_LEN) {
        return -1;
    }
    for (size_t i = 0; i < len; i++) {
        name[i] = (char)msg[1u + i];
    }
    name[len] = '\0';
    return (int)len;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    char name[NAME_MAX_LEN];
    int n = parse_name(data, size, name);
    FUZZ_CHECK(n < (int)NAME_MAX_LEN);
    return 0;
}
