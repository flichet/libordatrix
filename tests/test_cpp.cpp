/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include "ordatrix/ordatrix.hpp"
#include "mock_io.h"

#include <array>
#include <cstring>
#include <limits>
#include <type_traits>

struct ExternalCStyle {
    uint16_t code;
    int32_t offset;
};

ODX_DESCRIBE_STRUCT(ExternalCStyle, odx::field<1>("code", &ExternalCStyle::code),
                    odx::field<2>("offset", &ExternalCStyle::offset));

namespace {
struct MotorSample {
    uint32_t counter;
    float val;
    double energy;
    uint16_t status;
    std::array<uint8_t, 4> tag;
    ODX_FIELDS(MotorSample, odx::field<1>("counter", &MotorSample::counter), odx::field<2>("val", &MotorSample::val),
               odx::field<3>("energy", &MotorSample::energy),
               odx::field<4>("status", &MotorSample::status, odx::FieldType::Bitmask),
               odx::field<5>("tag", &MotorSample::tag))
};
static_assert(std::is_aggregate_v<MotorSample>);
static_assert(std::is_trivially_copyable_v<MotorSample>);
struct PidGain {
    float kp;
    float ki;
    bool enabled;
    std::array<char, 16> mode;
    ODX_FIELDS(PidGain, odx::field<1>("kp", &PidGain::kp), odx::field<2>("ki", &PidGain::ki),
               odx::field<3>("enabled", &PidGain::enabled), odx::field<4>("mode", &PidGain::mode))
};
struct SystemCmd {
    uint8_t axis;
    PidGain pid;
    std::array<uint8_t, 3> key;
    ODX_FIELDS(SystemCmd, odx::field<1>("axis", &SystemCmd::axis), odx::field<2>("pid", &SystemCmd::pid),
               odx::field<3>("key", &SystemCmd::key))
};
struct NodeHandler {
    odx::SchemaDef<MotorSample> motor_schema{};
    uint32_t commit_cnt = 0U;
    uint32_t blob_len = 0U;
    uint32_t blob_crc = 0U;
    PidGain last_pid{};
    SystemCmd last_sys_cmd{};
    std::array<uint8_t, 4096U> blob_dst{};
    odx::Status on_schema_read(uint16_t sid, std::span<uint8_t> out, uint16_t &out_len) {
        if (sid != motor_schema.schema_id) { return odx::Status::SchemaUnknown; }
        return motor_schema.encode_cbor(out, out_len);
    }

    odx::Status on_cmd_exec(uint16_t cmd, std::span<const uint8_t> p) {
        if (cmd == 0xBAD1U) { return odx::Status::Rejected; }
        if ((cmd == 0x0050U) && !p.empty()) { return odx::decode_cbor(p, last_pid); }
        return odx::Status::Ok;
    }

    odx::Status on_cmd_prepare(uint16_t cmd, std::span<const uint8_t> p) {
        if (cmd == 0xBAD2U) { return odx::Status::Rejected; }
        if ((cmd == 0x0051U) && !p.empty()) { return odx::decode_cbor(p, last_sys_cmd); }
        return odx::Status::Ok;
    }

    odx::Status on_cmd_commit(uint16_t) {
        commit_cnt++;
        return odx::Status::Ok;
    }

    odx::Status on_blob_start(uint16_t, uint32_t total_size, uint32_t) {
        if (total_size > blob_dst.size()) { return odx::Status::BufferTooSmall; }
        blob_len = 0U;
        return odx::Status::Ok;
    }

    odx::Status on_blob_chunk(uint32_t offset, std::span<const uint8_t> data) {
        std::memcpy(blob_dst.data() + offset, data.data(), data.size());
        blob_len += static_cast<uint32_t>(data.size());
        return odx::Status::Ok;
    }

    odx::Status on_blob_finish(uint16_t, uint32_t, uint32_t actual_crc) {
        blob_crc = actual_crc;
        return odx::Status::Ok;
    }
};

struct HostHandler {
    odx::SchemaView schema_view{};
    bool has_schema = false;
    uint32_t telemetry_cnt = 0U;
    MotorSample last_sample{};
    uint8_t last_resp = 0U;
    uint64_t prepare_token = 0ULL;

    void on_schema_resp(const odx_hdr_t &, std::span<const uint8_t> payload) {
        has_schema = odx::ok(schema_view.decode(payload));
    }

    void on_telemetry(const odx_hdr_t &hdr, std::span<const uint8_t> rec) {
        if (has_schema && (hdr.schema_or_cmd == odx::schema_id_v<MotorSample>)) {
            if (odx::ok(odx::unpack_record<MotorSample>(rec, last_sample))) { telemetry_cnt++; }
        }
    }

    void on_response(const odx_hdr_t &hdr, std::span<const uint8_t> payload) {
        last_resp = hdr.msg_type;
        if ((hdr.msg_type == ODX_MSG_CMD_PREPARE_ACK) && (payload.size() == ODX_PREPARE_ACK_PAYLOAD_SZ)) {
            prepare_token = odx_le_read_u64(payload.data());
        }
    }
};

template <size_t RxCap, size_t TxCap>
void pump(odx_mock_bus_t &bus, odx::Session<RxCap, TxCap> &node, odx::Session<RxCap, TxCap> &host) {
    std::array<uint8_t, 2048U> tmp{};
    for (int i = 0; i < 8; ++i) {
        size_t n1 = odx_mock_pipe_pop(&bus.pipe_a_to_b, tmp.data(), tmp.size());
        if (n1 > 0U) { (void)host.feed(std::span<const uint8_t>(tmp.data(), n1)); }
        size_t n2 = odx_mock_pipe_pop(&bus.pipe_b_to_a, tmp.data(), tmp.size());
        if (n2 > 0U) { (void)node.feed(std::span<const uint8_t>(tmp.data(), n2)); }
        (void)node.poll(bus.now_ms);
        (void)host.poll(bus.now_ms);
        if ((n1 == 0U) && (n2 == 0U) && (node.tx_queued() == 0U) && (host.tx_queued() == 0U)) { break; }
    }
}

TEST(CppWrapper, CrcAndFiniteHelpers) {
    const std::array<uint8_t, 9> vec{{'1', '2', '3', '4', '5', '6', '7', '8', '9'}};
    EXPECT_EQ(odx::crc32c(vec), 0xE3069283U);
    EXPECT_TRUE(odx::is_finite(1.0F));
    EXPECT_TRUE(odx::is_finite(2.0));
    EXPECT_FALSE(odx::is_finite(std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(odx::is_finite(std::numeric_limits<double>::infinity()));
}

TEST(CppWrapper, ReflectionAndCborBinding) {
    odx::SchemaDef<MotorSample> sdef{};
    EXPECT_EQ(sdef.rec_size, 22U);
    EXPECT_EQ(sdef.field_count, 5U);
    EXPECT_EQ(sdef.schema_id, odx_schema_compute_id(sdef.desc().rec_size, sdef.desc().fields, sdef.desc().field_count));

    std::array<uint8_t, 64> raw_rec{};
    MotorSample bad_tx{1U, std::numeric_limits<float>::quiet_NaN(), 1.0, 0U, {}};
    EXPECT_EQ(odx::pack_record(bad_tx, raw_rec), odx::Status::NotFinite);

    MotorSample good_tx{42U, 3.25F, 987.5, 0x0102U, {{'A', 'B', 'C', 'D'}}};
    ASSERT_TRUE(odx::ok(odx::pack_record(good_tx, std::span<uint8_t>(raw_rec.data(), sdef.rec_size))));
    MotorSample good_rx{};
    ASSERT_TRUE(
        odx::ok(odx::unpack_record<MotorSample>(std::span<const uint8_t>(raw_rec.data(), sdef.rec_size), good_rx)));
    EXPECT_EQ(good_rx.counter, 42U);
    EXPECT_FLOAT_EQ(good_rx.val, 3.25F);
    EXPECT_DOUBLE_EQ(good_rx.energy, 987.5);
    EXPECT_EQ(good_rx.status, 0x0102U);
    EXPECT_EQ(good_rx.tag, good_tx.tag);

    EXPECT_EQ(odx::unpack_record<MotorSample>(std::span<const uint8_t>(raw_rec.data(), 10U), good_rx),
              odx::Status::BadLength);
    std::array<uint8_t, 22> nan_rec{};
    std::memcpy(nan_rec.data(), raw_rec.data(), 22U);
    odx_le_write_u32(nan_rec.data() + 4U, 0x7FC00000U);
    EXPECT_EQ(odx::unpack_record<MotorSample>(nan_rec, good_rx), odx::Status::NotFinite);
    EXPECT_EQ(good_rx.counter, 42U);

    ExternalCStyle ext_in{9U, -456}, ext_out{};
    std::array<uint8_t, odx::wire_size_v<ExternalCStyle>> ext_wire{};
    ASSERT_TRUE(odx::ok(odx::pack_record(ext_in, ext_wire)));
    ASSERT_TRUE(odx::ok(odx::unpack_record<ExternalCStyle>(ext_wire, ext_out)));
    EXPECT_EQ(ext_out.code, 9U);
    EXPECT_EQ(ext_out.offset, -456);

    SystemCmd cmd_in{3U, {1.5F, 0.25F, true, {"pid_fast"}}, {{0x11U, 0x22U, 0x33U}}};
    SystemCmd cmd_out{};
    std::array<uint8_t, 256> cbuf{};
    size_t clen = 0U;
    ASSERT_TRUE(odx::ok(odx::encode_cbor(cmd_in, cbuf, clen)));
    ASSERT_TRUE(odx::ok(odx::decode_cbor<SystemCmd>(std::span<const uint8_t>(cbuf.data(), clen), cmd_out)));
    EXPECT_EQ(cmd_out.axis, 3U);
    EXPECT_FLOAT_EQ(cmd_out.pid.kp, 1.5F);
    EXPECT_FLOAT_EQ(cmd_out.pid.ki, 0.25F);
    EXPECT_TRUE(cmd_out.pid.enabled);
    EXPECT_STREQ(cmd_out.pid.mode.data(), "pid_fast");
    EXPECT_EQ(cmd_out.key, cmd_in.key);

    odx::CborEncoder enc(cbuf);
    ASSERT_TRUE(odx::ok(enc.write_map(5U)));
    ASSERT_TRUE(odx::ok(enc.write_text("extra_unknown")));
    ASSERT_TRUE(odx::ok(enc.write_uint(77U)));
    ASSERT_TRUE(odx::ok(enc.write_text("kp")));
    ASSERT_TRUE(odx::ok(enc.write_f32(2.0F)));
    ASSERT_TRUE(odx::ok(enc.write_text("ki")));
    ASSERT_TRUE(odx::ok(enc.write_f32(0.5F)));
    ASSERT_TRUE(odx::ok(enc.write_text("enabled")));
    ASSERT_TRUE(odx::ok(enc.write_bool(false)));
    ASSERT_TRUE(odx::ok(enc.write_text("mode")));
    ASSERT_TRUE(odx::ok(enc.write_text("auto")));
    PidGain pid_out{};
    ASSERT_TRUE(odx::ok(odx::decode_cbor<PidGain>(enc.encoded(), pid_out)));
    EXPECT_FLOAT_EQ(pid_out.kp, 2.0F);
    EXPECT_STREQ(pid_out.mode.data(), "auto");

    odx::CborEncoder miss_enc(cbuf);
    ASSERT_TRUE(odx::ok(miss_enc.write_map(1U)));
    ASSERT_TRUE(odx::ok(miss_enc.write_text("axis")));
    ASSERT_TRUE(odx::ok(miss_enc.write_uint(5U)));
    EXPECT_EQ(odx::decode_cbor<SystemCmd>(miss_enc.encoded(), cmd_out), odx::Status::CborMissing);

    odx::CborEncoder bad_int_enc(cbuf);
    ASSERT_TRUE(odx::ok(bad_int_enc.write_map(1U)));
    ASSERT_TRUE(odx::ok(bad_int_enc.write_text("axis")));
    ASSERT_TRUE(odx::ok(bad_int_enc.write_uint(300U)));
    EXPECT_EQ(odx::decode_cbor<SystemCmd>(bad_int_enc.encoded(), cmd_out), odx::Status::CborType);
    EXPECT_EQ(cmd_out.axis, 3U);

    PidGain bad_pid{std::numeric_limits<float>::infinity(), 0.1F, false, {"bad"}};
    EXPECT_EQ(odx::encode_cbor(bad_pid, cbuf, clen), odx::Status::NotFinite);
}

TEST(CppWrapper, EndToEndSessionWorkflow) {
    std::array<uint8_t, 64> cbuf{};
    odx::CborEncoder enc(cbuf);
    ASSERT_TRUE(odx::ok(enc.write_map(1U)));
    ASSERT_TRUE(odx::ok(enc.write_text("k")));
    ASSERT_TRUE(odx::ok(enc.write_f32(2.5F)));
    ASSERT_TRUE(odx::ok(odx::validate_cbor(enc.encoded())));

    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    NodeHandler nh{};
    HostHandler hh{};

    odx::Session<4096U, 4096U> node_pipe{};
    odx::Session<4096U, 4096U> host_pipe{};
    ASSERT_TRUE(odx::ok(node_pipe.init(bus.pipe_io_a, &bus.ctx_a, nh, 1U, 0x11112222U, 2U)));
    ASSERT_TRUE(odx::ok(host_pipe.init(bus.pipe_io_b, &bus.ctx_b, hh, 2U, 0x33334444U, 1U)));

    ASSERT_TRUE(odx::ok(host_pipe.send_schema_req(odx::schema_id_v<MotorSample>)));
    pump(bus, node_pipe, host_pipe);
    ASSERT_TRUE(hh.has_schema);
    EXPECT_EQ(hh.schema_view.desc().schema_id, odx::schema_id_v<MotorSample>);

    odx::DgramStream<2048U> node_dgram{};
    odx::DgramStream<2048U> host_dgram{};
    ASSERT_TRUE(odx::ok(node_dgram.tx.init(bus.dgram_io_a, &bus.ctx_a, 1U, 0x11112222U, 500U, 0U)));
    ASSERT_TRUE(odx::ok(host_dgram.rx.init(hh, 1U)));

    MotorSample s1{7U, 99.5F, 12.25, 0x000FU, {{1U, 2U, 3U, 4U}}};
    host_pipe.set_dst_node_id(1U);
    EXPECT_EQ(host_pipe.dst_node_id(), 1U);
    host_pipe.set_dst_node_id(0U);
    node_dgram.tx.set_dst_node_id(2U);
    EXPECT_EQ(node_dgram.tx.dst_node_id(), 2U);
    host_dgram.rx.set_local_node_id(2U);
    ASSERT_TRUE(odx::ok(node_dgram.tx.push(100U, s1)));
    ASSERT_TRUE(odx::ok(node_dgram.tx.flush()));
    std::array<uint8_t, ODX_DEFAULT_FRAME_SIZE> dgram{};
    uint16_t dlen = 0U;
    while (odx_mock_dgram_pop(&bus.dgram_a_to_b, dgram.data(), &dlen)) {
        (void)host_dgram.rx.feed(std::span<const uint8_t>(dgram.data(), dlen), 110U);
    }
    EXPECT_EQ(hh.telemetry_cnt, 1U);
    EXPECT_FLOAT_EQ(hh.last_sample.val, 99.5F);
    EXPECT_DOUBLE_EQ(hh.last_sample.energy, 12.25);
    EXPECT_EQ(host_dgram.rx.stats().records_ok, 1ULL);

    PidGain pid_cmd{2.25F, 0.5F, true, {"auto"}};
    odx::CmdResult last_res{};
    bool chain_done = false;
    ASSERT_TRUE(odx::ok(host_pipe.exec(
        0x0050U, pid_cmd,
        [&](const odx::CmdResult &r1) {
            last_res = r1;
            SystemCmd sys_cmd{2U, pid_cmd, {{9U, 8U, 7U}}};
            (void)host_pipe.exec_critical(
                0x0051U, sys_cmd,
                [&](const odx::CmdResult &r2) {
                    last_res = r2;
                    chain_done = true;
                },
                500U);
        },
        500U)));
    pump(bus, node_pipe, host_pipe);
    EXPECT_TRUE(chain_done);
    EXPECT_TRUE(last_res.ok());
    EXPECT_EQ(nh.commit_cnt, 1U);
    EXPECT_FLOAT_EQ(nh.last_pid.kp, 2.25F);
    EXPECT_EQ(nh.last_sys_cmd.axis, 2U);
    EXPECT_EQ(nh.last_sys_cmd.key[0], 9U);

    PidGain nan_cmd{std::numeric_limits<float>::quiet_NaN(), 0.1F, false, {"nan"}};
    EXPECT_EQ(host_pipe.exec_critical(0x0051U, nan_cmd), odx::Status::NotFinite);

    std::array<uint8_t, 3000U> blob{};
    for (size_t i = 0U; i < blob.size(); ++i) {
        blob[i] = static_cast<uint8_t>(i & 0xFFU);
    }
    odx::BlobTx btx{};
    ASSERT_TRUE(odx::ok(btx.init(host_pipe, 1U, blob, ODX_BLOB_MAX_CHUNK_DATA)));
    ASSERT_TRUE(odx::ok(btx.send_start()));
    pump(bus, node_pipe, host_pipe);
    while (!btx.all_chunks_sent()) {
        ASSERT_TRUE(odx::ok(btx.send_next_chunk()));
        pump(bus, node_pipe, host_pipe);
    }
    ASSERT_TRUE(odx::ok(btx.send_finish()));
    pump(bus, node_pipe, host_pipe);
    EXPECT_EQ(nh.blob_len, blob.size());
    EXPECT_EQ(nh.blob_crc, odx::crc32c(blob));
}

TEST(CppWrapper, CborHelpersSchemaReadAndErrorPaths) {
    /* All CborEncoder / CborDecoder methods */
    std::array<uint8_t, 128> buf{};
    odx::CborEncoder enc(buf);
    const std::array<uint8_t, 3> raw_b{{1U, 2U, 3U}};
    ASSERT_EQ(enc.write_array(6U), odx::Status::Ok);
    ASSERT_EQ(enc.write_bool(true), odx::Status::Ok);
    ASSERT_EQ(enc.write_null(), odx::Status::Ok);
    ASSERT_EQ(enc.write_bytes(raw_b), odx::Status::Ok);
    ASSERT_EQ(enc.write_text("hi"), odx::Status::Ok);
    ASSERT_EQ(enc.write_f64(6.25), odx::Status::Ok);
    ASSERT_EQ(enc.write_map(1U), odx::Status::Ok);
    ASSERT_EQ(enc.write_text("k"), odx::Status::Ok);
    ASSERT_EQ(enc.write_uint(1U), odx::Status::Ok);

    odx::CborDecoder dec(enc.encoded());
    odx_cbor_type_t tp = ODX_CBOR_TYPE_UINT;
    size_t cnt = 0U;
    bool bval = false;
    std::span<const uint8_t> sp{};
    std::string_view sv{};
    double dval = 0.0;
    EXPECT_EQ(dec.peek_type(tp), odx::Status::Ok);
    EXPECT_EQ(tp, ODX_CBOR_TYPE_ARRAY);
    EXPECT_EQ(dec.read_array(cnt), odx::Status::Ok);
    EXPECT_EQ(cnt, 6U);
    EXPECT_EQ(dec.read_bool(bval), odx::Status::Ok);
    EXPECT_TRUE(bval);
    EXPECT_EQ(dec.read_null(), odx::Status::Ok);
    EXPECT_EQ(dec.read_bytes(sp), odx::Status::Ok);
    EXPECT_EQ(sp.size(), 3U);
    EXPECT_EQ(dec.read_text(sv), odx::Status::Ok);
    EXPECT_EQ(sv, "hi");
    EXPECT_EQ(dec.read_f64(dval), odx::Status::Ok);
    EXPECT_DOUBLE_EQ(dval, 6.25);
    EXPECT_EQ(dec.skip(), odx::Status::Ok);
    EXPECT_EQ(dec.remaining(), 0U);
    EXPECT_EQ(dec.read_bool(bval), odx::Status::CborSyntax);

    /* SchemaView read_field success & failure, plus odx_cbor_bind error branches */
    std::array<uint8_t, 512> sbuf{};
    uint16_t slen = 0U;
    odx::SchemaDef<MotorSample> sdef{};
    ASSERT_EQ(sdef.encode_cbor(sbuf, slen), odx::Status::Ok);
    odx::SchemaView view{};
    ASSERT_EQ(view.decode(std::span<const uint8_t>(sbuf.data(), slen)), odx::Status::Ok);
    std::array<uint8_t, odx::wire_size_v<MotorSample>> wire{};
    MotorSample good{1U, 2.0F, 4.5, 0U, {}};
    ASSERT_EQ(odx::pack_record(good, wire), odx::Status::Ok);
    odx_field_val_t fv{};
    EXPECT_EQ(view.read_field("energy", wire, fv), odx::Status::Ok);
    EXPECT_DOUBLE_EQ(fv.v.f64, 4.5);
    EXPECT_EQ(view.read_field("unknown", wire, fv), odx::Status::SchemaUnknown);

    std::array<uint8_t, 4> tiny{};
    size_t clen = 0U;
    SystemCmd sysc{};
    EXPECT_EQ(odx::encode_cbor(sysc, tiny, clen), odx::Status::BufferTooSmall);
    odx::CborEncoder bad_arr(buf);
    ASSERT_EQ(bad_arr.write_map(1U), odx::Status::Ok);
    ASSERT_EQ(bad_arr.write_text("key"), odx::Status::Ok);
    const std::array<uint8_t, 2> short_key{{1U, 2U}};
    ASSERT_EQ(bad_arr.write_bytes(short_key), odx::Status::Ok);
    EXPECT_EQ(odx::decode_cbor<SystemCmd>(bad_arr.encoded(), sysc), odx::Status::BadLength);

    odx::CborEncoder bad_txt(buf);
    ASSERT_EQ(bad_txt.write_map(1U), odx::Status::Ok);
    ASSERT_EQ(bad_txt.write_text("mode"), odx::Status::Ok);
    ASSERT_EQ(bad_txt.write_text("string_way_too_long_for_16"), odx::Status::Ok);
    PidGain pg{};
    EXPECT_EQ(odx::decode_cbor<PidGain>(bad_txt.encoded(), pg), odx::Status::BufferTooSmall);

    odx::CborEncoder non_map(buf);
    ASSERT_EQ(non_map.write_uint(1U), odx::Status::Ok);
    EXPECT_EQ(odx::decode_cbor<PidGain>(non_map.encoded(), pg), odx::Status::CborType);

    /* DgramTx & Session edge errors + lambda txn cleanup on destruction */
    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    odx::DgramTx utx{};
    ASSERT_EQ(utx.init(bus.dgram_io_a, &bus.ctx_a, 1U, 1U), odx::Status::Ok);
    EXPECT_NE(utx.raw(), nullptr);
    static const std::array<uint8_t, 0x10000U> giant{};
    EXPECT_EQ(utx.push(1U, 1U, giant), odx::Status::MtuExceeded);
    MotorSample bad_m{1U, std::numeric_limits<float>::quiet_NaN(), 1.0, 0U, {}};
    EXPECT_EQ(utx.push(1U, bad_m), odx::Status::NotFinite);

    NodeHandler nh{};
    {
        odx::Session<ODX_SESSION_MIN_RX_BUF, ODX_SESSION_MIN_TX_BUF> sess{};
        ASSERT_EQ(sess.init(bus.pipe_io_a, &bus.ctx_a, nh, 1U, 1U, 2U), odx::Status::Ok);
        PidGain nan_p{std::numeric_limits<float>::infinity(), 0.0F, false, {}};
        struct CapFn {
            int captured;
            void operator()(const odx::CmdResult &) const { (void)captured; }
        };
        CapFn cb{42};
        EXPECT_EQ(sess.exec(1U, nan_p, cb), odx::Status::NotFinite);
        EXPECT_EQ(sess.exec_critical(1U, nan_p, cb), odx::Status::NotFinite);
        static const std::array<uint8_t, ODX_DEFAULT_MAX_PAYLOAD + 1U> oversize{};
        EXPECT_EQ(sess.exec(1U, oversize, cb), odx::Status::MtuExceeded);
        bus.pipe_a_to_b.force_error = ODX_ERR_IO;
        EXPECT_EQ(sess.exec(1U, cb), odx::Status::Io);
        bus.pipe_a_to_b.force_error = 0;
        EXPECT_EQ(sess.exec_critical(2U, cb), odx::Status::Ok);
        EXPECT_EQ(sess.exec(3U, cb), odx::Status::TxBusy);
        /* ~Session cleans up active in-flight lambda safely */
    }
    odx::Session<4096U, 4096U> non_lam{};
    ASSERT_EQ(non_lam.init(bus.pipe_io_a, &bus.ctx_a, nh, 1U, 2U, 2U), odx::Status::Ok);
    PidGain ok_p{1.0F, 0.5F, true, {"ok"}};
    EXPECT_EQ(non_lam.exec(0x0050U, ok_p, 100U, nullptr, nullptr, nullptr), odx::Status::Ok);
    static const std::array<uint8_t, ODX_DEFAULT_MAX_PAYLOAD + 1U> oversize2{};
    EXPECT_EQ(non_lam.send_cmd_exec(0x0050U, oversize2), odx::Status::MtuExceeded);

    /* uint8_t wrong type in SystemCmd + unknown key skipping */
    odx::CborEncoder bad_u8(buf);
    ASSERT_EQ(bad_u8.write_map(1U), odx::Status::Ok);
    ASSERT_EQ(bad_u8.write_text("axis"), odx::Status::Ok);
    ASSERT_EQ(bad_u8.write_bool(false), odx::Status::Ok);
    EXPECT_EQ(odx::decode_cbor<SystemCmd>(bad_u8.encoded(), sysc), odx::Status::CborType);
}

} /* namespace */
