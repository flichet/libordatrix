/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/ordatrix.h"
#include "unity.h"

#include <string.h>

static uint32_t g_custom_crc_calls = 0U;

void setUp(void) { g_custom_crc_calls = 0U; }

void tearDown(void) {}

static uint32_t test_custom_crc_hook(odx_crc_profile_t profile, const void *data, size_t len) {
    g_custom_crc_calls++;
    return odx_crc_compute(profile, data, len);
}

static odx_hdr_t make_valid_hdr(uint8_t msg_type, uint16_t payload_len) {
    odx_hdr_t hdr;
    hdr.magic = ODX_FRAME_MAGIC;
    hdr.proto_ver = ODX_PROTO_VERSION;
    hdr.msg_type = msg_type;
    hdr.node_id = 0x0102U;
    hdr.flags = ODX_FLAG_NONE;
    hdr.boot_id = 0xA5A55A5AU;
    hdr.seq_or_req_id = 17U;
    hdr.tick_ms = 123456U;
    hdr.schema_or_cmd = 0x0042U;
    hdr.payload_len = payload_len;
    return hdr;
}

static void test_frame_dgram_and_pipe_roundtrip(void) {
    uint8_t payload[ODX_DEFAULT_MAX_PAYLOAD];
    for (size_t i = 0U; i < sizeof(payload); ++i) {
        payload[i] = (uint8_t)((i * 7U + 3U) & 0xFFU);
    }

    static const uint16_t dgram_sizes[] = {0U, 1U, ODX_DEFAULT_MAX_PAYLOAD};
    for (size_t i = 0U; i < sizeof(dgram_sizes) / sizeof(dgram_sizes[0]); ++i) {
        uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
        uint16_t wire_len = 0U;
        odx_hdr_t in_hdr = make_valid_hdr(ODX_MSG_TELEMETRY_BATCH, dgram_sizes[i]);
        TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &in_hdr, (dgram_sizes[i] > 0U) ? payload : NULL,
                                                 wire, (uint16_t)sizeof(wire), &wire_len, NULL));
        TEST_ASSERT_EQUAL_UINT16((uint16_t)(ODX_ENVELOPE_OVERHEAD + dgram_sizes[i]), wire_len);
        TEST_ASSERT_EQUAL_UINT8((uint8_t)'O', wire[0]);
        TEST_ASSERT_EQUAL_UINT8((uint8_t)'X', wire[1]);

        odx_hdr_t out_hdr;
        const uint8_t *out_payload = NULL;
        TEST_ASSERT_EQUAL_INT32(
            ODX_OK, odx_frame_validate(ODX_CHANNEL_DGRAM, 0U, wire, wire_len, &out_hdr, &out_payload, NULL));
        TEST_ASSERT_EQUAL_MEMORY(&in_hdr, &out_hdr, sizeof(in_hdr));
        if (dgram_sizes[i] > 0U) {
            TEST_ASSERT_EQUAL_PTR(wire + ODX_HDR_SIZE, out_payload);
            TEST_ASSERT_EQUAL_MEMORY(payload, out_payload, dgram_sizes[i]);
        } else {
            TEST_ASSERT_NULL(out_payload);
        }
    }

    static const uint16_t pipe_sizes[] = {0U, 1U, ODX_DEFAULT_MAX_PAYLOAD};
    for (size_t i = 0U; i < sizeof(pipe_sizes) / sizeof(pipe_sizes[0]); ++i) {
        uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
        uint16_t wire_len = 0U;
        odx_hdr_t in_hdr = make_valid_hdr(ODX_MSG_CMD_EXEC, pipe_sizes[i]);
        TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &in_hdr, (pipe_sizes[i] > 0U) ? payload : NULL,
                                                 wire, (uint16_t)sizeof(wire), &wire_len, NULL));
        TEST_ASSERT_EQUAL_UINT16((uint16_t)(ODX_ENVELOPE_OVERHEAD + pipe_sizes[i]), wire_len);

        odx_hdr_t out_hdr;
        const uint8_t *out_payload = NULL;
        TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                odx_frame_validate(ODX_CHANNEL_PIPE, 0U, wire, wire_len, &out_hdr, &out_payload, NULL));
        TEST_ASSERT_EQUAL_MEMORY(&in_hdr, &out_hdr, sizeof(in_hdr));
    }
}

static void test_frame_reject_invalid_headers_and_mtu(void) {
    uint8_t wire[ODX_DEFAULT_FRAME_SIZE + 16U];
    uint16_t wire_len = 0U;
    uint8_t dummy_payload[ODX_DEFAULT_MAX_PAYLOAD + 1U];
    memset(dummy_payload, 0x55, sizeof(dummy_payload));

    odx_hdr_t bad = make_valid_hdr(ODX_MSG_TELEMETRY_BATCH, ODX_DEFAULT_MAX_PAYLOAD + 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &bad, dummy_payload, wire,
                                                                   (uint16_t)sizeof(wire), &wire_len, NULL));

    bad = make_valid_hdr(ODX_MSG_CMD_EXEC, ODX_DEFAULT_MAX_PAYLOAD + 1U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &bad, dummy_payload, wire,
                                                                   (uint16_t)sizeof(wire), &wire_len, NULL));

    bad = make_valid_hdr(ODX_MSG_TELEMETRY_BATCH, 4U);
    bad.node_id = ODX_NODE_ID_ANY;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_NODE_ID, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &bad, dummy_payload, wire,
                                                                  (uint16_t)sizeof(wire), &wire_len, NULL));

    bad = make_valid_hdr(ODX_MSG_TELEMETRY_BATCH, 4U);
    bad.boot_id = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_BOOT_ID, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &bad, dummy_payload, wire,
                                                                  (uint16_t)sizeof(wire), &wire_len, NULL));

    bad = make_valid_hdr(ODX_MSG_TELEMETRY_BATCH, 4U);
    bad.magic = 0x1234U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_MAGIC, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &bad, dummy_payload, wire,
                                                                (uint16_t)sizeof(wire), &wire_len, NULL));

    bad = make_valid_hdr(ODX_MSG_TELEMETRY_BATCH, 4U);
    bad.proto_ver = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_VERSION, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &bad, dummy_payload, wire,
                                                                  (uint16_t)sizeof(wire), &wire_len, NULL));

    bad = make_valid_hdr(ODX_MSG_CMD_EXEC, 4U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_MSG_TYPE, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &bad, dummy_payload, wire,
                                                                   (uint16_t)sizeof(wire), &wire_len, NULL));

    bad = make_valid_hdr(ODX_MSG_TELEMETRY_BATCH, 4U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_MSG_TYPE, odx_frame_encode(ODX_CHANNEL_PIPE, 0U, &bad, dummy_payload, wire,
                                                                   (uint16_t)sizeof(wire), &wire_len, NULL));

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL,
                            odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &bad, dummy_payload, wire, 10U, &wire_len, NULL));
}

static void test_frame_bit_flips_and_zero_trust_guarantee(void) {
    const uint8_t payload[16] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U, 9U, 10U, 11U, 12U, 13U, 14U, 15U, 16U};
    uint8_t wire[ODX_DEFAULT_FRAME_SIZE];
    uint16_t wire_len = 0U;
    odx_hdr_t hdr = make_valid_hdr(ODX_MSG_TELEMETRY_BATCH, (uint16_t)sizeof(payload));

    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &hdr, payload, wire, (uint16_t)sizeof(wire), &wire_len, NULL));

    odx_hdr_t sentinel;
    memset(&sentinel, 0xCC, sizeof(sentinel));

    for (uint16_t byte_idx = 0U; byte_idx < wire_len; ++byte_idx) {
        for (uint8_t bit_idx = 0U; bit_idx < 8U; ++bit_idx) {
            uint8_t corrupted[ODX_DEFAULT_FRAME_SIZE];
            memcpy(corrupted, wire, wire_len);
            corrupted[byte_idx] ^= (uint8_t)(1U << bit_idx);

            odx_hdr_t out_hdr = sentinel;
            const uint8_t *out_payload = (const uint8_t *)(uintptr_t)0x1U;
            odx_status_t st =
                odx_frame_validate(ODX_CHANNEL_DGRAM, 0U, corrupted, wire_len, &out_hdr, &out_payload, NULL);
            TEST_ASSERT_NOT_EQUAL_INT32(ODX_OK, st);
            TEST_ASSERT_EQUAL_MEMORY(&sentinel, &out_hdr, sizeof(sentinel));
            TEST_ASSERT_EQUAL_PTR((const uint8_t *)(uintptr_t)0x1U, out_payload);
        }
    }

    uint8_t dbl[ODX_DEFAULT_FRAME_SIZE] = {0};
    memcpy(dbl, wire, wire_len);
    dbl[ODX_HDR_SIZE + 2U] ^= 0x01U;
    dbl[ODX_HDR_SIZE + 9U] ^= 0x80U;
    odx_hdr_t out_hdr = sentinel;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC,
                            odx_frame_validate(ODX_CHANNEL_DGRAM, 0U, dbl, wire_len, &out_hdr, NULL, NULL));
    TEST_ASSERT_EQUAL_MEMORY(&sentinel, &out_hdr, sizeof(sentinel));

    uint8_t burst[ODX_DEFAULT_FRAME_SIZE] = {0};
    memcpy(burst, wire, wire_len);
    burst[ODX_HDR_SIZE + 0U] ^= 0xFFU;
    burst[ODX_HDR_SIZE + 1U] ^= 0xAAU;
    burst[ODX_HDR_SIZE + 2U] ^= 0x55U;
    burst[ODX_HDR_SIZE + 3U] ^= 0x3CU;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_CRC,
                            odx_frame_validate(ODX_CHANNEL_DGRAM, 0U, burst, wire_len, &out_hdr, NULL, NULL));

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_frame_validate(ODX_CHANNEL_DGRAM, 0U, wire,
                                                                   (uint16_t)(wire_len - 1U), &out_hdr, NULL, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH,
                            odx_frame_validate(ODX_CHANNEL_DGRAM, 0U, wire, 27U, &out_hdr, NULL, NULL));

    uint8_t oversized[ODX_DEFAULT_FRAME_SIZE + 2U];
    memcpy(oversized, wire, wire_len);
    TEST_ASSERT_EQUAL_INT32(
        ODX_ERR_MTU_EXCEEDED,
        odx_frame_validate(ODX_CHANNEL_DGRAM, 0U, oversized, ODX_DEFAULT_FRAME_SIZE + 1U, &out_hdr, NULL, NULL));

    uint16_t custom_len = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_encode(ODX_CHANNEL_DGRAM, 0U, &hdr, payload, wire, (uint16_t)sizeof(wire),
                                                     &custom_len, test_custom_crc_hook));
    TEST_ASSERT_EQUAL_INT32(
        ODX_OK, odx_frame_validate(ODX_CHANNEL_DGRAM, 0U, wire, custom_len, &out_hdr, NULL, test_custom_crc_hook));
    TEST_ASSERT_EQUAL_UINT32(2U, g_custom_crc_calls);
}

static void test_frame_unified_and_adaptive_ceilings(void) {
    TEST_ASSERT_EQUAL_UINT8(28U, odx_frame_overhead(ODX_CRC32C));
    TEST_ASSERT_EQUAL_UINT8(25U, odx_frame_overhead(ODX_CRC8_FAST));
    TEST_ASSERT_EQUAL_UINT8(26U, odx_frame_overhead(ODX_CRC16_K4));
    TEST_ASSERT_EQUAL_UINT8(28U, odx_frame_overhead(ODX_CRC32_K6));
    TEST_ASSERT_EQUAL_UINT8(0U, odx_frame_overhead((odx_crc_profile_t)99));
    TEST_ASSERT_EQUAL_UINT32(0U, odx_hdr_total_frame_len(NULL));

    TEST_ASSERT_EQUAL_UINT16(ODX_DEFAULT_MAX_PAYLOAD, odx_channel_max_payload(ODX_CHANNEL_DGRAM));
    TEST_ASSERT_EQUAL_UINT16(ODX_DEFAULT_MAX_PAYLOAD, odx_channel_max_payload(ODX_CHANNEL_PIPE));
    TEST_ASSERT_EQUAL_UINT16(ODX_DEFAULT_MAX_PAYLOAD, odx_channel_max_payload(ODX_CHANNEL_UNIFIED));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_channel_max_payload((odx_channel_mode_t)99));

    TEST_ASSERT_EQUAL_UINT16(ODX_DEFAULT_FRAME_SIZE, odx_channel_max_frame(ODX_CHANNEL_DGRAM));
    TEST_ASSERT_EQUAL_UINT16(ODX_DEFAULT_FRAME_SIZE, odx_channel_max_frame(ODX_CHANNEL_PIPE));
    TEST_ASSERT_EQUAL_UINT16(ODX_DEFAULT_FRAME_SIZE, odx_channel_max_frame(ODX_CHANNEL_UNIFIED));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_channel_max_frame((odx_channel_mode_t)99));

    TEST_ASSERT_EQUAL_UINT16(0U, odx_channel_effective_max_frame((odx_channel_mode_t)99, 128U));
    TEST_ASSERT_EQUAL_UINT16(ODX_DEFAULT_FRAME_SIZE, odx_channel_effective_max_frame(ODX_CHANNEL_UNIFIED, 0U));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_channel_effective_max_frame(ODX_CHANNEL_UNIFIED, 63U));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_channel_effective_max_frame(ODX_CHANNEL_DGRAM, ODX_MAX_FRAME_SIZE + 1U));
    TEST_ASSERT_EQUAL_UINT16(0U, odx_channel_effective_max_frame(ODX_CHANNEL_UNIFIED, ODX_MAX_FRAME_SIZE + 1U));
    TEST_ASSERT_EQUAL_UINT16(4096U, odx_channel_effective_max_frame(ODX_CHANNEL_DGRAM, 4096U));
    TEST_ASSERT_EQUAL_UINT16(ODX_MAX_FRAME_SIZE,
                             odx_channel_effective_max_frame(ODX_CHANNEL_UNIFIED, ODX_MAX_FRAME_SIZE));
    TEST_ASSERT_EQUAL_UINT16(64U, odx_channel_effective_max_frame(ODX_CHANNEL_UNIFIED, 64U));
    TEST_ASSERT_EQUAL_UINT16(256U, odx_channel_effective_max_frame(ODX_CHANNEL_UNIFIED, 256U));

    odx_hdr_t uh = make_valid_hdr(ODX_MSG_TELEMETRY_BATCH, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_validate_header(&uh, ODX_CHANNEL_UNIFIED, 256U));
    uh = make_valid_hdr(ODX_MSG_HEARTBEAT, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_frame_validate_header(&uh, ODX_CHANNEL_UNIFIED, 256U));
    uh.msg_type = 0xFFU;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_MSG_TYPE, odx_frame_validate_header(&uh, ODX_CHANNEL_UNIFIED, 256U));
    uh = make_valid_hdr(ODX_MSG_TELEMETRY_BATCH, 8U);
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_frame_validate_header(&uh, ODX_CHANNEL_UNIFIED, 32U));
    uh.payload_len = 229U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_MTU_EXCEEDED, odx_frame_validate_header(&uh, ODX_CHANNEL_UNIFIED, 256U));

    uint8_t pl[12] = {1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U, 9U, 10U, 11U, 12U};
    uint8_t wire[128];
    uint16_t wlen = 0U;
    static const uint8_t u_types[2] = {ODX_MSG_TELEMETRY_BATCH, ODX_MSG_HEARTBEAT};
    for (size_t i = 0U; i < 2U; ++i) {
        odx_hdr_t in_h = make_valid_hdr(u_types[i], sizeof(pl));
        odx_hdr_t out_h;
        const uint8_t *out_pl = NULL;
        TEST_ASSERT_EQUAL_INT32(
            ODX_OK, odx_frame_encode(ODX_CHANNEL_UNIFIED, 128U, &in_h, pl, wire, sizeof(wire), &wlen, NULL));
        TEST_ASSERT_EQUAL_INT32(ODX_OK,
                                odx_frame_validate(ODX_CHANNEL_UNIFIED, 128U, wire, wlen, &out_h, &out_pl, NULL));
        TEST_ASSERT_EQUAL_MEMORY(&in_h, &out_h, sizeof(in_h));
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_frame_dgram_and_pipe_roundtrip);
    RUN_TEST(test_frame_reject_invalid_headers_and_mtu);
    RUN_TEST(test_frame_bit_flips_and_zero_trust_guarantee);
    RUN_TEST(test_frame_unified_and_adaptive_ceilings);
    return UNITY_END();
}
