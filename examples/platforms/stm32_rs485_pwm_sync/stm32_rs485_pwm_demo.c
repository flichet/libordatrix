/* SPDX-License-Identifier: Apache-2.0 */
#include <stdio.h>
#include <string.h>

#include "ordatrix/odx_rs485.h"
#include "ordatrix/ordatrix.h"
#include "stm32_pwm_phaselock.h"
#include "stm32_rs485_hal_port.h"

typedef struct {
    char lines[4][96];
    size_t line_count;
} tap_log_t;

typedef struct {
    int32_t relay_en;
    float bus_v;
    odx_link_t *link;
} bus_app_t;

static void on_master_tap(void *ctx, const char *line, size_t len) {
    tap_log_t *log = (tap_log_t *)ctx;
    if (log->line_count < 4U) {
        size_t n = (len < 95U) ? len : 95U;
        memcpy(log->lines[log->line_count], line, n);
        log->lines[log->line_count][n] = '\0';
        log->line_count++;
    }
}

typedef struct {
    odx_link_t *link;
    tap_log_t *tap;
} master_rx_ctx_t;

static void on_rs485_deliver_frame(void *ctx, const uint8_t *frame, uint16_t len, const odx_hdr_t *hdr,
                                   uint16_t dst_node_id) {
    (void)dst_node_id;
    odx_link_t *link = (odx_link_t *)ctx;
    if (link == NULL) { return; }
    (void)hdr;
    (void)odx_link_feed_bytes(link, frame, len);
}

static void on_master_deliver(void *ctx, const uint8_t *frame, uint16_t len, const odx_hdr_t *hdr,
                              uint16_t dst_node_id) {
    (void)hdr;
    (void)dst_node_id;
    master_rx_ctx_t *mc = (master_rx_ctx_t *)ctx;
    (void)odx_link_feed_bytes(mc->link, frame, len);
}

static void on_master_text(void *ctx, const char *line, size_t len) {
    master_rx_ctx_t *mc = (master_rx_ctx_t *)ctx;
    on_master_tap(mc->tap, line, len);
}

typedef struct {
    bool done;
    odx_status_t st;
} cmd_flag_t;

static void on_hello_done(void *ctx, odx_status_t st, const odx_link_hello_info_t *info) {
    (void)info;
    cmd_flag_t *f = (cmd_flag_t *)ctx;
    f->st = st;
    f->done = true;
}

static void on_cmd_done(void *ctx, const odx_cmd_result_t *res) {
    cmd_flag_t *f = (cmd_flag_t *)ctx;
    f->st = res->status;
    f->done = true;
}

static int run_rs485_multidrop_demo(void) {
    uint8_t dma_m[1024], dma_s1[1024], dma_s2[1024];
    odx_stm32_uart_hw_t hw_m, hw_s1, hw_s2;
    odx_stm32_uart_hw_init(&hw_m, dma_m, sizeof(dma_m), 1U << 8U, true);
    odx_stm32_uart_hw_init(&hw_s1, dma_s1, sizeof(dma_s1), 1U << 8U, true);
    odx_stm32_uart_hw_init(&hw_s2, dma_s2, sizeof(dma_s2), 1U << 8U, true);

    hw_m.bus_peers[0] = &hw_s1;
    hw_m.bus_peers[1] = &hw_s2;
    hw_m.peer_count = 2U;
    hw_s1.bus_peers[0] = &hw_m;
    hw_s1.bus_peers[1] = &hw_s2;
    hw_s1.peer_count = 2U;
    hw_s2.bus_peers[0] = &hw_m;
    hw_s2.bus_peers[1] = &hw_s1;
    hw_s2.peer_count = 2U;

    odx_rs485_hw_t vt = odx_stm32_uart_vtable(NULL);
    uint8_t m_txq[2048], m_rxraw[1024], s1_txq[2048], s1_rxraw[1024], s2_txq[2048], s2_rxraw[1024];
    char m_tap[128];
    tap_log_t tap;
    memset(&tap, 0, sizeof(tap));

    odx_link_t link_m, link_s1, link_s2;
    master_rx_ctx_t mctx = {&link_m, &tap};

    odx_rs485_cfg_t cfg_m, cfg_s1, cfg_s2;
    odx_rs485_cfg_init(&cfg_m);
    cfg_m.mode = ODX_RS485_MODE_RS485_MASTER;
    cfg_m.local_node_id = 10U;
    cfg_m.hw = &vt;
    cfg_m.hw_ctx = &hw_m;
    cfg_m.on_frame = on_master_deliver;
    cfg_m.on_text_line = on_master_text;
    cfg_m.app_ctx = &mctx;
    cfg_m.tx_queue_buf = m_txq;
    cfg_m.tx_queue_cap = sizeof(m_txq);
    cfg_m.rx_raw_buf = m_rxraw;
    cfg_m.rx_raw_cap = sizeof(m_rxraw);
    cfg_m.tap_line_buf = m_tap;
    cfg_m.tap_line_cap = sizeof(m_tap);
    cfg_m.echo_suppress = true;

    odx_rs485_cfg_init(&cfg_s1);
    cfg_s1.mode = ODX_RS485_MODE_RS485_SLAVE;
    cfg_s1.local_node_id = 1U;
    cfg_s1.hw = &vt;
    cfg_s1.hw_ctx = &hw_s1;
    cfg_s1.on_frame = on_rs485_deliver_frame;
    cfg_s1.app_ctx = &link_s1;
    cfg_s1.tx_queue_buf = s1_txq;
    cfg_s1.tx_queue_cap = sizeof(s1_txq);
    cfg_s1.rx_raw_buf = s1_rxraw;
    cfg_s1.rx_raw_cap = sizeof(s1_rxraw);
    cfg_s1.echo_suppress = true;

    odx_rs485_cfg_init(&cfg_s2);
    cfg_s2 = cfg_s1;
    cfg_s2.local_node_id = 2U;
    cfg_s2.hw_ctx = &hw_s2;
    cfg_s2.app_ctx = &link_s2;
    cfg_s2.tx_queue_buf = s2_txq;
    cfg_s2.tx_queue_cap = sizeof(s2_txq);
    cfg_s2.rx_raw_buf = s2_rxraw;
    cfg_s2.rx_raw_cap = sizeof(s2_rxraw);

    odx_rs485_t pm, ps1, ps2;
    if ((odx_rs485_init(&pm, &cfg_m) != ODX_OK) || (odx_rs485_init(&ps1, &cfg_s1) != ODX_OK) ||
        (odx_rs485_init(&ps2, &cfg_s2) != ODX_OK)) {
        return 1;
    }

    uint8_t m_prx[1024], m_ptx[1024], s1_prx[1024], s1_ptx[1024], s2_prx[1024], s2_ptx[1024];
    uint8_t m_dtx[ODX_DEFAULT_FRAME_SIZE], s1_dtx[ODX_DEFAULT_FRAME_SIZE], s2_dtx[ODX_DEFAULT_FRAME_SIZE];
    odx_link_entry_t m_ent[8], s1_ent[8], s2_ent[8];
    odx_link_rx_sample_t m_rxc[8], s1_rxc[8], s2_rxc[8];
    odx_link_cfg_t lc;

    odx_link_cfg_init(&lc, 10U, 0x100U);
    lc.pipe_io = odx_rs485_upper_pipe_io();
    lc.pipe_io_ctx = &pm;
    lc.dgram_tx_buf = m_dtx;
    lc.dgram_tx_buf_cap = (uint16_t)sizeof(m_dtx);
    lc.expected_node_id = 1U;
    lc.pipe_rx_buf = m_prx;
    lc.pipe_rx_buf_cap = sizeof(m_prx);
    lc.pipe_tx_buf = m_ptx;
    lc.pipe_tx_buf_cap = sizeof(m_ptx);
    lc.entries = m_ent;
    lc.entries_cap = 8U;
    lc.rx_cache = m_rxc;
    lc.rx_cache_cap = 8U;
    if (odx_link_init(&link_m, &lc) != ODX_OK) { return 2; }

    bus_app_t app1 = {0, 24.5F, &link_s1}, app2 = {0, 48.0F, &link_s2};
    odx_link_cfg_init(&lc, 1U, 0x101U);
    lc.pipe_io = odx_rs485_upper_pipe_io();
    lc.pipe_io_ctx = &ps1;
    lc.dgram_tx_buf = s1_dtx;
    lc.dgram_tx_buf_cap = (uint16_t)sizeof(s1_dtx);
    lc.pipe_rx_buf = s1_prx;
    lc.pipe_rx_buf_cap = sizeof(s1_prx);
    lc.pipe_tx_buf = s1_ptx;
    lc.pipe_tx_buf_cap = sizeof(s1_ptx);
    lc.entries = s1_ent;
    lc.entries_cap = 8U;
    lc.rx_cache = s1_rxc;
    lc.rx_cache_cap = 8U;
    if (odx_link_init(&link_s1, &lc) != ODX_OK) { return 3; }
    (void)odx_link_param_bind_i32(&link_s1, 1U, "relay", &app1.relay_en, 0, 1, (uint8_t)(ODX_RW | ODX_SBO));
    (void)odx_link_stream_bind_f32(&link_s1, 2U, "vbus", &app1.bus_v, 0U);

    odx_link_cfg_init(&lc, 2U, 0x102U);
    lc.pipe_io = odx_rs485_upper_pipe_io();
    lc.pipe_io_ctx = &ps2;
    lc.dgram_tx_buf = s2_dtx;
    lc.dgram_tx_buf_cap = (uint16_t)sizeof(s2_dtx);
    lc.pipe_rx_buf = s2_prx;
    lc.pipe_rx_buf_cap = sizeof(s2_prx);
    lc.pipe_tx_buf = s2_ptx;
    lc.pipe_tx_buf_cap = sizeof(s2_ptx);
    lc.entries = s2_ent;
    lc.entries_cap = 8U;
    lc.rx_cache = s2_rxc;
    lc.rx_cache_cap = 8U;
    if (odx_link_init(&link_s2, &lc) != ODX_OK) { return 4; }
    (void)odx_link_stream_bind_f32(&link_s2, 2U, "vbus", &app2.bus_v, 0U);

    /* Early boot console banner from Slave 1 interleaved on RS-485 bus before Link handshake. */
    const char *boot_msg = "\x1b[32m[BOOT]\x1b[0m STM32G474 drive init\r\n";
    odx_stm32_dma_push_rx_bytes(&hw_m, (const uint8_t *)boot_msg, strlen(boot_msg));
    if ((odx_stm32_uart_rx_idle_isr(&hw_m, &pm) != ODX_OK) || (tap.line_count != 1U) ||
        (strcmp(tap.lines[0], "[BOOT] STM32G474 drive init") != 0)) {
        return 5;
    }

    (void)odx_link_stream_f32(&link_s1, 2U, 24.5F, 10U);
    (void)odx_link_stream_flush(&link_s1);
    (void)odx_link_stream_f32(&link_s2, 2U, 48.0F, 12U);
    (void)odx_link_stream_flush(&link_s2);

    odx_link_select_peer(&link_m, 1U);
    cmd_flag_t hflag = {false, ODX_OK};
    if (odx_link_connect_async(&link_m, 1000U, on_hello_done, &hflag) != ODX_OK) { return 6; }

    uint32_t clk = 100U;
    for (int step = 0; step < 30 && !hflag.done; ++step) {
        clk += 2U;
        hw_m.now_ms = clk;
        hw_s1.now_ms = clk;
        hw_s2.now_ms = clk;
        /* Verify DE stays high during DMA TXE before hardware TC fires. */
        if (hw_m.tx_in_flight) {
            odx_stm32_uart_step_dma_complete(&hw_m);
            if (!hw_m.gpio_de.de_pin_high) { return 7; }
            (void)odx_stm32_uart_step_tc_isr(&hw_m, &pm, clk);
        }
        (void)odx_stm32_uart_rx_idle_isr(&hw_s1, &ps1);
        (void)odx_stm32_uart_rx_idle_isr(&hw_s2, &ps2);
        if (hw_s1.tx_in_flight) { (void)odx_stm32_uart_step_tc_isr(&hw_s1, &ps1, clk); }
        if (hw_s2.tx_in_flight) { (void)odx_stm32_uart_step_tc_isr(&hw_s2, &ps2, clk); }
        (void)odx_stm32_uart_rx_idle_isr(&hw_m, &pm);
        (void)odx_rs485_poll(&pm, clk);
        (void)odx_link_poll(&link_m, clk);
    }
    if (!hflag.done || (hflag.st != ODX_OK)) { return 8; }

    cmd_flag_t sbo_flag = {false, ODX_OK};
    if (odx_link_param_set_i32(&link_m, 1U, 1, true, 1000U, on_cmd_done, &sbo_flag) != ODX_OK) { return 9; }
    for (int step = 0; step < 30 && !sbo_flag.done; ++step) {
        clk += 2U;
        hw_m.now_ms = clk;
        hw_s1.now_ms = clk;
        if (hw_m.tx_in_flight) { (void)odx_stm32_uart_step_tc_isr(&hw_m, &pm, clk); }
        (void)odx_stm32_uart_rx_idle_isr(&hw_s1, &ps1);
        if (hw_s1.tx_in_flight) { (void)odx_stm32_uart_step_tc_isr(&hw_s1, &ps1, clk); }
        (void)odx_stm32_uart_rx_idle_isr(&hw_m, &pm);
        (void)odx_rs485_poll(&pm, clk);
        (void)odx_link_poll(&link_m, clk);
    }
    if (!sbo_flag.done || (sbo_flag.st != ODX_OK) || (app1.relay_en != 1)) { return 10; }
    float last_v = 0.0F;
    if ((odx_link_stream_last_f32(&link_m, 2U, &last_v, NULL) != ODX_OK) || (last_v < 24.0F)) { return 11; }
    if ((hw_m.gpio_de.de_drop_while_tc_low != 0U) || (hw_s1.gpio_de.de_drop_while_tc_low != 0U) ||
        (ps1.stats.piggyback_tx == 0U) || (pm.stats.echo_bytes_suppressed == 0U)) {
        return 12;
    }
    return 0;
}

static int run_pwm_phaselock_demo(void) {
    odx_pwm_phaselock_t pl;
    if (odx_pwm_phaselock_init(&pl, 1000U, 250, 5, 1, 8) != ODX_OK) { return 20; }
    /* Two-way RS-422 propagation delay calibration: RTT = (284 - 100) - (242 - 142) = 84 -> 42
     * ticks */
    (void)odx_pwm_phaselock_calibrate_delay(&pl, 100, 142, 242, 284);
    if (!pl.delay_calibrated || (pl.line_delay_ticks != 42U)) { return 21; }
    int64_t slave_phase = 370;
    for (int cyc = 0; cyc < 24; ++cyc) {
        int64_t capture_raw = (slave_phase + (int64_t)pl.line_delay_ticks) % 1000;
        if (capture_raw < 0) { capture_raw += 1000; }
        (void)odx_pwm_phaselock_update(&pl, (uint32_t)capture_raw);
        slave_phase = (slave_phase - (int64_t)pl.current_trim_ticks) % 1000;
        if (slave_phase > 500) {
            slave_phase -= 1000;
        } else if (slave_phase < -500) {
            slave_phase += 1000;
        }
    }
    if (!pl.locked || (pl.last_phase_err_ticks < -1) || (pl.last_phase_err_ticks > 1)) { return 22; }
    return 0;
}

int main(void) {
    int rc = run_rs485_multidrop_demo();
    if (rc != 0) {
        printf("STM32 RS485 demo failed: %d\n", rc);
        return rc;
    }
    rc = run_pwm_phaselock_demo();
    if (rc != 0) {
        printf("STM32 PWM phase-lock demo failed: %d\n", rc);
        return rc;
    }
    printf("STM32 RS-485 multi-drop + UART DMA/TC + PWM phase-lock showcase PASS\n");
    return 0;
}
