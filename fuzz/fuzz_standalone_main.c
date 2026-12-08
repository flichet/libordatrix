/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static uint64_t next_rand(uint64_t *state) {
    uint64_t x = *state;
    x ^= x >> 12U;
    x ^= x << 25U;
    x ^= x >> 27U;
    *state = x;
    return x * 0x2545F4914F6CDD1DULL;
}

int main(int argc, char **argv) {
    uint64_t iters = 50000ULL;
    if (argc > 1) {
        char *endptr = NULL;
        errno = 0;
        unsigned long long parsed = strtoull(argv[1], &endptr, 10);
        if ((errno == 0) && (endptr != argv[1]) && (*endptr == '\0') && (parsed > 0ULL)) { iters = (uint64_t)parsed; }
    }

    static const uint8_t seed_magic[32] = {0x4FU, 0x58U, 0x01U, 0x30U, 0x01U, 0x00U, 0x01U, 0x00U, 0xAAU, 0x55U, 0x11U,
                                           0x22U, 0x01U, 0x00U, 0x00U, 0x00U, 0x10U, 0x00U, 0x00U, 0x00U, 0x00U, 0x40U,
                                           0x00U, 0x9BU, 0xA1U, 0x61U, 0x61U, 0x01U, 0x00U, 0x00U, 0x00U, 0x00U};
    static const uint8_t seed_cbor[10] = {0x81U, 0xFBU, 0x7FU, 0xF8U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};

    LLVMFuzzerTestOneInput(NULL, 0U);
    LLVMFuzzerTestOneInput(seed_magic, sizeof(seed_magic));
    LLVMFuzzerTestOneInput(seed_cbor, sizeof(seed_cbor));

    uint64_t rng = 0x9E3779B97F4A7C15ULL;
    for (uint64_t i = 0ULL; i < iters; ++i) {
        size_t len = (size_t)(next_rand(&rng) % 2047U) + 1U;
        if ((i % 4U) == 0U) { len = (size_t)(next_rand(&rng) % 64U) + 1U; }
        uint8_t *buf = (uint8_t *)malloc(len > 0U ? len : 1U);
        if (buf == NULL) { return 1; }
        for (size_t j = 0U; j < len; j += 8U) {
            uint64_t r = next_rand(&rng);
            size_t cp = ((len - j) < 8U) ? (len - j) : 8U;
            memcpy(&buf[j], &r, cp);
        }
        if ((i % 3U) == 0U) {
            size_t slen = (len < sizeof(seed_magic)) ? len : sizeof(seed_magic);
            memcpy(buf, seed_magic, slen);
            if (len > 2U) { buf[2] = (uint8_t)((next_rand(&rng) % 3U) + 1U); }
            if (len > 10U) { buf[next_rand(&rng) % len] ^= (uint8_t)next_rand(&rng); }
        }
        (void)LLVMFuzzerTestOneInput(buf, len);
        free(buf);
    }

    printf("[fuzz_standalone] iterations=%llu status=ok\n", (unsigned long long)iters);
    return 0;
}
