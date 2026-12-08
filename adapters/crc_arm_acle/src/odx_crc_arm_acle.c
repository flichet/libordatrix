/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_crc_arm_acle.h"

#include <string.h>

#include "ordatrix/odx_crc.h"

#if defined(__aarch64__) || defined(__LP64__) || (UINTPTR_MAX == UINT64_MAX)
#define ODX_ARM_CRC_ALIGN 8U
#else
#define ODX_ARM_CRC_ALIGN 4U
#endif

#if defined(__ARM_FEATURE_CRC32) && (__ARM_FEATURE_CRC32 != 0)
#include <arm_acle.h>

bool odx_crc32c_arm_acle_hw_available(void) { return true; }

static inline uint32_t odx_arm_step8(uint32_t crc, uint8_t v) { return __crc32cb(crc, v); }

static inline uint32_t odx_arm_step16(uint32_t crc, uint16_t v) { return __crc32ch(crc, v); }

static inline uint32_t odx_arm_step32(uint32_t crc, uint32_t v) { return __crc32cw(crc, v); }

#if (ODX_ARM_CRC_ALIGN == 8U)
static inline uint32_t odx_arm_step64(uint32_t crc, uint64_t v) { return __crc32cd(crc, v); }
#endif

#else

bool odx_crc32c_arm_acle_hw_available(void) { return false; }

static inline uint32_t odx_arm_step8(uint32_t crc, uint8_t v) { return odx_crc32c_update(crc, &v, sizeof(v)); }

static inline uint32_t odx_arm_step16(uint32_t crc, uint16_t v) { return odx_crc32c_update(crc, &v, sizeof(v)); }

static inline uint32_t odx_arm_step32(uint32_t crc, uint32_t v) { return odx_crc32c_update(crc, &v, sizeof(v)); }

#if (ODX_ARM_CRC_ALIGN == 8U)
static inline uint32_t odx_arm_step64(uint32_t crc, uint64_t v) { return odx_crc32c_update(crc, &v, sizeof(v)); }
#endif

#endif

uint32_t odx_crc32c_arm_acle_update(uint32_t crc, const void *data, size_t len) {
    if ((data == NULL) || (len == 0U)) { return crc; }

    const uint8_t *p = (const uint8_t *)data;
    uintptr_t addr = (uintptr_t)p;
    while ((len > 0U) && ((addr & (uintptr_t)(ODX_ARM_CRC_ALIGN - 1U)) != 0U)) {
        crc = odx_arm_step8(crc, *p);
        p++;
        addr++;
        len--;
    }

#if (ODX_ARM_CRC_ALIGN == 8U)
    while (len >= 8U) {
        uint64_t w64 = 0U;
        memcpy(&w64, p, sizeof(w64));
        crc = odx_arm_step64(crc, w64);
        p += 8U;
        len -= 8U;
    }
#endif

    while (len >= 4U) {
        uint32_t w32 = 0U;
        memcpy(&w32, p, sizeof(w32));
        crc = odx_arm_step32(crc, w32);
        p += 4U;
        len -= 4U;
    }

    if (len >= 2U) {
        uint16_t w16 = 0U;
        memcpy(&w16, p, sizeof(w16));
        crc = odx_arm_step16(crc, w16);
        p += 2U;
        len -= 2U;
    }

    if (len == 1U) { crc = odx_arm_step8(crc, *p); }

    return crc;
}

uint32_t odx_crc32c_arm_acle(const void *data, size_t len) {
    uint32_t crc = odx_crc32c_init();
    crc = odx_crc32c_arm_acle_update(crc, data, len);
    return odx_crc32c_finalize(crc);
}

uint32_t odx_arm_acle_crc(odx_crc_profile_t profile, const void *data, size_t len) {
    if (profile == ODX_CRC32C) { return odx_crc32c_arm_acle(data, len); }
    return odx_crc_compute(profile, data, len);
}
