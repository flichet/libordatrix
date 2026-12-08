/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_rs485.h
 * @brief Deterministic zero-heap RS-422/RS-485 bus transceiver engine, piggyback scheduler, and
 * sanitized text tap.
 */
#ifndef ODX_RS485_H
#define ODX_RS485_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_io.h"
#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Default half-duplex master wait timeout for a slave reply in milliseconds. */
#define ODX_RS485_DEFAULT_SLAVE_TIMEOUT_MS 10U
/** @brief Default inter-frame turnaround guard delay in milliseconds. */
#define ODX_RS485_DEFAULT_INTER_FRAME_MS 0U
/** @brief Default fail-safe hardware TX Transmission-Complete (`TC`) watchdog timeout in ms. */
#define ODX_RS485_DEFAULT_TX_TC_TIMEOUT_MS 100U
/** @brief Default stalled partial-frame assembly recovery timeout in milliseconds. */
#define ODX_RS485_DEFAULT_RX_TIMEOUT_MS 500U
/** @brief Default maximum queued telemetry/log frames piggybacked per slave reply grant. */
#define ODX_RS485_DEFAULT_MAX_PIGGYBACK 4U
/** @brief Default maximum byte budget for a single half-duplex slave burst transmission. */
#define ODX_RS485_DEFAULT_MAX_GRANT_BYTES 512U

/** @brief Line discipline operating mode for `odx_rs485_t`. */
typedef enum {
    ODX_RS485_MODE_RS422_FULL_DUPLEX = 1, /**< 4-wire full-duplex differential channel. */
    ODX_RS485_MODE_RS485_MASTER = 2,      /**< 2-wire half-duplex bus master with poll/wait slot. */
    ODX_RS485_MODE_RS485_SLAVE = 3        /**< 2-wire half-duplex responder transmitting only on grant. */
} odx_rs485_mode_t;

/** @brief Transceiver state machine phase governing `DE` assertion and bus arbitration. */
typedef enum {
    ODX_RS485_STATE_IDLE = 0,             /**< Uninitialized or inactive port state. */
    ODX_RS485_STATE_RX_LISTEN = 1,        /**< Receiver active (`DE = 0`), listening on bus. */
    ODX_RS485_STATE_TX_TURNAROUND = 2,    /**< Slave waiting `turnaround_delay_ms` before `DE = 1`. */
    ODX_RS485_STATE_TX_WAIT_TC = 3,       /**< `DE = 1` held strictly until UART `TC` ISR fires. */
    ODX_RS485_STATE_MASTER_WAIT_SLAVE = 4 /**< Master awaiting slave reply or inter-frame guard. */
} odx_rs485_state_t;

/** @brief Outbound TX queue scheduling priority tier. */
typedef enum {
    ODX_RS485_PRIO_AUTO = 0,     /**< Derive priority from wire header message type. */
    ODX_RS485_PRIO_CONTROL = 1,  /**< High priority: control, RPC replies, and session frames. */
    ODX_RS485_PRIO_TELEMETRY = 2 /**< Low priority: telemetry batch/frag and diagnostic log bursts. */
} odx_rs485_prio_t;

/**
 * @brief Platform-independent UART DMA TX, GPIO `DE`, timing, and CRC hardware vtable.
 */
typedef struct odx_rs485_hw {
    /**
     * @brief Drive RS-485 Driver Enable (`DE`) pin high (true) or low (false).
     * @param hw_ctx  Caller-supplied hardware context pointer.
     * @param de_high True to enable RS-485 transmitter, false to release bus to tri-state RX.
     */
    void (*set_de)(void *hw_ctx, bool de_high);
    /**
     * @brief Start non-blocking UART DMA transmission of @p len bytes (must NOT clear `DE`).
     * @param hw_ctx Caller-supplied hardware context pointer.
     * @param data   Contiguous frame or burst bytes to transmit.
     * @param len    Byte count (`> 0`).
     * @return ODX_OK when DMA accepted the transfer, or negative `odx_status_t`.
     */
    odx_status_t (*uart_dma_tx_start)(void *hw_ctx, const uint8_t *data, uint16_t len);
    /**
     * @brief Optional monotonic millisecond clock query.
     * @param hw_ctx Caller-supplied hardware context pointer.
     * @return Current monotonic timestamp in milliseconds.
     */
    uint32_t (*get_tick_ms)(void *hw_ctx);
    /** @brief Optional hardware-accelerated Ordatrix multi-profile CRC hook. */
    odx_crc_fn_t crc;
} odx_rs485_hw_t;

/**
 * @brief Delivery callback invoked for each validated non-foreign Ordatrix wire frame.
 *
 * @param app_ctx     Caller context bound to `odx_rs485_cfg_t.app_ctx`.
 * @param frame       Contiguous validated raw wire frame bytes.
 * @param len         Total frame length in bytes.
 * @param hdr         Decoded 24-byte wire header.
 * @param dst_node_id Wire destination node ID (`0` when `ODX_FLAG_ADDRESSED` is clear).
 */
typedef void (*odx_rs485_frame_fn)(void *app_ctx, const uint8_t *frame, uint16_t len, const odx_hdr_t *hdr,
                                   uint16_t dst_node_id);

/**
 * @brief Callback invoked by the sanitized text tap when a printable line completes.
 *
 * @param app_ctx Caller context bound to `odx_rs485_cfg_t.app_ctx`.
 * @param line    NUL-terminated sanitized UTF-8 / printable ASCII line (`len >= 1`).
 * @param len     Byte length of @p line excluding the trailing NUL terminator.
 */
typedef void (*odx_rs485_text_fn)(void *app_ctx, const char *line, size_t len);

/**
 * @brief Optional raw-byte delivery callback used when `raw_stream_mode == true` (e.g., ARQ over
 * RS-422).
 *
 * @param app_ctx Caller context bound to `odx_rs485_cfg_t.app_ctx`.
 * @param data    Contiguous non-echoed ingress byte slice.
 * @param len     Byte count in @p data.
 */
typedef void (*odx_rs485_raw_rx_fn)(void *app_ctx, const uint8_t *data, size_t len);

/** @brief Diagnostic and traffic telemetry counters maintained by `odx_rs485_t`. */
typedef struct odx_rs485_stats {
    uint32_t frames_tx;              /**< Wire frames handed to UART DMA TX. */
    uint32_t frames_rx;              /**< Valid Ordatrix wire frames decoded on RX. */
    uint32_t frames_foreign_skipped; /**< Valid addressed frames targeting another node. */
    uint32_t piggyback_tx;           /**< Telemetry/extra frames burst inside slave grant windows. */
    uint32_t tx_queue_drops_telem;   /**< Low-priority telemetry frames dropped/evicted on pressure. */
    uint32_t tx_tc_timeouts;         /**< Fail-safe forced `DE = 0` events after missing `TC`. */
    uint32_t slave_timeouts;         /**< Master slave-response window expirations. */
    uint32_t echo_bytes_suppressed;  /**< Self-transmitted half-duplex echo bytes stripped on RX. */
    uint32_t crc_errors;             /**< Header or payload CRC failures skipped during demux. */
    uint32_t tap_lines_rx;           /**< Sanitized printable lines delivered to @p on_text_line. */
    uint32_t tap_ansi_stripped;      /**< Complete ANSI ESC/CSI sequences removed from text tap. */
    uint32_t tap_ctrl_stripped;      /**< Control, non-UTF8, or overlong/surrogate bytes stripped. */
    uint32_t tap_overflow_drops;     /**< Truncated/split tap line overflows on long text runs. */
} odx_rs485_stats_t;

/** @brief Caller-provided static configuration parameters for `odx_rs485_init`. */
typedef struct odx_rs485_cfg {
    odx_rs485_mode_t mode;              /**< RS-422 full-duplex or RS-485 master/slave role. */
    odx_channel_mode_t channel_mode;    /**< Allowed Ordatrix channel mode (0 = `ODX_CHANNEL_UNIFIED`). */
    uint16_t local_node_id;             /**< Local node ID (`1..0xFFFE` required in `SLAVE` mode). */
    uint16_t max_frame_size;            /**< MTU ceiling in bytes (`0` selects default `512 B`). */
    const odx_rs485_hw_t *hw;           /**< Required hardware callback table. */
    void *hw_ctx;                       /**< Opaque context passed to @p hw callbacks. */
    odx_rs485_frame_fn on_frame;        /**< Validated frame RX callback (optional). */
    odx_rs485_text_fn on_text_line;     /**< Sanitized diagnostic text line callback (optional). */
    odx_rs485_raw_rx_fn on_raw_rx;      /**< Optional raw byte callback when `raw_stream_mode == true`. */
    void *app_ctx;                      /**< Opaque context forwarded to application callbacks. */
    uint8_t *tx_queue_buf;              /**< Caller-owned buffer holding queued + active TX bursts. */
    size_t tx_queue_cap;                /**< Byte capacity of @p tx_queue_buf (`>= max_frame_size + 4`). */
    uint8_t *rx_raw_buf;                /**< Caller-owned Bip-Buffer backing demux ingestion. */
    size_t rx_raw_cap;                  /**< Byte capacity of @p rx_raw_buf (`>= max_frame_size`). */
    char *tap_line_buf;                 /**< Caller-owned line scratch buffer for text tap (optional). */
    size_t tap_line_cap;                /**< Byte capacity of @p tap_line_buf (`>= 2` if tap used). */
    bool echo_suppress;                 /**< Strip local half-duplex TX loopback bytes on RX. */
    bool raw_stream_mode;               /**< RS-422 raw pass-through mode bypassing `0x4F 0x58` demux. */
    uint16_t slave_response_timeout_ms; /**< Master wait timeout (`0` = 10 ms default). */
    uint16_t inter_frame_guard_ms;      /**< Minimum quiet bus guard after frame RX (`0` = immediate). */
    uint16_t turnaround_delay_ms;       /**< Slave `DE` turnaround wait before replying (`0` = immediate). */
    uint16_t tx_tc_timeout_ms;          /**< Fail-safe `DE = 1` TX watchdog (`0` = 100 ms default). */
    uint32_t rx_assembly_timeout_ms;    /**< Partial frame stall recovery timeout (`0` = 500 ms default). */
    uint8_t max_piggyback_frames;       /**< Max extra frames per slave grant burst (`0` = 4 default). */
    uint16_t max_grant_bytes;           /**< Max byte budget per slave grant burst (`0` = 512 B default). */
} odx_rs485_cfg_t;

/** @brief Runtime instance state for a single RS-422/RS-485 transceiver port. */
typedef struct odx_rs485 {
    odx_rs485_cfg_t cfg;                 /**< Caller configuration and backing buffers. */
    odx_rs485_state_t state;             /**< Current transceiver FSM state. */
    odx_channel_mode_t eff_channel_mode; /**< Effective link framing mode (`UNIFIED`). */
    uint16_t eff_max_frame;              /**< Resolved wire MTU ceiling (bytes). */
    uint16_t grant_master_id;            /**< Master node ID requesting current slave grant burst. */
    size_t dma_last_pos;                 /**< Last processed DMA circular RX write cursor. */
    size_t tx_front_len;                 /**< Length of active DMA burst staged at queue front. */
    size_t echo_cursor;                  /**< Echo suppression compare cursor into active TX burst. */
    size_t tx_queue_used;                /**< Total queued TX bytes past `tx_front_len`. */
    size_t rx_off;                       /**< Bip-buffer linear RX head offset. */
    size_t rx_count;                     /**< Valid unparsed bytes currently in RX Bip-buffer. */
    size_t tap_line_len;                 /**< Accumulated clean UTF-8 line length in `tap_line_buf`. */
    uint32_t last_poll_ms;               /**< Last observed monotonic poll timestamp (ms). */
    uint32_t state_ts_ms;                /**< Entry timestamp of current FSM state (ms). */
    uint32_t rx_last_byte_ms;            /**< Timestamp of last ingested RX byte (ms). */
    uint32_t rx_reply_ms;                /**< Deadline timestamp for slave turnaround / reply wait. */
    uint32_t echo_wait_ts_ms;            /**< Timestamp when half-duplex echo drain wait began. */
    uint8_t tap_esc_state;               /**< ANSI/VT escape filter FSM state for text log tap. */
    uint8_t tap_esc_len;                 /**< Current ANSI escape sequence parameter byte count. */
    uint8_t tap_utf8_buf[4];             /**< Partial UTF-8 multi-byte character buffer. */
    uint8_t tap_utf8_have;               /**< UTF-8 bytes accumulated for current code point. */
    uint8_t tap_utf8_need;               /**< Expected UTF-8 byte count for active lead byte. */
    bool initialized;                    /**< True after successful `odx_rs485_init`. */
    bool de_asserted;                    /**< Mirror of active transceiver `DE` driver enable pin. */
    bool tx_dma_active;                  /**< True while UART TX DMA burst is currently shifting out. */
    bool active_tx_unicast;              /**< True when active master TX awaits unicast slave reply. */
    bool wait_guard_only;                /**< True while slave waits out inter-frame quiet time only. */
    bool grant_pending;                  /**< True when slave has pending master grant burst to emit. */
    bool master_got_reply;               /**< True once master received valid slave reply frame. */
    bool echo_drain_pending;             /**< True while draining local TX echo after `on_uart_tc`. */
    bool ingest_defer_post;              /**< Defer TX/state post until DMA RX ring loop ends. */
    bool rx_parsing;                     /**< Re-entrancy guard preventing nested `feed_rx` recursion. */
    bool has_poll_clock;                 /**< True after `last_poll_ms` has been seeded. */
    bool rx_has_byte_ms;                 /**< True after first RX byte timestamp was captured. */
    bool tap_has_printable;              /**< True when `tap_line_buf` holds printable UTF-8 content. */
    odx_rs485_stats_t stats;             /**< Cumulative frame, echo, grant, and error counters. */
} odx_rs485_t;

/** @brief Populate @p cfg with deterministic RS-422/RS-485 defaults before overriding fields. */
void odx_rs485_cfg_init(odx_rs485_cfg_t *cfg);

/**
 * @brief Initialize @p port using caller-owned configuration and backing buffers.
 *
 * @param port Instance handle to initialize.
 * @param cfg  Static configuration and buffer spans.
 * @return ODX_OK on success or negative `odx_status_t` on invalid arguments.
 */
odx_status_t odx_rs485_init(odx_rs485_t *port, const odx_rs485_cfg_t *cfg);

/**
 * @brief Enqueue one Ordatrix wire frame into the 2-tier priority TX queue.
 *
 * @param port      Initialized transceiver handle.
 * @param frame     Complete Ordatrix wire frame bytes (`>= ODX_HDR_SIZE + 1`).
 * @param len       Byte length of @p frame.
 * @param prio      Priority tier (`ODX_RS485_PRIO_AUTO` derives from `msg_type`).
 * @return ODX_OK when queued or transmitted, `ODX_ERR_TX_BUSY` if full, or negative status.
 */
odx_status_t odx_rs485_enqueue_frame(odx_rs485_t *port, const uint8_t *frame, uint16_t len, odx_rs485_prio_t prio);

/**
 * @brief Enqueue an atomic raw packet (such as an `"AQ"` Micro-ARQ segment) without mid-packet interleaving.
 *
 * @param port Initialized transceiver handle.
 * @param pkt  Complete contiguous packet bytes to transmit atomically.
 * @param len  Byte length of @p pkt (`<= eff_max_frame`).
 * @param prio Queue priority tier (`ODX_RS485_PRIO_AUTO` defaults to `ODX_RS485_PRIO_CONTROL`).
 * @return ODX_OK when queued or transmitted, `ODX_ERR_TX_BUSY` if full, or negative status.
 */
odx_status_t odx_rs485_enqueue_raw(odx_rs485_t *port, const uint8_t *pkt, uint16_t len, odx_rs485_prio_t prio);

/**
 * @brief Notify the transceiver that UART hardware Transmission-Complete (`TC == 1`) fired.
 *
 * Drops `DE = 0` on half-duplex buses (never done before the final stop bit shifts out),
 * reclaims completed TX staging space once echo is drained, and advances master/slave state.
 *
 * @param port   Initialized transceiver handle.
 * @param now_ms Current monotonic millisecond timestamp.
 * @return ODX_OK on success or `ODX_ERR_INVALID_ARG`.
 */
odx_status_t odx_rs485_on_uart_tc(odx_rs485_t *port, uint32_t now_ms);

/**
 * @brief Ingest newly written bytes from a circular UART RX DMA ring buffer on `IDLE` / `HT` /
 * `TC`.
 *
 * @param port          Initialized transceiver handle.
 * @param dma_ring      Base pointer of the circular UART RX DMA buffer.
 * @param ring_cap      Total byte capacity of @p dma_ring (`>= 1`).
 * @param dma_write_pos Current DMA write cursor in `[0 .. ring_cap - 1]`.
 * @return ODX_OK on success or negative `odx_status_t`.
 */
odx_status_t odx_rs485_ingest_dma_ring(odx_rs485_t *port, const uint8_t *dma_ring, size_t ring_cap,
                                       size_t dma_write_pos);

/**
 * @brief Feed contiguous raw RX wire bytes into echo suppression, frame demux, and sanitized text
 * tap.
 *
 * @param port Initialized transceiver handle.
 * @param data Received raw UART byte slice.
 * @param len  Number of valid bytes in @p data.
 * @return ODX_OK on success or negative `odx_status_t` (e.g., `ODX_ERR_BUFFER_TOO_SMALL`).
 */
odx_status_t odx_rs485_feed_rx(odx_rs485_t *port, const uint8_t *data, size_t len);

/**
 * @brief Flush any buffered printable text line awaiting a newline from `tap_line_buf`.
 *
 * @param port Initialized transceiver handle.
 * @return ODX_OK on success or `ODX_ERR_INVALID_ARG`.
 */
odx_status_t odx_rs485_tap_flush(odx_rs485_t *port);

/**
 * @brief Advance turnaround delays, master wait-for-slave windows, fail-safe `DE` watchdog, and RX
 * stall recovery.
 *
 * @param port   Initialized transceiver handle.
 * @param now_ms Current monotonic millisecond timestamp.
 * @return ODX_OK on success or negative `odx_status_t`.
 */
odx_status_t odx_rs485_poll(odx_rs485_t *port, uint32_t now_ms);

/**
 * @brief Copy a snapshot of transceiver counters into @p out_stats.
 *
 * @param port      Initialized transceiver handle.
 * @param out_stats Destination snapshot structure.
 * @return ODX_OK on success or `ODX_ERR_INVALID_ARG`.
 */
odx_status_t odx_rs485_get_stats(const odx_rs485_t *port, odx_rs485_stats_t *out_stats);

/** @brief Return shared `odx_pipe_io_t` adapter table allowing `odx_link_t` or `odx_arq_t` to bind
 * directly above `odx_rs485_t`. */
const odx_pipe_io_t *odx_rs485_upper_pipe_io(void);

/** @brief Return shared `odx_dgram_io_t` adapter table allowing `odx_link_t` datagrams to enqueue
 * onto `odx_rs485_t`. */
const odx_dgram_io_t *odx_rs485_upper_dgram_io(void);

#ifdef __cplusplus
}
#endif

#endif /* ODX_RS485_H */
