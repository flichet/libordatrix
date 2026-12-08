/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>

extern "C" {
#include "mock_io.h"
}
#include "ordatrix/ordatrix.hpp"

namespace {

struct LogCaptureHandler {
    uint32_t log_count{0U};
    odx::LogLevel last_lvl{odx::LogLevel::Trace};
    uint32_t last_tick{0U};
    std::string last_text{};

    void on_log(odx::LogLevel lvl, uint32_t tick_ms, std::string_view text) {
        log_count++;
        last_lvl = lvl;
        last_tick = tick_ms;
        last_text.assign(text.data(), text.size());
    }
};

struct BlobCaptureHandler {
    uint32_t start_count{0U};
    uint32_t abort_count{0U};
    uint16_t last_abort_type{0U};
    odx::Status last_abort_reason{odx::Status::Ok};

    odx::Status on_blob_start(uint16_t, uint32_t, uint32_t) {
        start_count++;
        return odx::Status::Ok;
    }

    void on_blob_abort(uint16_t blob_type, odx::Status reason) {
        abort_count++;
        last_abort_type = blob_type;
        last_abort_reason = reason;
    }
};

template <size_t Cap> void pump_links(odx_mock_bus_t &bus, odx::Link<Cap, 4U> &a, odx::Link<Cap, 4U> &b, int steps) {
    std::array<uint8_t, ODX_DEFAULT_FRAME_SIZE> ubuf{};
    std::array<uint8_t, ODX_DEFAULT_FRAME_SIZE> tbuf{};
    for (int i = 0; i < steps; ++i) {
        uint16_t ulen = 0U;
        while (odx_mock_dgram_pop(&bus.dgram_a_to_b, ubuf.data(), &ulen)) {
            (void)b.feed_dgram(std::span<const uint8_t>(ubuf.data(), ulen), bus.now_ms);
        }
        while (odx_mock_dgram_pop(&bus.dgram_b_to_a, ubuf.data(), &ulen)) {
            (void)a.feed_dgram(std::span<const uint8_t>(ubuf.data(), ulen), bus.now_ms);
        }
        size_t tn = 0U;
        while ((tn = odx_mock_pipe_pop(&bus.pipe_a_to_b, tbuf.data(), tbuf.size())) > 0U) {
            (void)b.feed_bytes(std::span<const uint8_t>(tbuf.data(), tn));
        }
        while ((tn = odx_mock_pipe_pop(&bus.pipe_b_to_a, tbuf.data(), tbuf.size())) > 0U) {
            (void)a.feed_bytes(std::span<const uint8_t>(tbuf.data(), tn));
        }
        (void)a.poll(bus.now_ms);
        (void)b.poll(bus.now_ms);
        bus.now_ms += 1U;
    }
}

void pump_sessions(odx_mock_bus_t &bus, odx::Session<4096U, 4096U> &a, odx::Session<4096U, 4096U> &b, int steps) {
    std::array<uint8_t, ODX_DEFAULT_FRAME_SIZE> tbuf{};
    for (int i = 0; i < steps; ++i) {
        size_t tn = 0U;
        while ((tn = odx_mock_pipe_pop(&bus.pipe_a_to_b, tbuf.data(), tbuf.size())) > 0U) {
            (void)b.feed(std::span<const uint8_t>(tbuf.data(), tn));
        }
        while ((tn = odx_mock_pipe_pop(&bus.pipe_b_to_a, tbuf.data(), tbuf.size())) > 0U) {
            (void)a.feed(std::span<const uint8_t>(tbuf.data(), tn));
        }
        (void)a.poll(bus.now_ms);
        (void)b.poll(bus.now_ms);
        bus.now_ms += 1U;
    }
}

} // namespace

TEST(CppLogAndBlob, VersionConstantsAndHelpersMatchHeader) {
    static_assert(odx::kVersionMajor == ODX_VERSION_MAJOR);
    static_assert(odx::kVersionMinor == ODX_VERSION_MINOR);
    static_assert(odx::kVersionPatch == ODX_VERSION_PATCH);
    static_assert(odx::kProtoVersion == ODX_PROTO_VERSION);

    EXPECT_EQ(odx::kVersionMajor, 1U);
    EXPECT_EQ(odx::kVersionMinor, 0U);
    EXPECT_EQ(odx::kVersionPatch, 0U);
    EXPECT_STREQ(odx::version_string(), "1.0.0");
    EXPECT_EQ(odx::version_packed(), odx_version_packed());
}

TEST(CppLogAndBlob, LinkLogAfterClockAdvanceAndNonNulSlices) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);

    odx_dgram_io_t dio_no_clock = bus.dgram_io_a;
    dio_no_clock.get_tick_ms = nullptr;
    odx_pipe_io_t pio_no_clock = bus.pipe_io_a;
    pio_no_clock.get_tick_ms = nullptr;

    LogCaptureHandler n_handler{};
    LogCaptureHandler h_handler{};
    odx::Link<8U, 4U> node{};
    odx::Link<8U, 4U> host{};

    ASSERT_EQ(node.init(dio_no_clock, &bus.ctx_a, pio_no_clock, &bus.ctx_a, n_handler, 1U, 0x1111U), odx::Status::Ok);
    ASSERT_EQ(host.init(bus.dgram_io_b, &bus.ctx_b, bus.pipe_io_b, &bus.ctx_b, h_handler, 2U, 0x2222U, 1U),
              odx::Status::Ok);

    /* Single-threaded odx::Link keeps raw T& binding overload */
    int32_t raw_param = 7;
    EXPECT_EQ(node.param(1U, "raw_p", raw_param), odx::Status::Ok);

    /* Advance past default dgram ttl (500 ms); poll updates last_now_ms used by Link::log */
    bus.now_ms = 5000U;
    pump_links(bus, node, host, 2);

    const std::array<char, 6> slice_buf{'O', 'K', '!', 'X', 'Y', 'Z'};
    std::string_view slice(slice_buf.data(), 3U);
    EXPECT_EQ(node.log(odx::LogLevel::Warn, slice), odx::Status::Ok);
    EXPECT_EQ(node.stream_flush(), odx::Status::Ok);
    pump_links(bus, node, host, 3);

    EXPECT_EQ(h_handler.log_count, 1U);
    EXPECT_EQ(h_handler.last_lvl, odx::LogLevel::Warn);
    EXPECT_GE(h_handler.last_tick, 5000U);
    EXPECT_EQ(h_handler.last_text, "OK!");

    /* Empty string_view and embedded NUL handling */
    EXPECT_EQ(node.log(odx::LogLevel::Info, std::string_view{}), odx::Status::Ok);
    EXPECT_EQ(node.stream_flush(), odx::Status::Ok);
    pump_links(bus, node, host, 3);
    EXPECT_EQ(h_handler.log_count, 2U);
    EXPECT_EQ(h_handler.last_text, "");

    const std::array<char, 5> with_nul{'a', 'b', '\0', 'c', 'd'};
    EXPECT_EQ(node.log(odx::LogLevel::Error, std::string_view(with_nul.data(), with_nul.size())),
              odx::Status::InvalidArg);

    /* log_at explicit timestamp and empty string_view{} */
    EXPECT_EQ(node.log_at(odx::LogLevel::Error, bus.now_ms + 10U, slice), odx::Status::Ok);
    EXPECT_EQ(node.log_at(odx::LogLevel::Info, bus.now_ms + 11U, std::string_view{}), odx::Status::Ok);
    EXPECT_EQ(node.stream_flush(), odx::Status::Ok);
    pump_links(bus, node, host, 3);
    EXPECT_EQ(h_handler.log_count, 4U);
    EXPECT_EQ(h_handler.last_text, "");

    /* Name-length & success branches on Link::stream_bind, stream_bind_rx, cmd, feed_dgram,
     * stream_last */
    const std::string long_name(ODX_LINK_NAME_MAX + 2U, 'n');
    float s_var = 0.0f;
    static const uint8_t dummy_b = 0U;
    EXPECT_EQ(node.feed_dgram(std::span<const uint8_t>(&dummy_b, 65536U), bus.now_ms), odx::Status::BadLength);
    EXPECT_EQ(node.stream_bind(10U, long_name, s_var, 10U), odx::Status::InvalidArg);
    EXPECT_EQ(node.stream_bind(10U, "ok_s", s_var, 0U), odx::Status::Ok);
    EXPECT_EQ(node.stream_bind_rx(11U, long_name, s_var), odx::Status::InvalidArg);
    EXPECT_EQ(node.stream_bind_rx(11U, "ok_rx", s_var), odx::Status::Ok);
    auto dummy_cmd = [](int64_t) -> odx::Status { return odx::Status::Ok; };
    EXPECT_EQ(node.cmd(12U, long_name, dummy_cmd), odx::Status::InvalidArg);
    EXPECT_EQ(node.cmd(12U, "ok_c", dummy_cmd), odx::Status::Ok);

    EXPECT_EQ(host.stream_bind_rx(10U, "ok_s", s_var), odx::Status::Ok);
    EXPECT_EQ(node.stream(10U, 2.5f, bus.now_ms), odx::Status::Ok);
    EXPECT_EQ(node.stream_flush(), odx::Status::Ok);
    pump_links(bus, node, host, 3);
    float rx_f = 0.0f;
    double rx_d = 0.0;
    int32_t rx_i = 0;
    EXPECT_EQ(host.stream_last<float>(10U, rx_f), odx::Status::Ok);
    EXPECT_FLOAT_EQ(rx_f, 2.5f);
    EXPECT_EQ(host.stream_last<float>(99U, rx_f), odx::Status::SchemaUnknown);
    EXPECT_EQ(host.stream_last_convert<double>(10U, rx_d), odx::Status::Ok);
    EXPECT_DOUBLE_EQ(rx_d, 2.5);
    EXPECT_EQ(host.stream_last_convert<int32_t>(10U, rx_i), odx::Status::CborType);
    EXPECT_EQ(host.stream_last_convert<int32_t>(99U, rx_i), odx::Status::SchemaUnknown);
}

TEST(CppLogAndBlob, BlobTxSendAbortForwardsTypeAndReason) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);

    odx::Session<4096U, 4096U> tx_s{};
    odx::Session<4096U, 4096U> rx_s{};
    BlobCaptureHandler tx_h{};
    BlobCaptureHandler rx_h{};

    ASSERT_EQ(tx_s.init(bus.pipe_io_a, &bus.ctx_a, tx_h, 1U, 0x1111U, 2U), odx::Status::Ok);
    ASSERT_EQ(rx_s.init(bus.pipe_io_b, &bus.ctx_b, rx_h, 2U, 0x2222U, 1U), odx::Status::Ok);

    odx::BlobTx btx{};
    EXPECT_EQ(btx.send_abort(0x0042U), odx::Status::InvalidArg);

    const std::array<uint8_t, 64> data{1U, 2U, 3U, 4U};
    ASSERT_EQ(btx.init(tx_s, 0x0042U, data, 32U), odx::Status::Ok);
    ASSERT_EQ(btx.send_start(), odx::Status::Ok);
    pump_sessions(bus, tx_s, rx_s, 3);
    EXPECT_EQ(rx_h.start_count, 1U);

    uint32_t req_id = 0U;
    ASSERT_EQ(btx.send_abort(0x0042U, odx::Status::Io, &req_id), odx::Status::Ok);
    EXPECT_NE(req_id, 0U);
    pump_sessions(bus, tx_s, rx_s, 3);
    EXPECT_EQ(rx_h.abort_count, 1U);
    EXPECT_EQ(rx_h.last_abort_type, 0x0042U);
    EXPECT_EQ(rx_h.last_abort_reason, odx::Status::Io);

    /* Default Status::Rejected abort */
    ASSERT_EQ(btx.send_start(), odx::Status::Ok);
    pump_sessions(bus, tx_s, rx_s, 3);
    ASSERT_EQ(btx.send_abort(0x0042U), odx::Status::Ok);
    pump_sessions(bus, tx_s, rx_s, 3);
    EXPECT_EQ(rx_h.abort_count, 2U);
    EXPECT_EQ(rx_h.last_abort_reason, odx::Status::Rejected);
}
