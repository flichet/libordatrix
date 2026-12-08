/* SPDX-License-Identifier: Apache-2.0 */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "mock_io.h"
#include "ordatrix/odx_blob.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_schema.h"
#include "ordatrix/ordatrix.h"
#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_SCOPE)
#define ODX_MOD_SCOPE 1
#include "ordatrix/odx_scope.h"
#else
#define ODX_MOD_SCOPE 0
#endif
#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_PERSIST)
#define ODX_MOD_PERSIST 1
#include "ordatrix/odx_persist.h"
#else
#define ODX_MOD_PERSIST 0
#endif
#if !defined(ODX_HAS_MODULE_GUARDS) || defined(ODX_TEST_HAS_OTA)
#define ODX_MOD_OTA 1
#include "ordatrix/odx_ota.h"
#else
#define ODX_MOD_OTA 0
#endif
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

#if ODX_MOD_OTA
typedef struct {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t buf[64];
    size_t len;
} sha256_ctx_t;

static uint32_t rotr32(uint32_t x, uint32_t n) { return (x >> n) | (x << (32U - n)); }

static void sha256_block(sha256_ctx_t *ctx, const uint8_t b[64]) {
    static const uint32_t k[64] = {
        0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
        0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
        0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
        0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
        0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
        0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
        0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
        0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U};
    uint32_t w[64], s[8];
    for (uint32_t i = 0U; i < 16U; ++i) {
        w[i] = ((uint32_t)b[i * 4U] << 24U) | ((uint32_t)b[i * 4U + 1U] << 16U) | ((uint32_t)b[i * 4U + 2U] << 8U) |
               (uint32_t)b[i * 4U + 3U];
    }
    for (uint32_t i = 16U; i < 64U; ++i) {
        uint32_t s0 = rotr32(w[i - 15U], 7U) ^ rotr32(w[i - 15U], 18U) ^ (w[i - 15U] >> 3U);
        uint32_t s1 = rotr32(w[i - 2U], 17U) ^ rotr32(w[i - 2U], 19U) ^ (w[i - 2U] >> 10U);
        w[i] = w[i - 16U] + s0 + w[i - 7U] + s1;
    }
    memcpy(s, ctx->state, sizeof(s));
    for (uint32_t i = 0U; i < 64U; ++i) {
        uint32_t S1 = rotr32(s[4], 6U) ^ rotr32(s[4], 11U) ^ rotr32(s[4], 25U);
        uint32_t ch = (s[4] & s[5]) ^ ((~s[4]) & s[6]);
        uint32_t t1 = s[7] + S1 + ch + k[i] + w[i];
        uint32_t S0 = rotr32(s[0], 2U) ^ rotr32(s[0], 13U) ^ rotr32(s[0], 22U);
        uint32_t maj = (s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]);
        uint32_t t2 = S0 + maj;
        s[7] = s[6];
        s[6] = s[5];
        s[5] = s[4];
        s[4] = s[3] + t1;
        s[3] = s[2];
        s[2] = s[1];
        s[1] = s[0];
        s[0] = t1 + t2;
    }
    for (uint32_t i = 0U; i < 8U; ++i) {
        ctx->state[i] += s[i];
    }
}

static void sha256_init(sha256_ctx_t *ctx) {
    static const uint32_t iv[8] = {0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
                                   0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U};
    memcpy(ctx->state, iv, sizeof(iv));
    ctx->bitlen = 0ULL;
    ctx->len = 0U;
}

static void sha256_update(sha256_ctx_t *ctx, const uint8_t *d, size_t n) {
    for (size_t i = 0U; i < n; ++i) {
        ctx->buf[ctx->len++] = d[i];
        if (ctx->len == 64U) {
            sha256_block(ctx, ctx->buf);
            ctx->bitlen += 512ULL;
            ctx->len = 0U;
        }
    }
}

static void sha256_final(sha256_ctx_t *ctx, uint8_t out[32]) {
    ctx->bitlen += (uint64_t)ctx->len * 8ULL;
    ctx->buf[ctx->len++] = 0x80U;
    if (ctx->len > 56U) {
        while (ctx->len < 64U) {
            ctx->buf[ctx->len++] = 0U;
        }
        sha256_block(ctx, ctx->buf);
        ctx->len = 0U;
    }
    while (ctx->len < 56U) {
        ctx->buf[ctx->len++] = 0U;
    }
    for (uint32_t i = 0U; i < 8U; ++i) {
        ctx->buf[56U + i] = (uint8_t)(ctx->bitlen >> (56U - (i * 8U)));
    }
    sha256_block(ctx, ctx->buf);
    for (uint32_t i = 0U; i < 8U; ++i) {
        out[i * 4U] = (uint8_t)(ctx->state[i] >> 24U);
        out[i * 4U + 1U] = (uint8_t)(ctx->state[i] >> 16U);
        out[i * 4U + 2U] = (uint8_t)(ctx->state[i] >> 8U);
        out[i * 4U + 3U] = (uint8_t)ctx->state[i];
    }
}

static void hmac_sha256(const uint8_t key[32], const uint8_t *msg, size_t len, uint8_t mac[32]) {
    uint8_t ipad[64], opad[64], inner[32];
    for (size_t i = 0U; i < 64U; ++i) {
        uint8_t k = (i < 32U) ? key[i] : 0U;
        ipad[i] = (uint8_t)(k ^ 0x36U);
        opad[i] = (uint8_t)(k ^ 0x5CU);
    }
    sha256_ctx_t c;
    sha256_init(&c);
    sha256_update(&c, ipad, 64U);
    sha256_update(&c, msg, len);
    sha256_final(&c, inner);
    sha256_init(&c);
    sha256_update(&c, opad, 64U);
    sha256_update(&c, inner, 32U);
    sha256_final(&c, mac);
}

typedef struct {
    uint8_t flash[512];
    uint8_t key[32];
    uint8_t expected_mac[32];
    sha256_ctx_t sha;
    uint32_t aborts;
    uint32_t commits;
} sec_ota_t;

static odx_status_t sec_erase(void *c, uint32_t sz) {
    sec_ota_t *s = (sec_ota_t *)c;
    if (sz > sizeof(s->flash)) { return ODX_ERR_TOO_LARGE; }
    memset(s->flash, 0xFF, sz);
    return ODX_OK;
}
static odx_status_t sec_write(void *c, uint32_t off, const uint8_t *d, size_t n) {
    sec_ota_t *s = (sec_ota_t *)c;
    if ((size_t)off + n > sizeof(s->flash)) { return ODX_ERR_TOO_LARGE; }
    memcpy(s->flash + off, d, n);
    return ODX_OK;
}
static void sec_abort(void *c) { ((sec_ota_t *)c)->aborts++; }
static void sec_hb(void *c) { sha256_init(&((sec_ota_t *)c)->sha); }
static void sec_hu(void *c, const uint8_t *d, size_t n) { sha256_update(&((sec_ota_t *)c)->sha, d, n); }
static void sec_hf(void *c, uint8_t out[32]) { sha256_final(&((sec_ota_t *)c)->sha, out); }
static bool sec_verify(void *c, uint32_t img_sz, uint32_t calc_crc, const uint8_t *sha256_or_null) {
    (void)img_sz;
    (void)calc_crc;
    const sec_ota_t *s = (const sec_ota_t *)c;
    if (sha256_or_null == NULL) { return false; }
    uint8_t mac[32];
    hmac_sha256(s->key, sha256_or_null, 32U, mac);
    uint8_t diff = 0U;
    for (size_t i = 0U; i < 32U; ++i) {
        diff |= (uint8_t)(mac[i] ^ s->expected_mac[i]);
    }
    return diff == 0U;
}
static void sec_commit(void *c, uint32_t img_sz, uint32_t crc) {
    (void)img_sz;
    (void)crc;
    ((sec_ota_t *)c)->commits++;
}

static void test_ota_real_sha256_mac_and_state_locks(void) {
    static const uint8_t abc_exp[32] = {0xbaU, 0x78U, 0x16U, 0xbfU, 0x8fU, 0x01U, 0xcfU, 0xeaU, 0x41U, 0x41U, 0x40U,
                                        0xdeU, 0x5dU, 0xaeU, 0x22U, 0x23U, 0xb0U, 0x03U, 0x61U, 0xa3U, 0x96U, 0x17U,
                                        0x7aU, 0x9cU, 0xb4U, 0x10U, 0xffU, 0x61U, 0xf2U, 0x00U, 0x15U, 0xadU};
    sha256_ctx_t chk;
    uint8_t digest[32];
    sha256_init(&chk);
    sha256_update(&chk, (const uint8_t *)"abc", 3U);
    sha256_final(&chk, digest);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(abc_exp, digest, 32U);

    sec_ota_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    for (size_t i = 0U; i < sizeof(ctx.key); ++i) {
        ctx.key[i] = (uint8_t)(0xA0U + i);
    }
    const odx_ota_flash_io_t fio = {sec_erase, sec_write, sec_abort};
    odx_ota_cfg_t cfg = {&fio,   &ctx, sizeof(ctx.flash), true, sec_verify, sec_hb, sec_hu,
                         sec_hf, &ctx, sec_commit,        &ctx};
    odx_ota_t ota;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_init(&ota, &cfg));

    uint8_t img[64];
    for (size_t i = 0U; i < sizeof(img); ++i) {
        img[i] = (uint8_t)(i ^ 0x3CU);
    }
    uint32_t img_crc = odx_crc32c(img, sizeof(img));
    sha256_init(&chk);
    sha256_update(&chk, img, sizeof(img));
    sha256_final(&chk, digest);
    hmac_sha256(ctx.key, digest, 32U, ctx.expected_mac);

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_on_chunk(&ota, 1U, 0U, img, 0U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_chunk(&ota, 1U, 0U, img, sizeof(img)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_commit(&ota, 1U, sizeof(img), img_crc));
    TEST_ASSERT_EQUAL_INT(ODX_OTA_STATE_VERIFIED, ota.state);

    /* VERIFIED state blocks offset=0 wipes, len=0 chunks, and stray on_abort until reset() */
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BLOB_STATE, odx_ota_on_chunk(&ota, 1U, 0U, img, sizeof(img)));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_on_chunk(&ota, 1U, 0U, img, 0U));
    odx_ota_on_abort(&ota, 1U, ODX_ERR_IO);
    TEST_ASSERT_EQUAL_INT(ODX_OTA_STATE_VERIFIED, ota.state);

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_commit_cmd_handler(&ota, 0));
    TEST_ASSERT_EQUAL_INT(ODX_OTA_STATE_COMMITTED, ota.state);
    TEST_ASSERT_EQUAL_UINT32(1U, ctx.commits);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BLOB_STATE, odx_ota_on_chunk(&ota, 1U, 0U, img, sizeof(img)));
    odx_ota_on_abort(&ota, 1U, ODX_ERR_IO);
    TEST_ASSERT_EQUAL_INT(ODX_OTA_STATE_COMMITTED, ota.state);

    /* Wrong HMAC fails closed in on_commit */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_reset(&ota));
    TEST_ASSERT_EQUAL_INT(ODX_OTA_STATE_IDLE, ota.state);
    ctx.expected_mac[0] ^= 0xFFU;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_ota_on_chunk(&ota, 1U, 0U, img, sizeof(img)));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_ACCESS_DENIED, odx_ota_on_commit(&ota, 1U, sizeof(img), img_crc));
    TEST_ASSERT_EQUAL_INT(ODX_OTA_STATE_REJECTED, ota.state);

    /* Partial hash vtable must fail closed in odx_ota_init */
    odx_ota_cfg_t bad_cfg = cfg;
    bad_cfg.hash_begin = sec_hb;
    bad_cfg.hash_update = NULL;
    bad_cfg.hash_finish = NULL;
    odx_ota_t bad_ota;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_init(&bad_ota, &bad_cfg));
    bad_cfg = cfg;
    bad_cfg.hash_begin = NULL;
    bad_cfg.hash_update = sec_hu;
    bad_cfg.hash_finish = sec_hf;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_ota_init(&bad_ota, &bad_cfg));
}
#endif /* ODX_MOD_OTA */

int main(void) {
    UNITY_BEGIN();
#if ODX_MOD_OTA
    RUN_TEST(test_ota_real_sha256_mac_and_state_locks);
#endif
    return UNITY_END();
}
