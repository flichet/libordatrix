/* SPDX-License-Identifier: Apache-2.0 */
#include <stdlib.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/odx_link_internal.h"
#include "../src/odx_session_internal.h"
#include "mock_io.h"
#include "ordatrix/odx_arq.h"
#include "ordatrix/odx_blob.h"
#include "ordatrix/odx_callbacks.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_dgram.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_link.h"
#include "ordatrix/odx_persist.h"
#include "ordatrix/odx_router.h"
#include "ordatrix/odx_rs485.h"
#include "ordatrix/odx_schema.h"
#include "ordatrix/odx_session.h"
#include "ordatrix/odx_xfer.h"
#include "unity.h"

void setUp(void) {}

void tearDown(void) {}

static odx_status_t pmx_build_frame(uint8_t *out, uint16_t cap, uint16_t *olen, uint8_t mtype, uint16_t nid,
                                    uint32_t seq, uint16_t flags, uint16_t dst_id, const uint8_t *pay, uint16_t plen) {
    odx_hdr_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = ODX_FRAME_MAGIC;
    hdr.proto_ver = ODX_PROTO_VERSION;
    hdr.msg_type = mtype;
    hdr.node_id = nid;
    hdr.boot_id = (seq > 1U) ? 2U : 1U;
    hdr.flags = flags;
    hdr.seq_or_req_id = seq;
    hdr.payload_len = plen;
    return odx_frame_encode_addressed(ODX_CHANNEL_UNIFIED, 512U, &hdr, dst_id, pay, out, cap, olen, NULL);
}

typedef struct {
    uint8_t slots[2][512];
    bool stale_read;
} pm_err_nv_t;

static odx_status_t pm_er_read(void *c, uint8_t s, uint32_t off, uint8_t *dst, size_t len) {
    pm_err_nv_t *nv = (pm_err_nv_t *)c;
    if (nv->stale_read) {
        memset(dst, 0xAA, len);
        return ODX_OK;
    }
    memcpy(dst, &nv->slots[s][off], len);
    return ODX_OK;
}

static odx_status_t pm_er_write(void *c, uint8_t s, const uint8_t *src, size_t len) {
    memcpy(&((pm_err_nv_t *)c)->slots[s][0], src, len);
    return ODX_OK;
}

static void r4_de(void *c, bool hi) {
    (void)c;
    (void)hi;
}

static odx_status_t r4_dma(void *c, const uint8_t *d, uint16_t n) {
    (void)c;
    (void)d;
    (void)n;
    return ODX_OK;
}

static uint32_t r4_tick(void *c) {
    (void)c;
    return 10U;
}

static int32_t pm_arq_send(void *c, const uint8_t *d, uint16_t n) {
    (void)c;
    (void)d;
    return (int32_t)n;
}

static void pm_arq_deliver(void *c, const uint8_t *d, size_t n) {
    (void)c;
    (void)d;
    (void)n;
}

static void test_persist_bounds_and_nv_errors(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    static uint8_t mem[10240];
    odx_link_entry_t entries[8];
    odx_link_t lnk;
    odx_link_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.pipe_io = &bus.pipe_io_a;
    cfg.pipe_io_ctx = &bus.ctx_a;
    cfg.entries = entries;
    cfg.entries_cap = 8U;
    cfg.pipe_rx_buf = mem;
    cfg.pipe_rx_buf_cap = 2048U;
    cfg.pipe_tx_buf = mem + 2048U;
    cfg.pipe_tx_buf_cap = 2048U;
    cfg.node_id = 1U;
    cfg.boot_id = 1U;
    TEST_ASSERT(odx_link_init(&lnk, &cfg) == ODX_OK);

    int32_t vi32 = 50;
    uint32_t vu32 = 50U;
    uint64_t vu64 = 50ULL;
    float vf32 = 50.0f;
    int64_t vi64 = 50;
    double vf64 = 50.0;
    TEST_ASSERT(odx_link_param_bind_i32(&lnk, 1U, "i32", &vi32, 10, 100, ODX_ACCESS_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_u32(&lnk, 2U, "u32", &vu32, 10U, 100U, ODX_ACCESS_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_u64(&lnk, 3U, "u64", &vu64, 10ULL, 100ULL, ODX_ACCESS_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_f32(&lnk, 4U, "f32", &vf32, 10.0f, 100.0f, ODX_ACCESS_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_i64(&lnk, 5U, "i64", &vi64, 10, 100, ODX_ACCESS_RW) == ODX_OK);
    TEST_ASSERT(odx_link_param_bind_f64(&lnk, 6U, "f64", &vf64, 10.0, 100.0, ODX_ACCESS_RW) == ODX_OK);

    pm_err_nv_t nv;
    memset(&nv, 0, sizeof(nv));
    odx_persist_nv_io_t nvio = {pm_er_read, pm_er_write, NULL};
    uint8_t scratch[512];
    odx_persist_cfg_t pcfg = {&nvio, &nv, scratch, sizeof(scratch), 64U};
    odx_persist_t ps;
    TEST_ASSERT(odx_persist_init(&ps, &pcfg) == ODX_OK);
    TEST_ASSERT(odx_persist_save(&ps, &lnk) != ODX_OK);

    pcfg.slot_cap = 512U;
    TEST_ASSERT(odx_persist_init(&ps, &pcfg) == ODX_OK);
    vi32 = 1;
    TEST_ASSERT(odx_persist_save(&ps, &lnk) == ODX_ERR_OUT_OF_RANGE);
    vi32 = 50;
    vu32 = 1U;
    TEST_ASSERT(odx_persist_save(&ps, &lnk) == ODX_ERR_OUT_OF_RANGE);
    vu32 = 50U;
    vu64 = 1ULL;
    TEST_ASSERT(odx_persist_save(&ps, &lnk) == ODX_ERR_OUT_OF_RANGE);
    vu64 = 50ULL;
    vf32 = 1.0f;
    TEST_ASSERT(odx_persist_save(&ps, &lnk) == ODX_ERR_OUT_OF_RANGE);
    vf32 = 50.0f;

    TEST_ASSERT(odx_persist_save(&ps, &lnk) == ODX_OK);
    nv.stale_read = true;
    TEST_ASSERT(odx_persist_save(&ps, &lnk) != ODX_OK);
    nv.stale_read = false;

    for (int dir = 0; dir < 2; ++dir) {
        size_t pay_len = (size_t)odx_le_read_u16(&nv.slots[0][20]);
        uint8_t *rec = &nv.slots[0][ODX_PERSIST_HDR_SIZE];
        size_t off = 0U;
        while (off < pay_len) {
            uint8_t vt = rec[off + 2U];
            if (vt == ODX_VAL_I32) odx_le_write_i32(&rec[off + 4U], dir ? 200 : 1);
            if (vt == ODX_VAL_U32) odx_le_write_u32(&rec[off + 4U], dir ? 200U : 1U);
            if (vt == ODX_VAL_U64) odx_le_write_u64(&rec[off + 4U], dir ? 200ULL : 1ULL);
            if (vt == ODX_VAL_F32) {
                float fv = dir ? 200.0f : 1.0f;
                uint32_t bits = 0U;
                memcpy(&bits, &fv, 4U);
                odx_le_write_u32(&rec[off + 4U], bits);
            }
            off += (size_t)(4U + rec[off + 3U]);
        }
        uint32_t crc = odx_crc32c(&nv.slots[0][0], ODX_PERSIST_HDR_SIZE + pay_len);
        odx_le_write_u32(&nv.slots[0][ODX_PERSIST_HDR_SIZE + pay_len], crc);
        odx_persist_report_t rep;
        TEST_ASSERT(odx_persist_load(&ps, &lnk, &rep) == ODX_OK);
        TEST_ASSERT(rep.skipped_count >= 4U);
    }
}

static void test_rs485_and_arq_matrix(void) {
    odx_rs485_hw_t hw = {r4_de, r4_dma, r4_tick, NULL};
    uint8_t txq[256], rxr[512];
    odx_rs485_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.mode = ODX_RS485_MODE_RS485_SLAVE;
    cfg.local_node_id = 5U;
    cfg.max_frame_size = 128U;
    cfg.hw = &hw;
    cfg.tx_queue_buf = txq;
    cfg.tx_queue_cap = 160U;
    cfg.rx_raw_buf = rxr;
    cfg.rx_raw_cap = sizeof(rxr);
    cfg.max_grant_bytes = 90U;
    odx_rs485_t p;
    TEST_ASSERT(odx_rs485_init(&p, &cfg) == ODX_OK);

    uint8_t f1[64], f2[64], fc[96], pay[40];
    memset(pay, 0x33, sizeof(pay));
    uint16_t l1 = 0U, l2 = 0U, lc = 0U, gl = 0U;
    pmx_build_frame(f1, sizeof(f1), &l1, ODX_MSG_TELEMETRY_BATCH, 5U, 1U, ODX_FLAG_NONE, 0U, pay, 10U);
    pmx_build_frame(f2, sizeof(f2), &l2, ODX_MSG_TELEMETRY_BATCH, 5U, 2U, ODX_FLAG_NONE, 0U, pay, 10U);
    pmx_build_frame(fc, sizeof(fc), &lc, ODX_MSG_ACK, 5U, 3U, ODX_FLAG_NONE, 0U, pay, 40U);
    TEST_ASSERT(odx_rs485_enqueue_frame(&p, f1, l1, ODX_RS485_PRIO_TELEMETRY) == ODX_OK);
    TEST_ASSERT(odx_rs485_enqueue_frame(&p, f2, l2, ODX_RS485_PRIO_TELEMETRY) == ODX_OK);
    TEST_ASSERT(odx_rs485_enqueue_frame(&p, fc, lc, ODX_RS485_PRIO_CONTROL) == ODX_OK);

    uint8_t grant[64];
    pmx_build_frame(grant, sizeof(grant), &gl, ODX_MSG_CMD_EXEC, 0U, 1U, ODX_FLAG_ADDRESSED, 5U, pay, 2U);
    TEST_ASSERT(odx_rs485_feed_rx(&p, grant, gl) == ODX_OK);
    TEST_ASSERT(odx_rs485_poll(&p, 10U) == ODX_OK);
    pmx_build_frame(grant, sizeof(grant), &gl, ODX_MSG_CMD_EXEC, 1U, 2U, ODX_FLAG_ADDRESSED, 0xFFFFU, pay, 2U);
    TEST_ASSERT(odx_rs485_feed_rx(&p, grant, gl) == ODX_OK);
    TEST_ASSERT(odx_rs485_poll(&p, 11U) == ODX_OK);

    static uint8_t txs[256], rxs[256], rrx[512], rtx[512];
    odx_pipe_io_t pio = {pm_arq_send, NULL, NULL};
    odx_arq_cfg_t acfg;
    odx_arq_cfg_init(&acfg);
    acfg.raw_io = &pio;
    acfg.on_deliver_bytes = pm_arq_deliver;
    acfg.window_size = 4U;
    acfg.slot_mtu = 32U;
    acfg.tx_slots_buf = txs;
    acfg.tx_slots_cap = sizeof(txs);
    acfg.rx_slots_buf = rxs;
    acfg.rx_slots_cap = sizeof(rxs);
    acfg.raw_rx_buf = rrx;
    acfg.raw_rx_cap = sizeof(rrx);
    acfg.raw_tx_buf = rtx;
    acfg.raw_tx_cap = sizeof(rtx);
    acfg.epoch_id = 0x1111U;
    odx_arq_t arq;
    TEST_ASSERT(odx_arq_init(&arq, &acfg) == ODX_OK);
    uint8_t d4[4] = {1U, 2U, 3U, 4U};
    for (int i = 0; i < 3; ++i)
        TEST_ASSERT(odx_arq_write(&arq, d4, 4U) == 4);
    TEST_ASSERT(odx_arq_poll(&arq, 10U) == ODX_OK);
    uint8_t apkt[32];
    odx_le_write_u16(&apkt[0], ODX_ARQ_MAGIC);
    apkt[2] = (uint8_t)(ODX_ARQ_PKT_ACK | ODX_ARQ_FLAG_ACK_VALID);
    apkt[3] = 0U;
    apkt[4] = 0U;
    apkt[5] = 0x02U;
    odx_le_write_u16(&apkt[6], 0x2222U);
    odx_le_write_u16(&apkt[8], 0U);
    apkt[10] = (uint8_t)((0x1111U & 0xFFU) ^ (0x1111U >> 8));
    apkt[11] = (uint8_t)odx_crc_compute(ODX_CRC8_FAST, apkt, 11U);
    arq.tx_slots[1].retransmitted = true;
    (void)odx_arq_feed_raw(&arq, apkt, ODX_ARQ_HDR_SIZE);
    (void)odx_arq_feed_raw(&arq, apkt, ODX_ARQ_HDR_SIZE);
    apkt[4] = 3U;
    apkt[5] = 0U;
    apkt[11] = (uint8_t)odx_crc_compute(ODX_CRC8_FAST, apkt, 11U);
    (void)odx_arq_feed_raw(&arq, apkt, ODX_ARQ_HDR_SIZE);
}

static void test_opts_lookup_and_xfer_txn_busy(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    static uint8_t prx[512], ptx[512];
    static odx_link_entry_t ents[4];
    static odx_link_rx_sample_t rxc[2];
    odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, 1U, 1U);
    cfg.pipe_io = &bus.pipe_io_a;
    cfg.pipe_io_ctx = &bus.ctx_a;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_max_frame = 128U;
    cfg.entries = ents;
    cfg.entries_cap = 4U;
    cfg.rx_cache = rxc;
    cfg.rx_cache_cap = 2U;
    odx_link_t lnk;
    TEST_ASSERT(odx_link_init(&lnk, &cfg) == ODX_OK);

    uint32_t v = 1U;
    TEST_ASSERT(odx_link_param_flat(&lnk, "ro_p", ODX_VAL_U32, &v, 4U, ODX_MODE_READ_ONLY) == ODX_OK);
    odx_stream_opts_t so = {0};
    so.deadband = 1.0;
    so.unit_code = ODX_UNIT_VOLT;
    so.bound_size = 4U;
    TEST_ASSERT(odx_link_stream_add(&lnk, "tx_s", ODX_VAL_U32, &v, &so) == ODX_OK);
    TEST_ASSERT(odx_link_stream_rx_add(&lnk, "rx_a_long_name_for_fnv_1", ODX_VAL_U32, &v, 0U) == ODX_OK);
    TEST_ASSERT(odx_link_stream_rx_add(&lnk, "rx_b_long_name_for_fnv_2", ODX_VAL_U32, &v, 0U) == ODX_OK);
    TEST_ASSERT(odx_link_stream_add(&lnk, "full_s", ODX_VAL_U32, &v, &so) == ODX_ERR_BUFFER_TOO_SMALL);

    rxc[0].id = odx_link_name_id("rx_b_long_name_for_fnv_2");
    rxc[0].valid = true;
    rxc[0].tick_ms = 5U;
    rxc[0].value.type = ODX_VAL_U32;
    rxc[0].value.v.u32 = 99U;
    lnk.rx_cache_count = 1U;
    odx_link_val_t lv;
    TEST_ASSERT(odx_link_stream_last_name(&lnk, "rx_b_long_name_for_fnv_2", &lv, NULL) == ODX_OK);
    TEST_ASSERT(odx_link_stream_last_name(&lnk, "tx_s", &lv, NULL) == ODX_ERR_SCHEMA_UNKNOWN);

    TEST_ASSERT(odx_link_cmd_send(&lnk, 100U, 0, true, 50U, NULL, NULL) == ODX_OK);
    TEST_ASSERT(odx_link_param_set_name_sbo(&lnk, "ro_p", &lv, -1, 0U, NULL, NULL) == ODX_ERR_TX_BUSY);
    lnk.tx_xfer.active = true;
    lnk.tx_xfer.wait_start_ack = false;
    lnk.tx_xfer.sent_ms = 0U;
    lnk.tx_xfer.timeout_ms = 500U;
    odx_link_xfer_poll(&lnk, 10U);
    TEST_ASSERT(odx_link_param_set_name(NULL, "ro_p", &lv, false, 0U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_param_get_name(NULL, "ro_p", 0U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_cmd_send_name(NULL, "c", 0, false, 0U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_cmd_send_name_sbo(NULL, "c", 0, -1, 0U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_stream_push_name(NULL, "tx_s", &lv, 0U, ODX_QOS_BEST_EFFORT) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_stream_last_name(NULL, "tx_s", &lv, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_param_set_name_sbo(&lnk, NULL, &lv, 0, 0U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_param_get_name(&lnk, NULL, 0U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_cmd_send_name_sbo(&lnk, NULL, 0, 0, 0U, NULL, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_stream_last_name(&lnk, NULL, &lv, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_param_flat(NULL, "p", ODX_VAL_U32, &v, 4U, ODX_MODE_READ_WRITE) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_stream_flat(NULL, "s", ODX_VAL_U32, &v, 4U, 10U, ODX_MODE_FAST) == ODX_ERR_INVALID_ARG);
}

static odx_status_t pmx_cmd_noop(void *c, int64_t a) {
    (void)c;
    (void)a;
    return ODX_OK;
}

static void pmx_en_done(void *c, odx_status_t st, uint16_t eid, const char *tn, size_t cnt, uint8_t tr) {
    (void)c;
    (void)st;
    (void)eid;
    (void)tn;
    (void)cnt;
    (void)tr;
}

static void test_enum_client_ctrl_wait_and_opts_branches(void) {
    odx_mock_bus_t bus;
    odx_mock_bus_init(&bus, false);
    static uint8_t prx[512], ptx[512];
    static odx_link_entry_t ents[8];
    odx_link_cfg_t cfg;
    odx_link_cfg_init(&cfg, 1U, 1U);
    cfg.pipe_io = &bus.pipe_io_a;
    cfg.pipe_io_ctx = &bus.ctx_a;
    cfg.pipe_rx_buf = prx;
    cfg.pipe_rx_buf_cap = sizeof(prx);
    cfg.pipe_tx_buf = ptx;
    cfg.pipe_tx_buf_cap = sizeof(ptx);
    cfg.pipe_max_frame = 128U;
    cfg.entries = ents;
    cfg.entries_cap = 8U;
    odx_link_t lnk;
    TEST_ASSERT(odx_link_init(&lnk, &cfg) == ODX_OK);

    /* opts.c: double_confirm, heartbeat_ms>0, si_prefix!=0, ODX_MODE_DOUBLE_CONFIRM, push NULL/empty */
    uint32_t v = 1U;
    odx_cmd_opts_t co = {0};
    co.double_confirm = true;
    TEST_ASSERT(odx_link_cmd_add(&lnk, "c_dc", pmx_cmd_noop, NULL, &co) == ODX_OK);
    TEST_ASSERT(odx_cmd(&lnk, "c_f", pmx_cmd_noop, NULL, ODX_MODE_DOUBLE_CONFIRM) == ODX_OK);
    odx_param_opts_t po = {0};
    po.si_prefix = 3;
    TEST_ASSERT(odx_link_param_add(&lnk, "p_si", ODX_VAL_U32, &v, &po) == ODX_ERR_INVALID_ARG);
    odx_stream_opts_t so = {0};
    so.period_ms = 20U;
    so.heartbeat_ms = 50U;
    TEST_ASSERT(odx_link_stream_add(&lnk, "s_hb", ODX_VAL_U32, &v, &so) == ODX_OK);
    so.qos = ODX_QOS_RELIABLE;
    TEST_ASSERT(odx_link_stream_add(&lnk, "s_rel", ODX_VAL_U32, &v, &so) == ODX_OK);
    so.si_prefix = 3;
    TEST_ASSERT(odx_link_stream_add(&lnk, "s_si", ODX_VAL_U32, &v, &so) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_stream_push_name(&lnk, "s_hb", NULL, 0U, ODX_QOS_BEST_EFFORT) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_stream_push_name(&lnk, "", &ents[0].storage, 0U, ODX_QOS_BEST_EFFORT) == ODX_ERR_INVALID_ARG);

    /* ctrl.c: next_wait across unified !has_dgram_tx, pending_events, rel_slots_full, tx_count > 0 */
    lnk.pending_events[0].active = true;
    lnk.pending_events[0].kind = 1U;
    lnk.pending_events[0].entry_id = ents[3].id;
    lnk.pending_events[0].sent_ms = 10U;
    lnk.pending_events[0].timeout_ms = 50U;
    lnk.pending_events[1].active = true;
    lnk.pending_events[1].sent_ms = 10U;
    lnk.pending_events[1].timeout_ms = 20U;
    (void)odx_link_next_wait(&lnk, 15U);
    lnk.pending_events[1].timeout_ms = 0U;
    (void)odx_link_next_wait(&lnk, 15U);

    /* client.c: enum_get_async guards & enum CBOR decode errors + bad schema_or_cmd */
    TEST_ASSERT(odx_link_enum_get_async(NULL, 1U, 0U, NULL, pmx_en_done, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_enum_get_async(&lnk, 0U, 0U, NULL, pmx_en_done, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_enum_get_async(&lnk, 300U, 0U, NULL, pmx_en_done, NULL) == ODX_ERR_INVALID_ARG);
    TEST_ASSERT(odx_link_enum_get_async(&lnk, 1U, 0U, NULL, pmx_en_done, NULL) == ODX_OK);
    odx_hdr_t h = {0};
    h.msg_type = ODX_MSG_SCHEMA_RESP;
    h.flags = ODX_FLAG_IS_RESPONSE;
    h.seq_or_req_id = lnk.pending_schema_req_id;
    h.schema_or_cmd = 1U;
    odx_link_on_schema_resp(&lnk, &h, NULL, 0U);
    lnk.session.pending_req.active = false;
    TEST_ASSERT(odx_link_enum_get_async(&lnk, 1U, 0U, NULL, pmx_en_done, NULL) == ODX_OK);
    h.seq_or_req_id = lnk.pending_schema_req_id;
    h.schema_or_cmd = (uint16_t)(ODX_LINK_SYS_ENUM_BASE + 1U);
    uint8_t eb[32];
    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, eb, sizeof(eb));
    (void)odx_cbor_enc_map(&enc, 2U);
    (void)odx_cbor_enc_cstr(&enc, "name");
    (void)odx_cbor_enc_cstr(&enc, "E");
    (void)odx_cbor_enc_cstr(&enc, "items");
    (void)odx_cbor_enc_array(&enc, 3U);
    (void)odx_cbor_enc_int(&enc, 1);
    (void)odx_cbor_enc_cstr(&enc, "A");
    (void)odx_cbor_enc_int(&enc, 2);
    odx_link_on_schema_resp(&lnk, &h, eb, (uint16_t)odx_cbor_enc_size(&enc));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_persist_bounds_and_nv_errors);
    RUN_TEST(test_rs485_and_arq_matrix);
    RUN_TEST(test_opts_lookup_and_xfer_txn_busy);
    RUN_TEST(test_enum_client_ctrl_wait_and_opts_branches);
    return UNITY_END();
}
