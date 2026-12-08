/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include "ordatrix/ordatrix.hpp"
#include "mock_io.h"

#include <array>
#include <cstring>
#include <limits>
#include <vector>

namespace {

struct ParamSample {
    uint32_t seq;
    float value;
    double precise;

    ODX_FIELDS(ParamSample, odx::field<1>("seq", &ParamSample::seq), odx::field<2>("value", &ParamSample::value),
               odx::field<3>("precise", &ParamSample::precise))
};

struct BigSchemaSample {
    std::array<uint8_t, 512> block;

    ODX_FIELDS(BigSchemaSample, odx::field<1>("block", &BigSchemaSample::block))
};

struct ParamNode {
    std::array<uint8_t, 470U> big_blob{};
    uint32_t cmd_calls = 0U;
    uint16_t last_cmd_len = 0U;

    odx::Status on_schema_read(uint16_t sid, std::span<uint8_t> out, uint16_t &out_len) {
        if (sid == 0x9001U) {
            if (out.size() < big_blob.size()) { return odx::Status::BufferTooSmall; }
            odx::CborEncoder enc(out);
            odx::Status st = enc.write_bytes(std::span<const uint8_t>(big_blob.data(), 470U));
            if (!odx::ok(st)) { return st; }
            out_len = static_cast<uint16_t>(enc.encoded().size());
            return odx::Status::Ok;
        }
        return odx::SchemaDef<ParamSample>{}.encode_cbor(out, out_len);
    }

    odx::Status on_cmd_exec(uint16_t, std::span<const uint8_t> p) {
        cmd_calls++;
        last_cmd_len = static_cast<uint16_t>(p.size());
        return odx::Status::Ok;
    }

    odx::Status on_cmd_prepare(uint16_t, std::span<const uint8_t>) { return odx::Status::Ok; }
    odx::Status on_cmd_commit(uint16_t) { return odx::Status::Ok; }
};

struct ParamHost {
    uint32_t telemetry_calls = 0U;
    uint16_t last_telemetry_len = 0U;
    std::vector<uint8_t> last_telemetry{};
    uint32_t schema_calls = 0U;
    uint16_t last_schema_len = 0U;

    void on_telemetry(const odx_hdr_t &, std::span<const uint8_t> rec) {
        telemetry_calls++;
        last_telemetry_len = static_cast<uint16_t>(rec.size());
        last_telemetry.assign(rec.begin(), rec.end());
    }

    void on_schema_resp(const odx_hdr_t &, std::span<const uint8_t> payload) {
        schema_calls++;
        last_schema_len = static_cast<uint16_t>(payload.size());
    }
};

/* 1. Parameterized CBOR uint64 boundary tests */
class CborUintBoundaryTest : public ::testing::TestWithParam<uint64_t> {};

TEST_P(CborUintBoundaryTest, RoundTrip) {
    const uint64_t v = GetParam();
    std::array<uint8_t, 16> buf{};
    odx::CborEncoder enc(buf);
    ASSERT_EQ(enc.write_uint(v), odx::Status::Ok);
    EXPECT_EQ(odx::validate_cbor(enc.encoded()), odx::Status::Ok);

    odx::CborDecoder dec(enc.encoded());
    uint64_t out = 0ULL;
    ASSERT_EQ(dec.read_uint(out), odx::Status::Ok);
    EXPECT_EQ(out, v);
    EXPECT_EQ(dec.remaining(), 0U);
}

INSTANTIATE_TEST_SUITE_P(Boundaries, CborUintBoundaryTest,
                         ::testing::Values(0ULL, 23ULL, 24ULL, 255ULL, 256ULL, 65535ULL, 65536ULL, 0xFFFFFFFFULL,
                                           0x100000000ULL, std::numeric_limits<uint64_t>::max()));

/* 2. Parameterized CBOR signed int64 boundary tests */
class CborNegIntBoundaryTest : public ::testing::TestWithParam<int64_t> {};

TEST_P(CborNegIntBoundaryTest, RoundTrip) {
    const int64_t v = GetParam();
    std::array<uint8_t, 16> buf{};
    odx::CborEncoder enc(buf);
    ASSERT_EQ(enc.write_int(v), odx::Status::Ok);
    EXPECT_EQ(odx::validate_cbor(enc.encoded()), odx::Status::Ok);

    odx::CborDecoder dec(enc.encoded());
    int64_t out = 0LL;
    ASSERT_EQ(dec.read_int(out), odx::Status::Ok);
    EXPECT_EQ(out, v);
    EXPECT_EQ(dec.remaining(), 0U);
}

INSTANTIATE_TEST_SUITE_P(NegBoundaries, CborNegIntBoundaryTest,
                         ::testing::Values(-1LL, -24LL, -25LL, -256LL, -257LL, -65536LL, -65537LL, -0x100000000LL,
                                           std::numeric_limits<int64_t>::min()));

/* 3. Parameterized malformed / non-finite raw CBOR sequences */
struct MalformedCase {
    std::vector<uint8_t> bytes;
    odx::Status expected;
};

class CborMalformedTest : public ::testing::TestWithParam<MalformedCase> {};

TEST_P(CborMalformedTest, RejectedByValidator) {
    const auto &tc = GetParam();
    EXPECT_EQ(odx::validate_cbor(tc.bytes), tc.expected);
}

INSTANTIATE_TEST_SUITE_P(
    InvalidInputs, CborMalformedTest,
    ::testing::Values(
        MalformedCase{{}, odx::Status::InvalidArg}, MalformedCase{{0x1CU}, odx::Status::CborSyntax},
        MalformedCase{{0x18U}, odx::Status::CborSyntax}, MalformedCase{{0x19U, 0x01U}, odx::Status::CborSyntax},
        MalformedCase{{0x63U, 'a'}, odx::Status::CborSyntax}, MalformedCase{{0x7FU}, odx::Status::CborSyntax},
        MalformedCase{{0x9FU}, odx::Status::CborSyntax}, MalformedCase{{0xF9U, 0x7EU, 0x00U}, odx::Status::NotFinite},
        MalformedCase{{0xFAU, 0x7FU, 0x80U, 0x00U, 0x00U}, odx::Status::NotFinite},
        MalformedCase{{0xFAU, 0xFFU, 0x80U, 0x00U, 0x00U}, odx::Status::NotFinite},
        MalformedCase{{0xFBU, 0x7FU, 0xF8U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U}, odx::Status::NotFinite}));

/* 4. Parameterized NaN / +Inf / -Inf filtering across C++ helpers & struct binders */
struct NonFiniteParam {
    float f32;
    uint32_t f32_bits;
    double f64;
    uint64_t f64_bits;
};

class NonFiniteCppApiTest : public ::testing::TestWithParam<NonFiniteParam> {};

TEST_P(NonFiniteCppApiTest, RejectedEverywhere) {
    const auto &p = GetParam();
    EXPECT_FALSE(odx::is_finite(p.f32));
    EXPECT_FALSE(odx::is_finite(p.f64));

    std::array<uint8_t, 64> buf{};
    odx::CborEncoder enc(buf);
    EXPECT_EQ(enc.write_f32(p.f32), odx::Status::NotFinite);
    EXPECT_EQ(enc.write_f64(p.f64), odx::Status::NotFinite);

    std::array<uint8_t, 5> raw_f32{
        {0xFAU, static_cast<uint8_t>((p.f32_bits >> 24U) & 0xFFU), static_cast<uint8_t>((p.f32_bits >> 16U) & 0xFFU),
         static_cast<uint8_t>((p.f32_bits >> 8U) & 0xFFU), static_cast<uint8_t>(p.f32_bits & 0xFFU)}};
    odx::CborDecoder dec_f32(raw_f32);
    float f_out = 0.0F;
    EXPECT_EQ(dec_f32.read_f32(f_out), odx::Status::NotFinite);

    std::array<uint8_t, 9> raw_f64{
        {0xFBU, static_cast<uint8_t>((p.f64_bits >> 56U) & 0xFFU), static_cast<uint8_t>((p.f64_bits >> 48U) & 0xFFU),
         static_cast<uint8_t>((p.f64_bits >> 40U) & 0xFFU), static_cast<uint8_t>((p.f64_bits >> 32U) & 0xFFU),
         static_cast<uint8_t>((p.f64_bits >> 24U) & 0xFFU), static_cast<uint8_t>((p.f64_bits >> 16U) & 0xFFU),
         static_cast<uint8_t>((p.f64_bits >> 8U) & 0xFFU), static_cast<uint8_t>(p.f64_bits & 0xFFU)}};
    odx::CborDecoder dec_f64(raw_f64);
    double d_out = 0.0;
    EXPECT_EQ(dec_f64.read_f64(d_out), odx::Status::NotFinite);

    ParamSample bad_s{1U, p.f32, 1.0};
    EXPECT_EQ(odx::pack_record(bad_s, buf), odx::Status::NotFinite);

    std::array<uint8_t, odx::wire_size_v<ParamSample>> wire{};
    ParamSample good{1U, 1.5F, 2.5};
    ASSERT_EQ(odx::pack_record(good, wire), odx::Status::Ok);
    odx_le_write_u32(wire.data() + 4U, p.f32_bits);
    ParamSample unpacked{};
    EXPECT_EQ(odx::unpack_record<ParamSample>(wire, unpacked), odx::Status::NotFinite);

    odx::CborEncoder map_enc(buf);
    ASSERT_EQ(map_enc.write_map(1U), odx::Status::Ok);
    ASSERT_EQ(map_enc.write_text("value"), odx::Status::Ok);
    ASSERT_GE(buf.size(), map_enc.encoded().size() + raw_f32.size());
    size_t pos = map_enc.encoded().size();
    std::memcpy(buf.data() + pos, raw_f32.data(), raw_f32.size());
    EXPECT_EQ(odx::decode_cbor<ParamSample>(std::span<const uint8_t>(buf.data(), pos + raw_f32.size()), unpacked),
              odx::Status::NotFinite);
}

INSTANTIATE_TEST_SUITE_P(
    IeeeNonFinite, NonFiniteCppApiTest,
    ::testing::Values(NonFiniteParam{std::numeric_limits<float>::quiet_NaN(), 0x7FC00000U,
                                     std::numeric_limits<double>::quiet_NaN(), 0x7FF8000000000000ULL},
                      NonFiniteParam{std::numeric_limits<float>::signaling_NaN(), 0x7FA00001U,
                                     std::numeric_limits<double>::signaling_NaN(), 0x7FF0000000000001ULL},
                      NonFiniteParam{std::numeric_limits<float>::infinity(), 0x7F800000U,
                                     std::numeric_limits<double>::infinity(), 0x7FF0000000000000ULL},
                      NonFiniteParam{-std::numeric_limits<float>::infinity(), 0xFF800000U,
                                     -std::numeric_limits<double>::infinity(), 0xFFF0000000000000ULL}));

/* 5. Parameterized DGRAM and PIPE frame size sweeps */
class FrameSizeSweepTest : public ::testing::TestWithParam<uint16_t> {};

TEST_P(FrameSizeSweepTest, DgramAndPipeMtuBoundaries) {
    const uint16_t sz = GetParam();
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);

    ParamNode nh{};
    ParamHost hh{};
    odx::DgramStream<4096U> tx_stream{};
    odx::DgramStream<4096U> rx_stream{};
    ASSERT_EQ(tx_stream.tx.init(bus.dgram_io_a, &bus.ctx_a, 1U, 0xAABB0001U, 500U, 0U), odx::Status::Ok);
    ASSERT_EQ(rx_stream.rx.init(hh, 1U), odx::Status::Ok);

    std::vector<uint8_t> rec(sz);
    for (uint16_t i = 0U; i < sz; ++i) {
        rec[i] = static_cast<uint8_t>(i ^ 0x5AU);
    }
    odx::Status push_st = tx_stream.tx.push(0x2001U, 100U, rec);
    if (sz == 0U) {
        EXPECT_EQ(push_st, odx::Status::InvalidArg);
    } else {
        ASSERT_EQ(push_st, odx::Status::Ok);
        ASSERT_EQ(tx_stream.tx.flush(), odx::Status::Ok);

        std::array<uint8_t, ODX_DEFAULT_FRAME_SIZE> dgram{};
        uint16_t dlen = 0U;
        bool overflowed = false;
        while (odx_mock_dgram_pop(&bus.dgram_a_to_b, dgram.data(), &dlen)) {
            odx::Status st = rx_stream.rx.feed(std::span<const uint8_t>(dgram.data(), dlen), 101U);
            if (st == odx::Status::BufferTooSmall) { overflowed = true; }
        }
        if (sz <= 4096U) {
            EXPECT_FALSE(overflowed);
            EXPECT_EQ(hh.telemetry_calls, 1U);
            EXPECT_EQ(hh.last_telemetry, rec);
        } else {
            EXPECT_TRUE(overflowed);
            EXPECT_EQ(hh.telemetry_calls, 0U);
        }
    }

    /* PIPE command payload MTU check */
    odx::Session<4096U, 4096U> node_pipe{};
    odx::Session<4096U, 4096U> host_pipe{};
    ASSERT_EQ(node_pipe.init(bus.pipe_io_a, &bus.ctx_a, nh, 1U, 0xAABB0002U, 2U), odx::Status::Ok);
    ASSERT_EQ(host_pipe.init(bus.pipe_io_b, &bus.ctx_b, hh, 2U, 0xCCDD0002U, 1U), odx::Status::Ok);

    /* Wrap as CBOR bstr when sz >= 3 */
    std::vector<uint8_t> cbor(sz, 0U);
    if (sz < 24U) {
        cbor.resize(sz);
        if (sz >= 1U) { cbor[0] = static_cast<uint8_t>(0x40U | static_cast<uint8_t>(sz - 1U)); }
    } else {
        uint16_t body = static_cast<uint16_t>(sz - 3U);
        cbor[0] = 0x59U;
        cbor[1] = static_cast<uint8_t>(body >> 8U);
        cbor[2] = static_cast<uint8_t>(body & 0xFFU);
    }
    odx::Status est = host_pipe.send_cmd_exec(0x0001U, cbor);
    if (sz > ODX_DEFAULT_MAX_PAYLOAD) {
        EXPECT_EQ(est, odx::Status::MtuExceeded);
    } else {
        EXPECT_EQ(est, odx::Status::Ok);
        std::array<uint8_t, ODX_DEFAULT_FRAME_SIZE> fbuf{};
        size_t got = odx_mock_pipe_pop(&bus.pipe_b_to_a, fbuf.data(), fbuf.size());
        EXPECT_EQ(got, static_cast<size_t>(ODX_ENVELOPE_OVERHEAD) + sz);
        EXPECT_EQ(node_pipe.feed(std::span<const uint8_t>(fbuf.data(), got)), odx::Status::Ok);
        EXPECT_EQ(nh.cmd_calls, 1U);
        EXPECT_EQ(nh.last_cmd_len, sz);
    }
}

INSTANTIATE_TEST_SUITE_P(Sizes, FrameSizeSweepTest,
                         ::testing::Values(0U, 1U, 16U, 472U, 473U, 480U, 484U, 485U, 512U, 1432U, 4096U, 5000U));

/* 6. Parameterized partial send_bytes delivery chunk size sweep */
struct ParamTxnRecorder {
    odx::CmdResult *res{};
    bool *done{};
    void operator()(const odx::CmdResult &r) const {
        *res = r;
        *done = true;
    }
};

class PartialPipeChunkTest : public ::testing::TestWithParam<uint16_t> {};

TEST_P(PartialPipeChunkTest, DeliversAcrossChunkedPipe) {
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    bus.pipe_a_to_b.max_send_chunk = GetParam();
    bus.pipe_b_to_a.max_send_chunk = GetParam();

    ParamNode nh{};
    ParamHost hh{};
    odx::Session<4096U, 4096U> node_pipe{};
    odx::Session<4096U, 4096U> host_pipe{};
    ASSERT_EQ(node_pipe.init(bus.pipe_io_a, &bus.ctx_a, nh, 1U, 0x10101010U, 2U), odx::Status::Ok);
    ASSERT_EQ(host_pipe.init(bus.pipe_io_b, &bus.ctx_b, hh, 2U, 0x20202020U, 1U), odx::Status::Ok);

    ASSERT_EQ(host_pipe.send_schema_req(0x9001U), odx::Status::Ok);

    bool sbo_done = false;
    odx::CmdResult sbo_res{};
    ASSERT_EQ(host_pipe.exec_critical(0x0042U, ParamTxnRecorder{&sbo_res, &sbo_done}, 1000U), odx::Status::Ok);

    std::array<uint8_t, 512> tmp{};
    for (int step = 0; step < 4096; ++step) {
        (void)node_pipe.poll(bus.now_ms);
        (void)host_pipe.poll(bus.now_ms);
        size_t n1 = odx_mock_pipe_pop(&bus.pipe_a_to_b, tmp.data(), tmp.size());
        if (n1 > 0U) { ASSERT_EQ(host_pipe.feed(std::span<const uint8_t>(tmp.data(), n1)), odx::Status::Ok); }
        size_t n2 = odx_mock_pipe_pop(&bus.pipe_b_to_a, tmp.data(), tmp.size());
        if (n2 > 0U) { ASSERT_EQ(node_pipe.feed(std::span<const uint8_t>(tmp.data(), n2)), odx::Status::Ok); }
        if ((hh.schema_calls == 1U) && sbo_done) { break; }
    }

    EXPECT_EQ(hh.schema_calls, 1U);
    EXPECT_EQ(hh.last_schema_len, 473U);
    EXPECT_TRUE(sbo_done);
    EXPECT_TRUE(sbo_res.ok());
}

INSTANTIATE_TEST_SUITE_P(ChunkSizes, PartialPipeChunkTest, ::testing::Values(1U, 3U, 7U, 17U, 64U, 512U, 1460U));

} /* namespace */
