/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_router.hpp"

namespace {

struct PortSink {
    std::vector<std::vector<uint8_t>> frames;
    odx_status_t next_status = ODX_OK;
};

struct LocalHit {
    odx_hdr_t hdr{};
    std::vector<uint8_t> raw;
    uint16_t dst_node_id = 0U;
    uint8_t ingress_port = 0U;
};

struct LocalRecorder {
    std::vector<LocalHit> hits;
};

struct MonotonicClock {
    uint32_t now_ms = 100U;
};

odx_status_t record_port_tx(void *ctx, const uint8_t *frame, size_t len) {
    auto *sink = static_cast<PortSink *>(ctx);
    if (sink->next_status != ODX_OK) { return sink->next_status; }
    sink->frames.emplace_back(frame, frame + len);
    return ODX_OK;
}

void record_local_rx(void *ctx, uint8_t ingress_port, const odx_hdr_t *hdr, uint16_t dst_node_id, const uint8_t *frame,
                     size_t frame_len) {
    auto *rec = static_cast<LocalRecorder *>(ctx);
    LocalHit hit;
    hit.ingress_port = ingress_port;
    hit.hdr = *hdr;
    hit.dst_node_id = dst_node_id;
    hit.raw.assign(frame, frame + frame_len);
    rec->hits.push_back(std::move(hit));
}

uint32_t read_mock_clock(void *ctx) { return static_cast<MonotonicClock *>(ctx)->now_ms; }

uint32_t custom_port_crc(odx_crc_profile_t profile, const void *data, size_t len) {
    return odx_crc_compute(profile, data, len) ^ 0xA55A1234U;
}

std::vector<uint8_t> make_frame(uint16_t src_node_id, uint16_t dst_node_id, bool addressed, uint32_t seq,
                                uint8_t msg_type, const std::vector<uint8_t> &payload, uint16_t max_frame_size = 512U,
                                odx_crc_fn_t crc_fn = nullptr, odx_channel_mode_t mode = ODX_CHANNEL_PIPE) {
    odx_hdr_t hdr{};
    hdr.magic = ODX_FRAME_MAGIC;
    hdr.proto_ver = ODX_PROTO_VERSION;
    hdr.msg_type = msg_type;
    hdr.flags = odx_flags_with_crc_profile(0U, ODX_CRC32C);
    if (addressed) { hdr.flags = static_cast<uint16_t>(hdr.flags | ODX_FLAG_ADDRESSED); }
    hdr.seq_or_req_id = seq;
    hdr.node_id = src_node_id;
    hdr.boot_id = 0x10203040U;
    hdr.payload_len = static_cast<uint16_t>(payload.size());

    std::vector<uint8_t> out(max_frame_size, 0U);
    uint16_t out_len = 0U;
    odx_status_t st =
        odx_frame_encode_addressed(mode, max_frame_size, &hdr, dst_node_id, payload.empty() ? nullptr : payload.data(),
                                   out.data(), static_cast<uint16_t>(out.size()), &out_len, crc_fn);
    EXPECT_EQ(st, ODX_OK);
    out.resize(out_len);
    return out;
}

TEST(RouterCpp, GatewayForwardingAndDynamicLearning) {
    odx::Router<3U, 8U, 512U> router;
    std::array<PortSink, 3U> sinks{};
    LocalRecorder local{};
    MonotonicClock clk{1000U};

    ASSERT_EQ(router.configure_port(0U, ODX_CHANNEL_PIPE, 512U, record_port_tx, &sinks[0]), odx::Status::Ok);
    ASSERT_EQ(router.configure_port(1U, ODX_CHANNEL_PIPE, 512U, record_port_tx, &sinks[1]), odx::Status::Ok);
    ASSERT_EQ(router.configure_port(2U, ODX_CHANNEL_PIPE, 128U, record_port_tx, &sinks[2]), odx::Status::Ok);
    ASSERT_EQ(router.init(1U, record_local_rx, &local, false, read_mock_clock, &clk), odx::Status::Ok);

    // Node 2 on Port 1 talks directly to Gateway Local Node 1.
    auto to_local = make_frame(2U, 1U, true, 1U, ODX_MSG_HEARTBEAT, {0x11U, 0x22U});
    ASSERT_EQ(router.feed_bytes(1U, to_local), odx::Status::Ok);
    ASSERT_EQ(local.hits.size(), 1U);
    EXPECT_EQ(local.hits[0].ingress_port, 1U);
    EXPECT_EQ(uint16_t{local.hits[0].hdr.node_id}, 2U);
    EXPECT_EQ(local.hits[0].dst_node_id, 1U);
    EXPECT_EQ(local.hits[0].raw, to_local);
    EXPECT_TRUE(sinks[0].frames.empty());
    EXPECT_TRUE(sinks[2].frames.empty());

    uint8_t learned_port = 255U;
    bool is_static = true;
    ASSERT_EQ(router.lookup(2U, &learned_port, &is_static), odx::Status::Ok);
    EXPECT_EQ(learned_port, 1U);
    EXPECT_FALSE(is_static);

    // Host (Node 100) on Port 0 unicasts to learned Node 2 -> forwarded verbatim to Port 1.
    auto host_to_n2 = make_frame(100U, 2U, true, 2U, ODX_MSG_CMD_EXEC, {0xAAU, 0xBBU, 0xCCU});
    ASSERT_EQ(router.feed_bytes(0U, host_to_n2), odx::Status::Ok);
    ASSERT_EQ(sinks[1].frames.size(), 1U);
    EXPECT_EQ(sinks[1].frames[0], host_to_n2);
    EXPECT_TRUE(sinks[0].frames.empty());
    EXPECT_TRUE(sinks[2].frames.empty());

    // Node 2 replies to Node 100 -> forwarded verbatim back to Port 0.
    auto n2_to_host = make_frame(2U, 100U, true, 3U, ODX_MSG_ACK, {0x01U});
    ASSERT_EQ(router.feed_bytes(1U, n2_to_host), odx::Status::Ok);
    ASSERT_EQ(sinks[0].frames.size(), 1U);
    EXPECT_EQ(sinks[0].frames[0], n2_to_host);

    const odx_router_stats_t st = router.stats();
    EXPECT_EQ(st.frames_local, 1U);
    EXPECT_EQ(st.frames_forwarded, 2U);
    EXPECT_EQ(st.routes_learned, 2U);
}

TEST(RouterCpp, StaticRoutePinningAndClearDynamic) {
    odx::Router<3U, 4U, 512U> router;
    std::array<PortSink, 3U> sinks{};
    ASSERT_EQ(router.configure_port(0U, ODX_CHANNEL_PIPE, 512U, record_port_tx, &sinks[0]), odx::Status::Ok);
    ASSERT_EQ(router.configure_port(1U, ODX_CHANNEL_PIPE, 512U, record_port_tx, &sinks[1]), odx::Status::Ok);
    ASSERT_EQ(router.configure_port(2U, ODX_CHANNEL_PIPE, 512U, record_port_tx, &sinks[2]), odx::Status::Ok);
    ASSERT_EQ(router.init(1U), odx::Status::Ok);

    ASSERT_EQ(router.add_static_route(4U, 2U), odx::Status::Ok);
    EXPECT_EQ(router.add_static_route(1U, 0U), odx::Status::InvalidArg);
    EXPECT_EQ(router.add_static_route(ODX_NODE_ID_BROADCAST, 0U), odx::Status::InvalidArg);

    // Frame claiming source 4 on Port 0 must NOT move the static route from Port 2.
    auto spoof = make_frame(4U, 1U, true, 10U, ODX_MSG_HEARTBEAT, {});
    ASSERT_EQ(router.feed_bytes(0U, spoof), odx::Status::Ok);
    uint8_t port = 0U;
    bool is_static = false;
    ASSERT_EQ(router.lookup(4U, &port, &is_static), odx::Status::Ok);
    EXPECT_EQ(port, 2U);
    EXPECT_TRUE(is_static);

    // Dynamic route for another node is cleared while static route survives.
    auto n7 = make_frame(7U, 4U, true, 11U, ODX_MSG_HEARTBEAT, {0x07U});
    ASSERT_EQ(router.feed_bytes(1U, n7), odx::Status::Ok);
    ASSERT_EQ(router.lookup(7U, &port, &is_static), odx::Status::Ok);
    EXPECT_EQ(port, 1U);
    EXPECT_FALSE(is_static);
    EXPECT_EQ(sinks[2].frames.size(), 1U);

    router.clear_dynamic_routes();
    EXPECT_EQ(router.lookup(7U, &port, nullptr), odx::Status::OutOfRange);
    ASSERT_EQ(router.lookup(4U, &port, &is_static), odx::Status::Ok);
    EXPECT_EQ(port, 2U);
    EXPECT_TRUE(is_static);

    ASSERT_EQ(router.remove_route(4U), odx::Status::Ok);
    EXPECT_EQ(router.remove_route(4U), odx::Status::OutOfRange);
}

TEST(RouterCpp, SplitHorizonBroadcastAndLoopDedup) {
    odx::Router<3U, 8U, 512U> router;
    std::array<PortSink, 3U> sinks{};
    LocalRecorder local{};
    MonotonicClock clk{5000U};

    ASSERT_EQ(router.configure_port(0U, ODX_CHANNEL_PIPE, 512U, record_port_tx, &sinks[0]), odx::Status::Ok);
    ASSERT_EQ(router.configure_port(1U, ODX_CHANNEL_PIPE, 512U, record_port_tx, &sinks[1]), odx::Status::Ok);
    ASSERT_EQ(router.configure_port(2U, ODX_CHANNEL_PIPE, 512U, record_port_tx, &sinks[2]), odx::Status::Ok);
    ASSERT_EQ(router.init(1U, record_local_rx, &local, false, read_mock_clock, &clk, false, 0U, 50U), odx::Status::Ok);

    ASSERT_EQ(router.add_static_route(2U, 1U), odx::Status::Ok);
    ASSERT_EQ(router.add_static_route(3U, 1U), odx::Status::Ok);

    // Shared-bus peers on Port 1: router drops via split horizon rather than echoing back out
    // Port 1.
    auto bus_local = make_frame(2U, 3U, true, 20U, ODX_MSG_BUF_SINGLE, {0x42U});
    ASSERT_EQ(router.feed_bytes(1U, bus_local), odx::Status::Ok);
    EXPECT_TRUE(sinks[0].frames.empty());
    EXPECT_TRUE(sinks[1].frames.empty());
    EXPECT_TRUE(sinks[2].frames.empty());
    EXPECT_EQ(router.stats().frames_dropped_split_horizon, 1U);

    // Broadcast from Port 0 reaches local callback AND Ports 1 and 2.
    auto bcast = make_frame(100U, ODX_NODE_ID_BROADCAST, true, 21U, ODX_MSG_HEARTBEAT, {0xEFU});
    ASSERT_EQ(router.feed_bytes(0U, bcast), odx::Status::Ok);
    EXPECT_EQ(local.hits.size(), 1U);
    EXPECT_EQ(sinks[1].frames.size(), 1U);
    EXPECT_EQ(sinks[2].frames.size(), 1U);
    EXPECT_TRUE(sinks[0].frames.empty());

    // Simulate physical loop: same broadcast arrives back on Port 1 within dedup window.
    clk.now_ms = 5020U;
    ASSERT_EQ(router.feed_bytes(1U, bcast), odx::Status::Ok);
    EXPECT_EQ(router.stats().frames_dropped_loop, 1U);
    EXPECT_EQ(sinks[2].frames.size(), 1U);

    // After dedup window expiry (> 50 ms), identical frame is accepted again.
    clk.now_ms = 5100U;
    ASSERT_EQ(router.feed_bytes(1U, bcast), odx::Status::Ok);
    EXPECT_EQ(sinks[0].frames.size(), 1U);
    EXPECT_EQ(sinks[2].frames.size(), 2U);
}

TEST(RouterCpp, MtuGuardBadFramesResyncAndRingWrap) {
    odx::Router<3U, 4U, 256U> router;
    std::array<PortSink, 3U> sinks{};
    ASSERT_EQ(router.configure_port(0U, ODX_CHANNEL_PIPE, 256U, record_port_tx, &sinks[0]), odx::Status::Ok);
    ASSERT_EQ(router.configure_port(1U, ODX_CHANNEL_PIPE, 256U, record_port_tx, &sinks[1]), odx::Status::Ok);
    ASSERT_EQ(router.configure_port(2U, ODX_CHANNEL_PIPE, 96U, record_port_tx, &sinks[2]), odx::Status::Ok);
    ASSERT_EQ(router.init(1U), odx::Status::Ok);
    ASSERT_EQ(router.add_static_route(4U, 2U), odx::Status::Ok);
    ASSERT_EQ(router.add_static_route(5U, 1U), odx::Status::Ok);

    // Egress MTU violation (140 B frame onto 96 B port).
    std::vector<uint8_t> big_payload(110U, 0x5AU);
    auto oversized = make_frame(100U, 4U, true, 30U, ODX_MSG_BUF_SINGLE, big_payload, 256U);
    ASSERT_EQ(router.feed_bytes(0U, oversized), odx::Status::Ok);
    EXPECT_TRUE(sinks[2].frames.empty());
    EXPECT_EQ(router.stats().frames_dropped_mtu, 1U);

    // Frame with valid CRC but illegal dst_node_id == 0 must be rejected and not learned.
    auto bad_dst = make_frame(88U, 7U, true, 31U, ODX_MSG_HEARTBEAT, {0x01U}, 256U);
    odx_le_write_u16(bad_dst.data() + ODX_HDR_SIZE + 1U, 0U);
    const size_t crc_span = bad_dst.size() - ODX_CRC_SIZE;
    odx_le_write_u32(bad_dst.data() + crc_span, odx_crc_compute(ODX_CRC32C, bad_dst.data(), crc_span));
    ASSERT_EQ(router.feed_bytes(0U, bad_dst), odx::Status::Ok);
    EXPECT_EQ(router.stats().frames_dropped_bad_frame, 1U);
    uint8_t dummy_port = 0U;
    EXPECT_EQ(router.lookup(88U, &dummy_port), odx::Status::OutOfRange);

    // Advance Bip-Buffer offset near ring end, prepend garbage + corrupted frame, then wrap valid
    // frames.
    std::vector<uint8_t> pad_frame =
        make_frame(100U, 5U, true, 32U, ODX_MSG_HEARTBEAT, std::vector<uint8_t>(160U, 0x33U), 256U);
    ASSERT_EQ(router.feed_bytes(0U, pad_frame), odx::Status::Ok);

    std::vector<uint8_t> stream;
    stream.push_back(0x00U);
    stream.push_back(0x4FU);
    stream.push_back(0x99U);
    auto bad_crc = make_frame(100U, 5U, true, 33U, ODX_MSG_HEARTBEAT, {0x10U}, 256U);
    bad_crc.back() ^= 0x55U;
    stream.insert(stream.end(), bad_crc.begin(), bad_crc.end());

    auto wrap1 = make_frame(100U, 5U, true, 34U, ODX_MSG_CMD_EXEC, std::vector<uint8_t>(90U, 0x77U), 256U);
    auto wrap2 = make_frame(100U, 5U, true, 35U, ODX_MSG_CMD_EXEC, std::vector<uint8_t>(40U, 0x88U), 256U);
    stream.insert(stream.end(), wrap1.begin(), wrap1.end());
    stream.insert(stream.end(), wrap2.begin(), wrap2.end());

    // Feed chunked bytes to force partial header + wrapped frame linearization across ring wrap.
    for (size_t off = 0U; off < stream.size(); off += 13U) {
        size_t chunk = std::min<size_t>(13U, stream.size() - off);
        ASSERT_EQ(router.feed_bytes(0U, std::span<const uint8_t>(stream.data() + off, chunk)), odx::Status::Ok);
    }

    ASSERT_EQ(sinks[1].frames.size(), 3U);
    EXPECT_EQ(sinks[1].frames[0], pad_frame);
    EXPECT_EQ(sinks[1].frames[1], wrap1);
    EXPECT_EQ(sinks[1].frames[2], wrap2);
    EXPECT_GE(router.stats().frames_dropped_bad_crc, 1U);
}

TEST(RouterCpp, UnknownDropFloodLruEvictionAndUplink) {
    odx::Router<3U, 2U, 256U> router;
    std::array<PortSink, 3U> sinks{};
    LocalRecorder local{};
    MonotonicClock clk{100U};

    ASSERT_EQ(router.configure_port(0U, ODX_CHANNEL_PIPE, 256U, record_port_tx, &sinks[0]), odx::Status::Ok);
    ASSERT_EQ(router.configure_port(1U, ODX_CHANNEL_PIPE, 256U, record_port_tx, &sinks[1]), odx::Status::Ok);
    ASSERT_EQ(router.configure_port(2U, ODX_CHANNEL_PIPE, 256U, record_port_tx, &sinks[2]), odx::Status::Ok);
    ASSERT_EQ(router.init(1U, record_local_rx, &local, false, read_mock_clock, &clk, true, 0U, 0U), odx::Status::Ok);

    // Unknown unicast dropped when flood_unknown == false.
    ASSERT_EQ(router.feed_bytes(1U, make_frame(11U, 99U, true, 1U, ODX_MSG_HEARTBEAT, {}, 256U)), odx::Status::Ok);
    EXPECT_EQ(router.stats().frames_dropped_unknown, 1U);

    // Unaddressed frame goes locally AND forwards to default uplink (port 0).
    auto unaddr = make_frame(12U, 0U, false, 2U, ODX_MSG_HEARTBEAT, {0x01U, 0x02U}, 256U);
    clk.now_ms = 200U;
    ASSERT_EQ(router.feed_bytes(2U, unaddr), odx::Status::Ok);
    ASSERT_EQ(local.hits.size(), 1U);
    EXPECT_EQ(local.hits[0].dst_node_id, 0U);
    ASSERT_EQ(sinks[0].frames.size(), 1U);
    EXPECT_EQ(sinks[0].frames[0], unaddr);

    // Unaddressed arriving ON the uplink port itself is delivered locally without looping back out
    // uplink.
    clk.now_ms = 250U;
    auto on_uplink = make_frame(12U, 0U, false, 3U, ODX_MSG_HEARTBEAT, {0x03U}, 256U);
    ASSERT_EQ(router.feed_bytes(0U, on_uplink), odx::Status::Ok);
    EXPECT_EQ(sinks[0].frames.size(), 1U);

    // Adding a 3rd source (node 13) in a 2-slot table evicts oldest dynamic node 11.
    clk.now_ms = 300U;
    ASSERT_EQ(router.feed_bytes(1U, make_frame(13U, 1U, true, 4U, ODX_MSG_HEARTBEAT, {}, 256U)), odx::Status::Ok);
    uint8_t out_port = 0U;
    EXPECT_EQ(router.lookup(11U, &out_port), odx::Status::OutOfRange);
    ASSERT_EQ(router.lookup(12U, &out_port), odx::Status::Ok);
    EXPECT_EQ(out_port, 0U);
    ASSERT_EQ(router.lookup(13U, &out_port), odx::Status::Ok);
    EXPECT_EQ(out_port, 1U);
    EXPECT_EQ(router.stats().routes_evicted, 1U);

    // Pinning 2 static routes fills the table; further dynamic arrivals fail safely without
    // evicting static entries.
    ASSERT_EQ(router.add_static_route(20U, 1U), odx::Status::Ok);
    ASSERT_EQ(router.add_static_route(21U, 2U), odx::Status::Ok);
    EXPECT_EQ(router.add_static_route(22U, 0U), odx::Status::TooLarge);
    ASSERT_EQ(router.feed_bytes(0U, make_frame(30U, 21U, true, 5U, ODX_MSG_HEARTBEAT, {}, 256U)), odx::Status::Ok);
    EXPECT_EQ(router.lookup(30U, &out_port), odx::Status::OutOfRange);
    ASSERT_EQ(router.lookup(21U, &out_port), odx::Status::Ok);
    EXPECT_EQ(out_port, 2U);
}

TEST(RouterCpp, CustomCrcFloodUnknownAndGuards) {
    odx::Router<2U, 4U, 128U> router;
    std::array<PortSink, 2U> sinks{};
    ASSERT_EQ(router.configure_port(0U, ODX_CHANNEL_DGRAM, 128U, record_port_tx, &sinks[0], custom_port_crc),
              odx::Status::Ok);
    ASSERT_EQ(router.configure_port(1U, ODX_CHANNEL_DGRAM, 128U, record_port_tx, &sinks[1], custom_port_crc),
              odx::Status::Ok);
    ASSERT_EQ(router.init(ODX_NODE_ID_ANY, nullptr, nullptr, true), odx::Status::Ok);

    // Advance port 0 Bip-Buffer offset then feed a wrapped custom-CRC unknown-unicast frame.
    auto warm = make_frame(50U, 60U, true, 1U, ODX_MSG_TELEMETRY_BATCH, std::vector<uint8_t>(64U, 0x12U), 128U,
                           custom_port_crc, ODX_CHANNEL_DGRAM);
    auto wrap = make_frame(50U, 61U, true, 2U, ODX_MSG_TELEMETRY_BATCH, std::vector<uint8_t>(48U, 0x34U), 128U,
                           custom_port_crc, ODX_CHANNEL_DGRAM);
    ASSERT_EQ(router.feed_bytes(0U, warm), odx::Status::Ok);
    ASSERT_EQ(router.feed_bytes(0U, wrap), odx::Status::Ok);
    ASSERT_EQ(sinks[1].frames.size(), 2U);
    EXPECT_EQ(sinks[1].frames[0], warm);
    EXPECT_EQ(sinks[1].frames[1], wrap);

    // Ring recovers cleanly from partial bad frame + noise burst without wedging.
    auto big = make_frame(50U, 62U, true, 3U, ODX_MSG_TELEMETRY_BATCH, std::vector<uint8_t>(80U, 0x55U), 128U,
                          custom_port_crc, ODX_CHANNEL_DGRAM);
    ASSERT_EQ(router.feed_bytes(1U, std::span<const uint8_t>(big.data(), 80U)), odx::Status::Ok);
    std::vector<uint8_t> noise(200U, 0xAAU);
    EXPECT_EQ(router.feed_bytes(1U, noise), odx::Status::Ok);
    ASSERT_EQ(router.feed_bytes(1U, big), odx::Status::Ok);
    ASSERT_EQ(sinks[0].frames.size(), 1U);
    EXPECT_EQ(sinks[0].frames[0], big);
    EXPECT_EQ(router.feed_bytes(9U, noise), odx::Status::InvalidArg);
    EXPECT_EQ(odx_router_feed_bytes(router.raw(), 0U, nullptr, 4U), ODX_ERR_INVALID_ARG);
    EXPECT_EQ(odx_router_init(nullptr, nullptr), ODX_ERR_INVALID_ARG);
}

TEST(RouterCpp, ReentrantSamePortFeedAndStallRecovery) {
    struct ReentrantCtx {
        odx::Router<2U, 4U, 256U> *router = nullptr;
        std::vector<uint8_t> chained;
        size_t local_count = 0U;
        odx::Status overflow_st = odx::Status::Ok;
    };
    odx::Router<2U, 4U, 256U> router;
    std::array<PortSink, 2U> sinks{};
    MonotonicClock clk{1000U};
    ReentrantCtx rctx{&router, make_frame(2U, 100U, true, 99U, ODX_MSG_ACK, {0x5AU}, 256U), 0U, odx::Status::Ok};

    auto on_local = [](void *ctx, uint8_t ingress, const odx_hdr_t *hdr, uint16_t dst, const uint8_t *, size_t) {
        auto *rc = static_cast<ReentrantCtx *>(ctx);
        rc->local_count++;
        if ((dst == 1U) && (hdr->node_id == 2U)) {
            std::vector<uint8_t> too_big(250U, 0x77U);
            rc->overflow_st = rc->router->feed_bytes(ingress, too_big);
            EXPECT_EQ(rc->router->feed_bytes(ingress, rc->chained), odx::Status::Ok);
        }
    };

    ASSERT_EQ(router.configure_port(0U, ODX_CHANNEL_PIPE, 256U, record_port_tx, &sinks[0]), odx::Status::Ok);
    ASSERT_EQ(router.configure_port(1U, ODX_CHANNEL_PIPE, 256U, record_port_tx, &sinks[1]), odx::Status::Ok);
    ASSERT_EQ(router.init(1U, on_local, &rctx, false, read_mock_clock, &clk), odx::Status::Ok);
    ASSERT_EQ(router.add_static_route(100U, 0U), odx::Status::Ok);

    ASSERT_EQ(router.feed_bytes(1U, make_frame(2U, 1U, true, 98U, ODX_MSG_HEARTBEAT, {}, 256U)), odx::Status::Ok);
    EXPECT_EQ(rctx.local_count, 1U);
    EXPECT_EQ(rctx.overflow_st, odx::Status::BufferTooSmall);
    ASSERT_EQ(sinks[0].frames.size(), 1U);
    EXPECT_EQ(sinks[0].frames[0], rctx.chained);

    // Feed a truncated 60-byte frame (first 24 bytes only), then let the 500 ms stall timer expire.
    auto stalled = make_frame(2U, 100U, true, 100U, ODX_MSG_CMD_EXEC, std::vector<uint8_t>(30U, 0x3CU), 256U);
    ASSERT_EQ(router.feed_bytes(1U, std::span<const uint8_t>(stalled.data(), ODX_HDR_SIZE)), odx::Status::Ok);
    clk.now_ms = 1500U;
    ASSERT_EQ(router.poll(1500U), odx::Status::Ok);
    EXPECT_GE(router.stats().frames_dropped_bad_frame, 1U);

    // Next short frame must route immediately without being swallowed by the timed-out partial
    // header.
    auto fresh = make_frame(2U, 100U, true, 101U, ODX_MSG_HEARTBEAT, {0x01U, 0x02U}, 256U);
    ASSERT_EQ(router.feed_bytes(1U, fresh), odx::Status::Ok);
    ASSERT_EQ(sinks[0].frames.size(), 2U);
    EXPECT_EQ(sinks[0].frames[1], fresh);
}

TEST(RouterCpp, HeterogeneousChannelModeFiltering) {
    odx::Router<3U, 4U, 256U> router;
    std::array<PortSink, 3U> sinks{};
    ASSERT_EQ(router.configure_port(0U, ODX_CHANNEL_UNIFIED, 256U, record_port_tx, &sinks[0]), odx::Status::Ok);
    ASSERT_EQ(router.configure_port(1U, ODX_CHANNEL_DGRAM, 256U, record_port_tx, &sinks[1]), odx::Status::Ok);
    ASSERT_EQ(router.configure_port(2U, ODX_CHANNEL_PIPE, 256U, record_port_tx, &sinks[2]), odx::Status::Ok);
    ASSERT_EQ(router.init(1U), odx::Status::Ok);

    auto dgram_bcast = make_frame(10U, ODX_NODE_ID_BROADCAST, true, 1U, ODX_MSG_TELEMETRY_BATCH, {0x11U, 0x22U}, 256U,
                                  nullptr, ODX_CHANNEL_DGRAM);
    auto pipe_bcast = make_frame(10U, ODX_NODE_ID_BROADCAST, true, 2U, ODX_MSG_CMD_EXEC, {0x33U, 0x44U}, 256U, nullptr,
                                 ODX_CHANNEL_PIPE);
    ASSERT_EQ(router.feed_bytes(0U, dgram_bcast), odx::Status::Ok);
    ASSERT_EQ(router.feed_bytes(0U, pipe_bcast), odx::Status::Ok);

    ASSERT_EQ(sinks[1].frames.size(), 1U);
    EXPECT_EQ(sinks[1].frames[0], dgram_bcast);
    ASSERT_EQ(sinks[2].frames.size(), 1U);
    EXPECT_EQ(sinks[2].frames[0], pipe_bcast);
    EXPECT_EQ(router.stats().frames_dropped_mtu, 0U);
}

} // namespace
