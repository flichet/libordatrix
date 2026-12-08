/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_amp_shm.h"
#include "ordatrix/odx_crc.h"
#include "unity.h"

#include <stdalign.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

typedef struct {
    uint32_t cleans;
    uint32_t invalidates;
    uint32_t notifies;
    uint32_t crc_calls;
    uint32_t bad_align;
    uint32_t tick_ms;
} shm_hook_obs_t;

static void on_cache_clean(void *ctx, const void *addr, uint32_t len) {
    shm_hook_obs_t *o = (shm_hook_obs_t *)ctx;
    o->cleans++;
    if (((uintptr_t)addr & 63U) != 0U || (len == 0U) || ((len & 63U) != 0U)) { o->bad_align++; }
}

static void on_cache_inv(void *ctx, void *addr, uint32_t len) {
    shm_hook_obs_t *o = (shm_hook_obs_t *)ctx;
    o->invalidates++;
    if (((uintptr_t)addr & 63U) != 0U || (len == 0U) || ((len & 63U) != 0U)) { o->bad_align++; }
}

static void on_notify_peer(void *ctx) { ((shm_hook_obs_t *)ctx)->notifies++; }

static uint32_t on_get_tick(void *ctx) { return ((const shm_hook_obs_t *)ctx)->tick_ms; }

static uint32_t custom_nibble_crc(odx_crc_profile_t profile, const void *data, size_t len) {
    if (profile == ODX_CRC32C) { return odx_crc32c_nibble(data, len); }
    return odx_crc_compute(profile, data, len);
}

static void test_amp_shm_layout_and_guards(void) {
    TEST_ASSERT_EQUAL_UINT(192U, sizeof(odx_amp_shm_ring_hdr_t));
    TEST_ASSERT_EQUAL_UINT(0U, offsetof(odx_amp_shm_ring_hdr_t, magic));
    TEST_ASSERT_EQUAL_UINT(64U, offsetof(odx_amp_shm_ring_hdr_t, write_idx));
    TEST_ASSERT_EQUAL_UINT(128U, offsetof(odx_amp_shm_ring_hdr_t, read_idx));
    TEST_ASSERT_EQUAL_UINT(640U, ODX_AMP_SHM_MIN_BYTES);

    alignas(64) uint8_t shm[2048];
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_amp_shm_format(NULL, sizeof(shm)));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_amp_shm_format(shm + 1U, 1024U));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_amp_shm_format(shm, 512U));

    odx_amp_shm_ep_t ep;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_amp_shm_attach(NULL, shm, sizeof(shm), ODX_AMP_ROLE_CORE0, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_amp_shm_attach(&ep, shm + 1U, 1024U, ODX_AMP_ROLE_CORE0, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_amp_shm_attach(&ep, shm, sizeof(shm), 9U, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BUFFER_TOO_SMALL, odx_amp_shm_attach(&ep, shm, 512U, ODX_AMP_ROLE_CORE0, NULL));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_format(shm, sizeof(shm)));
    odx_amp_shm_ring_hdr_t *r0 = (odx_amp_shm_ring_hdr_t *)(void *)shm;
    odx_amp_shm_ring_hdr_t *r1 = (odx_amp_shm_ring_hdr_t *)(void *)(shm + 1024U);

    r0->magic = 0x11111111U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_MAGIC, odx_amp_shm_attach(&ep, shm, sizeof(shm), ODX_AMP_ROLE_CORE0, NULL));
    r0->magic = ODX_AMP_SHM_MAGIC;
    r1->version = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_VERSION, odx_amp_shm_attach(&ep, shm, sizeof(shm), ODX_AMP_ROLE_CORE0, NULL));
    r1->version = ODX_AMP_SHM_VERSION;
    r0->capacity = 64U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_BAD_LENGTH, odx_amp_shm_attach(&ep, shm, sizeof(shm), ODX_AMP_ROLE_CORE0, NULL));

    /* Corrupt index detection on read/write */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_format(shm, sizeof(shm)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_attach(&ep, shm, sizeof(shm), ODX_AMP_ROLE_CORE0, NULL));
    r0->write_idx = 99999U;
    uint8_t b = 1U;
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_IO, odx_amp_shm_write(&ep, &b, 1U));
    r0->write_idx = 0U;
    r1->read_idx = 99999U;
    size_t got = 99U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_amp_shm_read(&ep, &b, 1U, &got));
    TEST_ASSERT_EQUAL_UINT(0U, got);
}

static void test_amp_shm_hooks_wraparound_and_backpressure(void) {
    alignas(64) uint8_t shm[ODX_AMP_SHM_MIN_BYTES]; /* Two 320B rings -> capacity 128B each */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_format(shm, sizeof(shm)));

    shm_hook_obs_t obs0 = {0U, 0U, 0U, 0U, 0U, 55U};
    shm_hook_obs_t obs1 = {0U, 0U, 0U, 0U, 0U, 55U};
    odx_amp_shm_ops_t ops0 = {on_cache_clean, on_cache_inv, on_notify_peer, on_get_tick, custom_nibble_crc, &obs0};
    odx_amp_shm_ops_t ops1 = {on_cache_clean, on_cache_inv, on_notify_peer, on_get_tick, custom_nibble_crc, &obs1};

    odx_amp_shm_ep_t ep0, ep1;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_attach(&ep0, shm, sizeof(shm), ODX_AMP_ROLE_CORE0, &ops0));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_attach(&ep1, shm, sizeof(shm), ODX_AMP_ROLE_CORE1, &ops1));

    const odx_pipe_io_t *def_io = odx_amp_shm_pipe_io();
    TEST_ASSERT_NOT_NULL(def_io);
    TEST_ASSERT_EQUAL_UINT32(55U, def_io->get_tick_ms(&ep0));
    odx_pipe_io_t mk = odx_amp_shm_make_pipe_io(&ep0);
    TEST_ASSERT_EQUAL_PTR(custom_nibble_crc, mk.crc);

    /* Fill up to 100 bytes then force partial write & tx_drops when capacity-1 (127B) reached */
    uint8_t msg[100];
    for (size_t i = 0U; i < sizeof(msg); ++i) {
        msg[i] = (uint8_t)(i + 1U);
    }
    TEST_ASSERT_EQUAL_INT32(100, odx_amp_shm_write(&ep0, msg, (uint16_t)sizeof(msg)));
    uint8_t tail50[50];
    memset(tail50, 0xAB, sizeof(tail50));
    TEST_ASSERT_EQUAL_INT32(27, odx_amp_shm_write(&ep0, tail50, (uint16_t)sizeof(tail50)));
    TEST_ASSERT_EQUAL_INT32(0, odx_amp_shm_write(&ep0, tail50, 1U));
    TEST_ASSERT_EQUAL_UINT32(1U, ep0.tx_ring->tx_drops);

    /* Drain 80 bytes on Core 1 -> frees space, next 70B write wraps end of 128B ring */
    uint8_t out[128];
    size_t got = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_read(&ep1, out, 80U, &got));
    TEST_ASSERT_EQUAL_UINT(80U, got);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(msg, out, 80U);

    uint8_t wrap_in[70];
    for (size_t i = 0U; i < sizeof(wrap_in); ++i) {
        wrap_in[i] = (uint8_t)(0x40U + i);
    }
    TEST_ASSERT_EQUAL_INT32(70, odx_amp_shm_write(&ep0, wrap_in, (uint16_t)sizeof(wrap_in)));

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_read(&ep1, out, sizeof(out), &got));
    TEST_ASSERT_EQUAL_UINT(117U, got);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(msg + 80U, out, 20U);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(tail50, out + 20U, 27U);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(wrap_in, out + 47U, 70U);

    TEST_ASSERT_EQUAL_UINT32(0U, obs0.bad_align);
    TEST_ASSERT_EQUAL_UINT32(0U, obs1.bad_align);
    TEST_ASSERT_TRUE(obs0.cleans > 0U);
    TEST_ASSERT_TRUE(obs0.notifies > 0U);
    TEST_ASSERT_TRUE(obs1.invalidates > 0U);
}

typedef struct {
    bool got_log;
    char text[64];
    bool param_done;
    odx_status_t param_st;
} shm_link_obs_t;

static void on_shm_log(void *ctx, odx_log_level_t lvl, uint32_t tick, const char *text) {
    (void)lvl;
    (void)tick;
    shm_link_obs_t *o = (shm_link_obs_t *)ctx;
    o->got_log = true;
    if (text != NULL) {
        size_t n = strlen(text);
        if (n < sizeof(o->text)) { memcpy(o->text, text, n + 1U); }
    }
}

static void on_shm_param_done(void *ctx, const odx_cmd_result_t *res) {
    shm_link_obs_t *o = (shm_link_obs_t *)ctx;
    o->param_done = true;
    o->param_st = res->status;
}

static void test_amp_shm_link_step_e2e(void) {
    alignas(64) static uint8_t shm[4096];
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_format(shm, sizeof(shm)));

    odx_amp_shm_ep_t ep0, ep1;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_attach(&ep0, shm, sizeof(shm), ODX_AMP_ROLE_CORE0, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_attach(&ep1, shm, sizeof(shm), ODX_AMP_ROLE_CORE1, NULL));

    static uint8_t d0[256], rx0[1024], tx0[1024], rx1[1024], tx1[1024];
    odx_link_entry_t ent0[4];
    shm_link_obs_t obs = {false, "", false, ODX_OK};
    odx_link_callbacks_t cbs1;
    memset(&cbs1, 0, sizeof(cbs1));
    cbs1.on_log = on_shm_log;

    const odx_pipe_io_t pio = odx_amp_shm_make_pipe_io(&ep0);
    odx_link_cfg_t c0, c1;
    odx_link_cfg_init(&c0, 1U, 0x1111U);
    c0.pipe_io = &pio;
    c0.pipe_io_ctx = &ep0;
    c0.dgram_tx_buf = d0;
    c0.dgram_tx_buf_cap = (uint16_t)sizeof(d0);
    c0.pipe_rx_buf = rx0;
    c0.pipe_rx_buf_cap = sizeof(rx0);
    c0.pipe_tx_buf = tx0;
    c0.pipe_tx_buf_cap = sizeof(tx0);
    c0.pipe_max_frame = 256U;
    c0.entries = ent0;
    c0.entries_cap = 4U;

    odx_link_cfg_init(&c1, 2U, 0x2222U);
    c1.pipe_io = &pio;
    c1.pipe_io_ctx = &ep1;
    c1.pipe_rx_buf = rx1;
    c1.pipe_rx_buf_cap = sizeof(rx1);
    c1.pipe_tx_buf = tx1;
    c1.pipe_tx_buf_cap = sizeof(tx1);
    c1.pipe_max_frame = 256U;
    c1.callbacks = &cbs1;
    c1.app_ctx = &obs;
    c1.expected_node_id = 1U;

    odx_link_t l0, l1;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l0, &c0));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l1, &c1));

    float duty = 10.0F;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&l0, 1U, "duty", &duty, 0.0F, 100.0F, ODX_ACCESS_RW_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_f32(&l1, 1U, 55.5F, true, 500U, on_shm_param_done, &obs));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_log(&l0, ODX_LOG_INFO, "amp ready"));

    for (uint32_t i = 0U; i < 10U; ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_step(&ep0, &l0, i * 2U));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_step(&ep1, &l1, i * 2U));
    }
    TEST_ASSERT_TRUE(obs.param_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, obs.param_st);
    TEST_ASSERT_FLOAT_WITHIN(1e-3F, 55.5F, duty);
    TEST_ASSERT_TRUE(obs.got_log);
    TEST_ASSERT_EQUAL_STRING("amp ready", obs.text);

    TEST_ASSERT_EQUAL_INT32(ODX_ERR_INVALID_ARG, odx_amp_shm_step(NULL, &l0, 0U));
    odx_amp_shm_detach(&ep0);
    odx_amp_shm_detach(&ep1);
}

typedef struct {
    uint8_t *cpu_view;
    uint8_t *sram;
    size_t size;
    uint32_t cleans;
    uint32_t invs;
    uint32_t bad_align;
} wb_cache_sim_t;

static void wb_cache_clean(void *ctx, const void *addr, uint32_t len) {
    wb_cache_sim_t *s = (wb_cache_sim_t *)ctx;
    s->cleans++;
    uintptr_t p = (uintptr_t)addr;
    uintptr_t base = (uintptr_t)s->cpu_view;
    if (((p & 63U) != 0U) || ((len & 63U) != 0U) || (p < base) || ((size_t)(p - base) + (size_t)len > s->size)) {
        s->bad_align++;
        return;
    }
    size_t off = (size_t)(p - base);
    memcpy(s->sram + off, s->cpu_view + off, (size_t)len);
}

static void wb_cache_inv(void *ctx, void *addr, uint32_t len) {
    wb_cache_sim_t *s = (wb_cache_sim_t *)ctx;
    s->invs++;
    uintptr_t p = (uintptr_t)addr;
    uintptr_t base = (uintptr_t)s->cpu_view;
    if (((p & 63U) != 0U) || ((len & 63U) != 0U) || (p < base) || ((size_t)(p - base) + (size_t)len > s->size)) {
        s->bad_align++;
        return;
    }
    size_t off = (size_t)(p - base);
    memcpy(s->cpu_view + off, s->sram + off, (size_t)len);
}

static void test_amp_shm_noncoherent_wb_cache_format_ex(void) {
    alignas(64) uint8_t sram[1024];
    alignas(64) uint8_t cpu0_view[1024];
    alignas(64) uint8_t cpu1_view[1024];
    memset(sram, 0xA5, sizeof(sram));
    memset(cpu0_view, 0x5A, sizeof(cpu0_view));
    memset(cpu1_view, 0xCC, sizeof(cpu1_view));

    wb_cache_sim_t sim0 = {cpu0_view, sram, sizeof(sram), 0U, 0U, 0U};
    wb_cache_sim_t sim1 = {cpu1_view, sram, sizeof(sram), 0U, 0U, 0U};
    odx_amp_shm_ops_t ops0 = {wb_cache_clean, wb_cache_inv, NULL, NULL, NULL, &sim0};
    odx_amp_shm_ops_t ops1 = {wb_cache_clean, wb_cache_inv, NULL, NULL, NULL, &sim1};

    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_format_ex(cpu0_view, sizeof(cpu0_view), &ops0));
    TEST_ASSERT_TRUE(sim0.cleans >= 2U);

    odx_amp_shm_ep_t ep0, ep1;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_attach(&ep0, cpu0_view, sizeof(cpu0_view), ODX_AMP_ROLE_CORE0, &ops0));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_attach(&ep1, cpu1_view, sizeof(cpu1_view), ODX_AMP_ROLE_CORE1, &ops1));

    uint8_t msg[240];
    for (size_t i = 0U; i < sizeof(msg); ++i) {
        msg[i] = (uint8_t)(i ^ 0x55U);
    }
    TEST_ASSERT_EQUAL_INT32(240, odx_amp_shm_write(&ep0, msg, (uint16_t)sizeof(msg)));
    uint8_t rx[240];
    size_t got = 0U;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_read(&ep1, rx, sizeof(rx), &got));
    TEST_ASSERT_EQUAL_UINT(240U, got);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(msg, rx, sizeof(msg));

    /* Reverse Core1 -> Core0 across wrap boundary */
    TEST_ASSERT_EQUAL_INT32(240, odx_amp_shm_write(&ep1, msg, (uint16_t)sizeof(msg)));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_read(&ep0, rx, sizeof(rx), &got));
    TEST_ASSERT_EQUAL_UINT(240U, got);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(msg, rx, sizeof(msg));
    TEST_ASSERT_EQUAL_UINT32(0U, sim0.bad_align);
    TEST_ASSERT_EQUAL_UINT32(0U, sim1.bad_align);
}

static odx_status_t on_s5_cmd_cb(void *ctx, int64_t arg) {
    *(int64_t *)ctx = arg;
    return ODX_OK;
}

static void test_amp_shm_step_large_uptime_clock_and_capacity_tamper(void) {
    alignas(64) static uint8_t shm[4096];
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_format(shm, sizeof(shm)));

    odx_amp_shm_ep_t ep0, ep1;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_attach(&ep0, shm, sizeof(shm), ODX_AMP_ROLE_CORE0, NULL));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_attach(&ep1, shm, sizeof(shm), ODX_AMP_ROLE_CORE1, NULL));

    static uint8_t d0[256], rx0[1024], tx0[1024], rx1[1024], tx1[1024];
    odx_link_entry_t ent0[4];
    shm_link_obs_t obs = {false, "", false, ODX_OK};
    const odx_pipe_io_t *static_pio = odx_amp_shm_pipe_io();
    const odx_pipe_io_t make_pio = odx_amp_shm_make_pipe_io(&ep0);
    TEST_ASSERT_NULL(make_pio.get_tick_ms);

    odx_link_cfg_t c0, c1;
    odx_link_cfg_init(&c0, 1U, 0x3111U);
    c0.pipe_io = &make_pio;
    c0.pipe_io_ctx = &ep0;
    c0.dgram_tx_buf = d0;
    c0.dgram_tx_buf_cap = (uint16_t)sizeof(d0);
    c0.pipe_rx_buf = rx0;
    c0.pipe_rx_buf_cap = sizeof(rx0);
    c0.pipe_tx_buf = tx0;
    c0.pipe_tx_buf_cap = sizeof(tx0);
    c0.pipe_max_frame = 256U;
    c0.entries = ent0;
    c0.entries_cap = 4U;

    odx_link_cfg_init(&c1, 2U, 0x3222U);
    c1.pipe_io = static_pio;
    c1.pipe_io_ctx = &ep1;
    c1.pipe_rx_buf = rx1;
    c1.pipe_rx_buf_cap = sizeof(rx1);
    c1.pipe_tx_buf = tx1;
    c1.pipe_tx_buf_cap = sizeof(tx1);
    c1.pipe_max_frame = 256U;
    c1.expected_node_id = 1U;

    odx_link_t l0, l1;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l0, &c0));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_init(&l1, &c1));

    float duty = 5.0F;
    int64_t cmd_arg = 0;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_bind_f32(&l0, 1U, "duty", &duty, 0.0F, 100.0F, ODX_ACCESS_RW_SBO));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_bind(&l0, 2U, "set", on_s5_cmd_cb, &cmd_arg, ODX_ACCESS_RW_SBO));

    /* Uptime = 50,000ms (> 2000ms SBO TTL) with ops == NULL must NOT expire prematurely */
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_param_set_f32(&l1, 1U, 75.0F, true, 500U, on_shm_param_done, &obs));
    for (uint32_t i = 0U; i < 8U; ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_step(&ep0, &l0, 50000U + i));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_step(&ep1, &l1, 50000U + i));
    }
    TEST_ASSERT_TRUE(obs.param_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, obs.param_st);
    TEST_ASSERT_FLOAT_WITHIN(1e-3F, 75.0F, duty);
    TEST_ASSERT_EQUAL_UINT64(0ULL, l0.session.stats.sbo_expired);

    obs.param_done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_step(&ep0, &l0, 60000U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_step(&ep1, &l1, 60000U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&l1, 2U, 99, true, 500U, on_shm_param_done, &obs));
    for (uint32_t i = 0U; i < 8U; ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_step(&ep0, &l0, 60001U + i));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_step(&ep1, &l1, 60001U + i));
    }
    TEST_ASSERT_TRUE(obs.param_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, obs.param_st);
    TEST_ASSERT_EQUAL_INT64(99, cmd_arg);
    TEST_ASSERT_EQUAL_UINT64(0ULL, l0.session.stats.sbo_expired);

    /* Post-WFI wakeup: l0 stayed at 60008ms while l1 queues SBO at 70000ms (>2s SBO TTL). */
    obs.param_done = false;
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_step(&ep1, &l1, 70000U));
    TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_link_cmd_send(&l1, 2U, 123, true, 500U, on_shm_param_done, &obs));
    for (uint32_t i = 0U; i < 8U; ++i) {
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_step(&ep0, &l0, 70000U + i));
        TEST_ASSERT_EQUAL_INT32(ODX_OK, odx_amp_shm_step(&ep1, &l1, 70001U + i));
    }
    TEST_ASSERT_TRUE(obs.param_done);
    TEST_ASSERT_EQUAL_INT32(ODX_OK, obs.param_st);
    TEST_ASSERT_EQUAL_INT64(123, cmd_arg);
    TEST_ASSERT_EQUAL_UINT64(0ULL, l0.session.stats.sbo_expired);

    /* TOCTOU check: corrupted shared ring->capacity after attach must fail safely with ODX_ERR_IO
     */
    uint8_t tmp[8] = {1U, 2U, 3U, 4U};
    size_t got = 0U;
    ep0.tx_ring->capacity = 0x10000000U;
    TEST_ASSERT_EQUAL_INT32((int32_t)ODX_ERR_IO, odx_amp_shm_write(&ep0, tmp, 4U));
    ep1.rx_ring->capacity = 0x10000000U;
    TEST_ASSERT_EQUAL_INT32(ODX_ERR_IO, odx_amp_shm_read(&ep1, tmp, sizeof(tmp), &got));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_amp_shm_layout_and_guards);
    RUN_TEST(test_amp_shm_hooks_wraparound_and_backpressure);
    RUN_TEST(test_amp_shm_link_step_e2e);
    RUN_TEST(test_amp_shm_noncoherent_wb_cache_format_ex);
    RUN_TEST(test_amp_shm_step_large_uptime_clock_and_capacity_tamper);
    return UNITY_END();
}
