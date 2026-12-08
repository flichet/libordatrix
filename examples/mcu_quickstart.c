/* SPDX-License-Identifier: Apache-2.0 */
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ordatrix/ordatrix.h"

#define QS_FRAME_MAX 256U
#define QS_PIPE_CAP 2048U

typedef enum { QS_IDLE = 0, QS_MANUAL = 1, QS_REGULATOR = 2 } qs_drive_mode_t;
ODX_ENUM(qs_drive_mode_t, QS_IDLE, QS_MANUAL, QS_REGULATOR);

typedef struct {
    uint8_t a_to_b[QS_PIPE_CAP];
    uint16_t a_to_b_len;
    uint8_t b_to_a[QS_PIPE_CAP];
    uint16_t b_to_a_len;
    uint32_t now_ms;
} qs_bus_t;

typedef struct {
    qs_bus_t *bus;
    bool is_node_a;
} qs_ep_t;

typedef struct {
    bool stream_seen;
    float stream_val;
    bool log_seen;
    bool cmd_done;
    odx_status_t cmd_st;
    int64_t cal_arg;
} qs_app_t;

static uint32_t qs_tick(void *ctx) { return ((const qs_ep_t *)ctx)->bus->now_ms; }

static int32_t qs_send_bytes(void *ctx, const uint8_t *data, uint16_t len) {
    qs_ep_t *ep = (qs_ep_t *)ctx;
    uint8_t *dst = ep->is_node_a ? ep->bus->a_to_b : ep->bus->b_to_a;
    uint16_t *dlen = ep->is_node_a ? &ep->bus->a_to_b_len : &ep->bus->b_to_a_len;
    if (((size_t)*dlen + (size_t)len) > QS_PIPE_CAP) { return 0; }
    memcpy(dst + *dlen, data, len);
    *dlen = (uint16_t)(*dlen + len);
    return (int32_t)len;
}

static void on_host_stream(void *ctx, uint16_t id, uint32_t tick_ms, const odx_link_val_t *val) {
    (void)tick_ms;
    qs_app_t *app = (qs_app_t *)ctx;
    if ((id == odx_link_name_id("temp_c")) && (val != NULL) && (val->type == (uint8_t)ODX_VAL_F32)) {
        app->stream_seen = true;
        app->stream_val = val->v.f32;
    }
}

static void on_host_log(void *ctx, odx_log_level_t lvl, uint32_t tick_ms, const char *text) {
    (void)lvl;
    (void)tick_ms;
    qs_app_t *app = (qs_app_t *)ctx;
    if ((text != NULL) && (strcmp(text, "node ready") == 0)) { app->log_seen = true; }
}

static void on_host_cmd_done(void *ctx, const odx_cmd_result_t *res) {
    qs_app_t *app = (qs_app_t *)ctx;
    app->cmd_done = true;
    app->cmd_st = res->status;
}

static odx_status_t on_calibrate(void *ctx, int64_t arg) {
    ((qs_app_t *)ctx)->cal_arg = arg;
    return ODX_OK;
}

static void qs_pump(qs_bus_t *bus, odx_link_t *node, odx_link_t *host) {
    for (int i = 0; i < 12; ++i) {
        if (bus->a_to_b_len > 0U) {
            uint16_t n = bus->a_to_b_len;
            bus->a_to_b_len = 0U;
            (void)odx_link_feed_bytes(host, bus->a_to_b, n);
        }
        if (bus->b_to_a_len > 0U) {
            uint16_t n = bus->b_to_a_len;
            bus->b_to_a_len = 0U;
            (void)odx_link_feed_bytes(node, bus->b_to_a, n);
        }
        (void)odx_poll(node);
        (void)odx_poll(host);
        bus->now_ms += 1U;
    }
}

int main(void) {
    qs_bus_t bus;
    memset(&bus, 0, sizeof(bus));
    qs_ep_t ep_node = {&bus, true};
    qs_ep_t ep_host = {&bus, false};
    qs_app_t app;
    memset(&app, 0, sizeof(app));

    const odx_pipe_io_t pipe_io = {qs_send_bytes, qs_tick, NULL};
    odx_link_callbacks_t host_cbs;
    memset(&host_cbs, 0, sizeof(host_cbs));
    host_cbs.on_stream = on_host_stream;
    host_cbs.on_log = on_host_log;

    ODX_LINK_STATIC(node, 16, QS_FRAME_MAX);
    ODX_LINK_STATIC(host, 16, QS_FRAME_MAX);
    float kp = 1.5F;
    float temp_c = 25.0F;
    qs_drive_mode_t cur_mode = QS_IDLE;
    qs_drive_mode_t req_mode = QS_IDLE;
    qs_drive_mode_t rx_mode = QS_IDLE;
    if ((ODX_START_PIPE(node, 1U, 0x1001U, &pipe_io, &ep_node) != ODX_OK) ||
        (ODX_START_PIPE(host, 2U, 0x2001U, &pipe_io, &ep_host) != ODX_OK)) {
        return 1;
    }
    host.cfg.callbacks = &host_cbs;
    host.cfg.app_ctx = &app;
    if ((odx_param_range(&node, &kp, "kp", 0.0F, 20.0F, ODX_MODE_SBO) != ODX_OK) ||
        (odx_param_enum(&node, &req_mode, "mode_req", qs_drive_mode_t, ODX_MODE_READ_WRITE) != ODX_OK) ||
        (odx_stream(&node, &temp_c, "temp_c", 0U, ODX_MODE_FAST) != ODX_OK) ||
        (odx_stream_enum(&node, &cur_mode, "cur_mode", qs_drive_mode_t, 0U, ODX_MODE_RELIABLE) != ODX_OK) ||
        (odx_cmd(&node, "calibrate", on_calibrate, &app, ODX_MODE_SBO) != ODX_OK) ||
        (odx_stream_rx_enum(&host, &rx_mode, "cur_mode", qs_drive_mode_t) != ODX_OK) ||
        (odx_set_unit_name(&node, "temp_c", ODX_UNIT_CELSIUS, ODX_SI_NONE) != ODX_OK)) {
        return 1;
    }

    if (odx_set(&host, "kp", 3.75F, on_host_cmd_done, &app) != ODX_OK) { return 1; }
    qs_pump(&bus, &node, &host);
    if (!app.cmd_done || (app.cmd_st != ODX_OK) || (fabsf(kp - 3.75F) > 1e-4F)) { return 1; }

    app.cmd_done = false;
    if (odx_call(&host, "calibrate", 9, on_host_cmd_done, &app) != ODX_OK) { return 1; }
    qs_pump(&bus, &node, &host);
    if (!app.cmd_done || (app.cmd_st != ODX_OK) || (app.cal_arg != 9)) { return 1; }

    if ((odx_push(&node, "temp_c", 36.5F) != ODX_OK) || (odx_link_stream_flush(&node) != ODX_OK) ||
        (odx_push_enum(&node, "cur_mode", QS_REGULATOR) != ODX_OK)) {
        return 1;
    }
    qs_pump(&bus, &node, &host);
    if (odx_link_log(&node, ODX_LOG_INFO, "node ready") != ODX_OK) { return 1; }
    qs_pump(&bus, &node, &host);

    if (!app.stream_seen || !app.log_seen || (fabsf(app.stream_val - 36.5F) > 1e-4F) || (rx_mode != QS_REGULATOR)) {
        return 1;
    }
    printf("mcu_quickstart ok (unified 256B): kp=%.2f temp=%.1f mode=%u cal=%ld\n", (double)kp, (double)app.stream_val,
           (unsigned)rx_mode, (long)app.cal_arg);
    return 0;
}
