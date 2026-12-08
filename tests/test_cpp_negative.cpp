/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include "ordatrix/ordatrix.hpp"
#include "mock_io.h"

#include <array>
#include <cstring>
#include <vector>

namespace {
struct NegNodeHandler {
    bool reject_blob_start = false;
    bool reject_prepare = false;
    bool reject_commit = false;
    uint32_t cancel_calls = 0U;
    uint16_t canceled_cmd = 0U;
    uint32_t blob_abort_calls = 0U;
    odx::Status last_blob_abort_reason = odx::Status::Ok;
    uint32_t err_calls = 0U;
    odx::Status last_err = odx::Status::Ok;
    uint32_t reboot_calls = 0U;
    odx::Status on_cmd_prepare(uint16_t, std::span<const uint8_t>) {
        return reject_prepare ? odx::Status::Rejected : odx::Status::Ok;
    }
    odx::Status on_cmd_commit(uint16_t) { return reject_commit ? odx::Status::Rejected : odx::Status::Ok; }
    void on_cmd_cancel(uint16_t cmd_id) {
        cancel_calls++;
        canceled_cmd = cmd_id;
    }
    odx::Status on_blob_start(uint16_t, uint32_t, uint32_t) {
        return reject_blob_start ? odx::Status::Rejected : odx::Status::Ok;
    }
    odx::Status on_blob_chunk(uint32_t, std::span<const uint8_t>) { return odx::Status::Ok; }
    odx::Status on_blob_finish(uint16_t, uint32_t, uint32_t) { return odx::Status::Ok; }
    void on_blob_abort(uint16_t, odx::Status reason) {
        blob_abort_calls++;
        last_blob_abort_reason = reason;
    }
    void on_peer_reboot(uint16_t, uint32_t, uint32_t) { reboot_calls++; }
    void on_comm_error(odx::Status err) {
        err_calls++;
        last_err = err;
    }
};
struct NegHostHandler {
    uint32_t resp_calls = 0U;
    odx::MsgType last_msg = odx::MsgType::Ack;
    odx::NackReason last_nack = odx::NackReason::None;
    uint64_t last_token = 0ULL;
    uint32_t reboot_calls = 0U;
    uint32_t err_calls = 0U;
    odx::Status last_err = odx::Status::Ok;
    uint32_t telemetry_calls = 0U;
    void on_telemetry(const odx_hdr_t &, std::span<const uint8_t>) { telemetry_calls++; }
    void on_response(const odx_hdr_t &hdr, std::span<const uint8_t> payload) {
        resp_calls++;
        last_msg = static_cast<odx::MsgType>(hdr.msg_type);
        if ((hdr.msg_type == ODX_MSG_NACK) && (payload.size() == ODX_NACK_PAYLOAD_SIZE)) {
            last_nack = static_cast<odx::NackReason>(odx_le_read_u16(payload.data()));
        } else if ((hdr.msg_type == ODX_MSG_CMD_PREPARE_ACK) && (payload.size() == ODX_PREPARE_ACK_PAYLOAD_SZ)) {
            last_token = odx_le_read_u64(payload.data());
        }
    }
    void on_peer_reboot(uint16_t, uint32_t, uint32_t) { reboot_calls++; }
    void on_comm_error(odx::Status err) {
        err_calls++;
        last_err = err;
    }
};
class CppNegativeFixture : public ::testing::Test {
protected:
    void SetUp() override {
        odx_mock_bus_init(&bus_, false);
        ASSERT_EQ(node_pipe_.init(bus_.pipe_io_a, &bus_.ctx_a, nh_, 1U, 0xAAAA0001U, 2U, 200U, 200U), odx::Status::Ok);
        ASSERT_EQ(host_pipe_.init(bus_.pipe_io_b, &bus_.ctx_b, hh_, 2U, 0xBBBB0001U, 1U, 200U, 200U), odx::Status::Ok);
    }
    void pump() {
        std::array<uint8_t, 2048U> buf{};
        for (int i = 0; i < 12; ++i) {
            size_t n1 = odx_mock_pipe_pop(&bus_.pipe_a_to_b, buf.data(), buf.size());
            if (n1 > 0U) { ASSERT_EQ(host_pipe_.feed(std::span<const uint8_t>(buf.data(), n1)), odx::Status::Ok); }
            size_t n2 = odx_mock_pipe_pop(&bus_.pipe_b_to_a, buf.data(), buf.size());
            if (n2 > 0U) { ASSERT_EQ(node_pipe_.feed(std::span<const uint8_t>(buf.data(), n2)), odx::Status::Ok); }
            (void)node_pipe_.poll(bus_.now_ms);
            (void)host_pipe_.poll(bus_.now_ms);
            if ((n1 == 0U) && (n2 == 0U) && (node_pipe_.tx_queued() == 0U) && (host_pipe_.tx_queued() == 0U)) { break; }
        }
    }
    odx_mock_bus_t bus_{};
    NegNodeHandler nh_{};
    NegHostHandler hh_{};
    odx::Session<4096U, 4096U> node_pipe_{};
    odx::Session<4096U, 4096U> host_pipe_{};
};
TEST_F(CppNegativeFixture, InitValidationFailures) {
    odx::DgramTx utx{};
    odx_dgram_io_t bad_dgram_io{};
    EXPECT_EQ(utx.init(bad_dgram_io, nullptr, 1U, 1U), odx::Status::InvalidArg);
    EXPECT_EQ(utx.init(bus_.dgram_io_a, &bus_.ctx_a, ODX_NODE_ID_ANY, 1U), odx::Status::BadNodeId);
    EXPECT_EQ(utx.init(bus_.dgram_io_a, &bus_.ctx_a, 1U, 0U), odx::Status::BadBootId);
    odx::Session<> bad_pipe{};
    odx_pipe_io_t bad_pipe_io{};
    EXPECT_EQ(bad_pipe.init(bad_pipe_io, nullptr, nh_, 1U, 1U), odx::Status::InvalidArg);
    EXPECT_EQ(bad_pipe.init(bus_.pipe_io_a, &bus_.ctx_a, nh_, ODX_NODE_ID_ANY, 1U), odx::Status::BadNodeId);
    EXPECT_EQ(bad_pipe.init(bus_.pipe_io_a, &bus_.ctx_a, nh_, 1U, 0U), odx::Status::BadBootId);
    std::array<uint8_t, 16> data{};
    odx::BlobTx btx{};
    EXPECT_EQ(btx.init(host_pipe_, 1U, {}, 10U), odx::Status::InvalidArg);
    EXPECT_EQ(btx.init(host_pipe_, 1U, data, 0U), odx::Status::Ok);
    EXPECT_GT(btx.raw()->chunk_size, 0U);
    EXPECT_EQ(btx.init(host_pipe_, 1U, data, ODX_BLOB_MAX_CHUNK_DATA + 1U), odx::Status::MtuExceeded);
}

struct NegTxnRecorder {
    odx::CmdResult *res{};
    bool *done{};
    void operator()(const odx::CmdResult &r) const {
        if (res != nullptr) { *res = r; }
        if (done != nullptr) { *done = true; }
    }
};

TEST_F(CppNegativeFixture, PipeTxBusyConcurrentAndMtuOversize) {
    std::array<uint8_t, ODX_DEFAULT_MAX_PAYLOAD + 1U> huge{};
    EXPECT_EQ(host_pipe_.send_cmd_exec(1U, huge), odx::Status::MtuExceeded);
    EXPECT_EQ(host_pipe_.send_cmd_prepare(1U, huge), odx::Status::MtuExceeded);
    EXPECT_EQ(host_pipe_.exec(1U, huge), odx::Status::MtuExceeded);
    EXPECT_EQ(host_pipe_.exec_critical(1U, huge), odx::Status::MtuExceeded);
    EXPECT_EQ(host_pipe_.exec_critical(1U, huge, NegTxnRecorder{}), odx::Status::MtuExceeded);

    bool first_done = false;
    ASSERT_EQ(host_pipe_.exec_critical(0x10U, NegTxnRecorder{nullptr, &first_done}, 500U), odx::Status::Ok);
    EXPECT_TRUE(host_pipe_.txn_busy());
    EXPECT_EQ(host_pipe_.exec(0x11U), odx::Status::TxBusy);
    EXPECT_EQ(host_pipe_.exec_critical(0x12U), odx::Status::TxBusy);
    EXPECT_EQ(host_pipe_.exec_critical(0x13U, NegTxnRecorder{}), odx::Status::TxBusy);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_TRUE(first_done);

    /* Saturate small TX ring while pipe is stalled */
    odx::Session<ODX_SESSION_MIN_RX_BUF, ODX_SESSION_MIN_TX_BUF> small{};
    ASSERT_EQ(small.init(bus_.pipe_io_b, &bus_.ctx_b, hh_, 2U, 0x11111111U, 1U), odx::Status::Ok);
    bus_.pipe_b_to_a.stalled = true;
    std::array<uint8_t, 228U> cbor{};
    cbor[0] = 0x59U;
    cbor[1] = 0x00U;
    cbor[2] = 0xE1U;
    ASSERT_EQ(small.send_cmd_exec(1U, cbor), odx::Status::Ok);
    ASSERT_EQ(small.send_cmd_exec(2U, cbor), odx::Status::Ok);
    EXPECT_EQ(small.tx_queued(), ODX_SESSION_MIN_TX_BUF);
    EXPECT_EQ(small.send_cmd_exec(3U), odx::Status::TxBusy);
}

TEST_F(CppNegativeFixture, SboNegativePathsAndCancel) {
    /* 1. NotArmed */
    ASSERT_EQ(host_pipe_.send_cmd_commit(0x0010U, 0x12345678ULL), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(hh_.last_msg, odx::MsgType::Nack);
    EXPECT_EQ(hh_.last_nack, odx::NackReason::SboNotArmed);

    /* 2. BadToken disarms SBO */
    ASSERT_EQ(host_pipe_.send_cmd_prepare(0x0010U), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());
    ASSERT_EQ(hh_.last_msg, odx::MsgType::CmdPrepareAck);
    uint64_t tok = hh_.last_token;
    ASSERT_NE(tok, 0ULL);
    ASSERT_EQ(host_pipe_.send_cmd_commit(0x0010U, tok ^ 1ULL), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(hh_.last_msg, odx::MsgType::Nack);
    EXPECT_EQ(hh_.last_nack, odx::NackReason::SboBadToken);
    ASSERT_EQ(host_pipe_.send_cmd_commit(0x0010U, tok), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(hh_.last_nack, odx::NackReason::SboNotArmed);

    /* 3. CmdMismatch */
    ASSERT_EQ(host_pipe_.send_cmd_prepare(0x0020U), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());
    tok = hh_.last_token;
    ASSERT_EQ(host_pipe_.send_cmd_commit(0x0021U, tok), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(hh_.last_msg, odx::MsgType::Nack);
    EXPECT_EQ(hh_.last_nack, odx::NackReason::SboCmdMismatch);

    /* 4. Expired on commit AND expired in poll */
    ASSERT_EQ(host_pipe_.send_cmd_prepare(0x0030U), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());
    tok = hh_.last_token;
    odx_mock_bus_advance_ms(&bus_, 250U);
    ASSERT_EQ(host_pipe_.send_cmd_commit(0x0030U, tok), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(hh_.last_msg, odx::MsgType::Nack);
    EXPECT_EQ(hh_.last_nack, odx::NackReason::SboExpired);

    ASSERT_EQ(host_pipe_.send_cmd_prepare(0x0031U), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());
    odx_mock_bus_advance_ms(&bus_, 250U);
    EXPECT_EQ(node_pipe_.poll(bus_.now_ms), odx::Status::Ok);
    EXPECT_GE(node_pipe_.stats().sbo_expired, 1ULL);

    /* 5. Cancel invokes callback & disarms */
    ASSERT_EQ(host_pipe_.send_cmd_prepare(0x0040U), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());
    tok = hh_.last_token;
    ASSERT_EQ(host_pipe_.send_cmd_cancel(0x0040U), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(nh_.cancel_calls, 1U);
    EXPECT_EQ(nh_.canceled_cmd, 0x0040U);
    ASSERT_EQ(host_pipe_.send_cmd_commit(0x0040U, tok), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(hh_.last_nack, odx::NackReason::SboNotArmed);

    /* 6. App prepare/commit rejection via exec_critical */
    nh_.reject_prepare = true;
    odx::CmdResult res{};
    ASSERT_EQ(host_pipe_.exec_critical(0x0050U, NegTxnRecorder{&res, nullptr}, 500U), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(res.status, odx::Status::Rejected);
    EXPECT_EQ(res.nack_reason, odx::NackReason::Rejected);

    nh_.reject_prepare = false;
    nh_.reject_commit = true;
    ASSERT_EQ(host_pipe_.exec_critical(0x0051U, NegTxnRecorder{&res, nullptr}, 500U), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(res.status, odx::Status::Rejected);
    EXPECT_EQ(res.nack_reason, odx::NackReason::Rejected);
}

TEST_F(CppNegativeFixture, BlobNegativeAndLifecyclePaths) {
    /* Chunk before start -> BlobState */
    std::array<uint8_t, 32> chunk_data{};
    ASSERT_EQ(odx_session_send_blob_chunk(host_pipe_.raw(), 1U, 0U, chunk_data.data(), 32U, nullptr), ODX_OK);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(hh_.last_nack, odx::NackReason::BlobState);

    /* Reject start */
    nh_.reject_blob_start = true;
    ASSERT_EQ(odx_session_send_blob_start(host_pipe_.raw(), 1U, 64U, 0x11111111U, nullptr), ODX_OK);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(hh_.last_nack, odx::NackReason::Rejected);
    nh_.reject_blob_start = false;

    /* Bad offset */
    uint32_t crc = odx::crc32c(chunk_data);
    ASSERT_EQ(odx_session_send_blob_start(host_pipe_.raw(), 1U, 32U, crc, nullptr), ODX_OK);
    ASSERT_NO_FATAL_FAILURE(pump());
    ASSERT_EQ(odx_session_send_blob_chunk(host_pipe_.raw(), 1U, 8U, chunk_data.data(), 16U, nullptr), ODX_OK);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(hh_.last_nack, odx::NackReason::BlobOffset);
    EXPECT_EQ(nh_.blob_abort_calls, 1U);
    EXPECT_EQ(nh_.last_blob_abort_reason, odx::Status::BlobOffset);

    /* Finish without start -> BlobState */
    ASSERT_EQ(odx_session_send_blob_finish(host_pipe_.raw(), 1U, 32U, crc, nullptr), ODX_OK);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(hh_.last_nack, odx::NackReason::BlobState);

    /* Finish incomplete -> BlobOffset */
    ASSERT_EQ(odx_session_send_blob_start(host_pipe_.raw(), 1U, 32U, crc, nullptr), ODX_OK);
    ASSERT_EQ(odx_session_send_blob_chunk(host_pipe_.raw(), 1U, 0U, chunk_data.data(), 16U, nullptr), ODX_OK);
    ASSERT_EQ(odx_session_send_blob_finish(host_pipe_.raw(), 1U, 32U, crc, nullptr), ODX_OK);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(hh_.last_nack, odx::NackReason::BlobOffset);

    /* Bad CRC on finish */
    ASSERT_EQ(odx_session_send_blob_start(host_pipe_.raw(), 1U, 32U, crc ^ 0xFFU, nullptr), ODX_OK);
    ASSERT_EQ(odx_session_send_blob_chunk(host_pipe_.raw(), 1U, 0U, chunk_data.data(), 32U, nullptr), ODX_OK);
    ASSERT_EQ(odx_session_send_blob_finish(host_pipe_.raw(), 1U, 32U, crc ^ 0xFFU, nullptr), ODX_OK);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(hh_.last_nack, odx::NackReason::BlobCrc);

    /* Explicit abort */
    ASSERT_EQ(odx_session_send_blob_start(host_pipe_.raw(), 1U, 32U, crc, nullptr), ODX_OK);
    ASSERT_EQ(odx_session_send_blob_abort(host_pipe_.raw(), 1U, ODX_ERR_REJECTED, nullptr), ODX_OK);
    ASSERT_NO_FATAL_FAILURE(pump());
    EXPECT_EQ(hh_.last_msg, odx::MsgType::Ack);
    EXPECT_EQ(nh_.last_blob_abort_reason, odx::Status::Rejected);
}

TEST_F(CppNegativeFixture, SchemaViewDgramWatchdogRebootAndIoError) {
    odx::SchemaView view{};
    const std::array<uint8_t, 2> bad_cbor{{0x1CU, 0x00U}};
    EXPECT_NE(view.decode(bad_cbor), odx::Status::Ok);
    odx_field_val_t fval{};
    const std::array<uint8_t, 8> dummy_rec{};
    std::string too_long_name(ODX_SCHEMA_NAME_MAX + 1U, 'x');
    EXPECT_EQ(view.read_field(too_long_name, dummy_rec, fval), odx::Status::InvalidArg);
    EXPECT_EQ(view.read_field("missing", dummy_rec, fval), odx::Status::InvalidArg);

    /* DGRAM watchdog timeout, on_comm_error, and peer reboot */
    odx::DgramStream<2048U> u_tx1{};
    odx::DgramStream<2048U> u_tx2{};
    odx::DgramStream<2048U> u_rx{};
    ASSERT_EQ(u_tx1.tx.init(bus_.dgram_io_a, &bus_.ctx_a, 1U, 0x11111111U, 500U, 0U), odx::Status::Ok);
    ASSERT_EQ(u_tx2.tx.init(bus_.dgram_io_a, &bus_.ctx_a, 1U, 0x22222222U, 500U, 0U), odx::Status::Ok);
    ASSERT_EQ(u_rx.rx.init(hh_, 1U, 50U), odx::Status::Ok);

    std::array<uint8_t, 0x10000U> oversized{};
    EXPECT_EQ(u_rx.rx.feed(oversized, 10U), odx::Status::MtuExceeded);

    const std::array<uint8_t, 4> sample{{1U, 2U, 3U, 4U}};
    ASSERT_EQ(u_tx1.tx.push(0x0101U, 10U, sample), odx::Status::Ok);
    ASSERT_EQ(u_tx1.tx.flush(), odx::Status::Ok);
    std::array<uint8_t, ODX_DEFAULT_FRAME_SIZE> dgram{};
    uint16_t dlen = 0U;
    ASSERT_TRUE(odx_mock_dgram_pop(&bus_.dgram_a_to_b, dgram.data(), &dlen));
    ASSERT_EQ(u_rx.rx.feed(std::span<const uint8_t>(dgram.data(), dlen), 10U), odx::Status::Ok);

    /* Trigger watchdog timeout */
    EXPECT_EQ(u_rx.rx.poll(65U), odx::Status::Timeout);
    EXPECT_EQ(hh_.err_calls, 1U);
    EXPECT_EQ(hh_.last_err, odx::Status::Timeout);

    /* Reboot notification via changed boot_id */
    ASSERT_EQ(u_tx2.tx.push(0x0101U, 70U, sample), odx::Status::Ok);
    ASSERT_EQ(u_tx2.tx.flush(), odx::Status::Ok);
    ASSERT_TRUE(odx_mock_dgram_pop(&bus_.dgram_a_to_b, dgram.data(), &dlen));
    ASSERT_EQ(u_rx.rx.feed(std::span<const uint8_t>(dgram.data(), dlen), 70U), odx::Status::Ok);
    EXPECT_EQ(hh_.reboot_calls, 1U);

    /* PIPE IO error propagates on_comm_error */
    bus_.pipe_b_to_a.force_error = ODX_ERR_IO;
    EXPECT_EQ(host_pipe_.send_heartbeat(), odx::Status::Io);
    EXPECT_EQ(hh_.last_err, odx::Status::Io);
}

struct NegCovStruct {
    double ratio;
    float gain;
    int32_t bias;
    bool active;
    std::array<char, 8> tag;
    std::array<uint8_t, 2> raw;

    ODX_FIELDS(NegCovStruct, odx::field<1>("ratio", &NegCovStruct::ratio), odx::field<2>("gain", &NegCovStruct::gain),
               odx::field<3>("bias", &NegCovStruct::bias), odx::field<4>("active", &NegCovStruct::active),
               odx::field<5>("tag", &NegCovStruct::tag), odx::field<6>("raw", &NegCovStruct::raw))
};

struct NegTelCov {
    double ratio;
    float gain;
    int32_t bias;

    ODX_FIELDS(NegTelCov, odx::field<1>("ratio", &NegTelCov::ratio), odx::field<2>("gain", &NegTelCov::gain),
               odx::field<3>("bias", &NegTelCov::bias))
};

TEST_F(CppNegativeFixture, WrapperBranchClosures) {
    /* Non-lambda exec/exec_critical encoding failures + runtime odx::field & SchemaDef TooSmall */
    NegCovStruct nan_s{std::numeric_limits<double>::quiet_NaN(), 1.0F, -2, true, {"tag"}, {{1U, 2U}}};
    EXPECT_EQ(host_pipe_.exec(1U, nan_s, 100U, nullptr, nullptr, nullptr), odx::Status::NotFinite);
    EXPECT_EQ(host_pipe_.exec_critical(1U, nan_s, 100U, nullptr, nullptr, nullptr), odx::Status::NotFinite);

    NegCovStruct valid_s{2.5, 1.25F, -7, false, {"ok"}, {{3U, 4U}}};
    std::array<uint8_t, 128> cbuf{};
    size_t clen = 0U;
    ASSERT_EQ(odx::encode_cbor(valid_s, cbuf, clen), odx::Status::Ok);
    EXPECT_EQ(host_pipe_.exec_critical(1U, valid_s, 100U, nullptr, nullptr, nullptr), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());

    /* Non-empty nullptr fn pointer lambda branch */
    using DoneFnPtr = void (*)(const odx::CmdResult &);
    DoneFnPtr null_fn = nullptr;
    EXPECT_EQ(host_pipe_.exec(1U, null_fn, 100U), odx::Status::Ok);
    ASSERT_NO_FATAL_FAILURE(pump());

    /* CborDecoder map/bytes/text error paths & runtime field/pack TooSmall */
    const std::array<uint8_t, 1> bad_wire{{0xFFU}};
    odx::CborDecoder bad_dec(bad_wire);
    std::span<const uint8_t> sp{};
    std::string_view sv{};
    size_t pairs = 0U;
    EXPECT_EQ(bad_dec.read_map(pairs), odx::Status::CborSyntax);
    EXPECT_EQ(bad_dec.read_bytes(sp), odx::Status::CborSyntax);
    EXPECT_EQ(bad_dec.read_text(sv), odx::Status::CborSyntax);

    odx::CborEncoder ok_map_enc(cbuf);
    ASSERT_EQ(ok_map_enc.write_map(1U), odx::Status::Ok);
    ASSERT_EQ(ok_map_enc.write_text("ratio"), odx::Status::Ok);
    ASSERT_EQ(ok_map_enc.write_f64(7.5), odx::Status::Ok);
    odx::CborDecoder ok_map_dec(ok_map_enc.encoded());
    EXPECT_EQ(ok_map_dec.read_map(pairs), odx::Status::Ok);
    EXPECT_EQ(pairs, 1U);

    NegCovStruct decoded_s{};
    EXPECT_EQ(odx::decode_cbor<NegCovStruct>(ok_map_enc.encoded(), decoded_s), odx::Status::CborMissing);
    EXPECT_EQ(odx::decode_cbor<NegCovStruct>({}, decoded_s), odx::Status::CborSyntax);
    EXPECT_EQ(odx::encode_cbor(valid_s, std::span<uint8_t>{}, clen), odx::Status::InvalidArg);

    /* Pack/unpack BufferTooSmall & runtime odx::field calls */
    NegTelCov tel_s{2.5, 1.25F, -7};
    std::array<uint8_t, 4> tiny{};
    uint16_t out_len = 0U;
    odx::SchemaDef<NegTelCov> sdef{};
    EXPECT_EQ(sdef.encode_cbor(tiny, out_len), odx::Status::BufferTooSmall);
    EXPECT_EQ(odx::pack_record(tel_s, tiny), odx::Status::BufferTooSmall);
    EXPECT_EQ(odx::unpack_record<NegTelCov>(tiny, tel_s), odx::Status::BadLength);
    auto rt_f = odx::field<1>("ratio", &NegCovStruct::ratio);
    auto rt_f2 = odx::field<4>("bias", &NegCovStruct::bias, odx::FieldType::I32);
    EXPECT_EQ(rt_f.field_id, 1U);
    EXPECT_EQ(rt_f2.type, odx::FieldType::I32);

    /* Decode EVERY field type + invalid type/overflow + truncated encode buffer sweep in
     * odx_cbor_bind */
    NegCovStruct full_in{1.25, -3.5F, -42000, true, {"ok"}, {{0x12U, 0x34U}}};
    NegCovStruct full_out{};
    size_t full_len = 0U;
    ASSERT_EQ(odx::encode_cbor(full_in, cbuf, full_len), odx::Status::Ok);
    ASSERT_EQ(odx::decode_cbor<NegCovStruct>(std::span<const uint8_t>(cbuf.data(), full_len), full_out),
              odx::Status::Ok);
    EXPECT_DOUBLE_EQ(full_out.ratio, 1.25);
    EXPECT_FLOAT_EQ(full_out.gain, -3.5F);
    EXPECT_EQ(full_out.bias, -42000);
    EXPECT_TRUE(full_out.active);
    EXPECT_STREQ(full_out.tag.data(), "ok");
    EXPECT_EQ(full_out.raw, full_in.raw);

    for (size_t cap = 0U; cap < full_len; ++cap) {
        size_t ignored = 0U;
        EXPECT_NE(odx::encode_cbor(full_in, std::span<uint8_t>(cbuf.data(), cap), ignored), odx::Status::Ok);
    }

    /* Wrong CBOR types / keys / range overflow per field */
    auto check_bad_field = [&](std::string_view key, auto write_fn) {
        odx::CborEncoder bad(cbuf);
        ASSERT_EQ(bad.write_map(1U), odx::Status::Ok);
        ASSERT_EQ(bad.write_text(key), odx::Status::Ok);
        ASSERT_EQ(write_fn(bad), odx::Status::Ok);
        EXPECT_EQ(odx::decode_cbor<NegCovStruct>(bad.encoded(), full_out), odx::Status::CborType);
    };
    check_bad_field("bias", [](odx::CborEncoder &e) { return e.write_int(int64_t{1} << 40); });
    check_bad_field("gain", [](odx::CborEncoder &e) { return e.write_bool(false); });
    check_bad_field("tag", [](odx::CborEncoder &e) { return e.write_uint(1U); });
    check_bad_field("raw", [](odx::CborEncoder &e) { return e.write_uint(1U); });
    check_bad_field("bias", [](odx::CborEncoder &e) { return e.write_bool(true); });
    check_bad_field("ratio", [](odx::CborEncoder &e) { return e.write_bool(false); });
    check_bad_field("active", [](odx::CborEncoder &e) { return e.write_uint(1U); });

    odx::CborEncoder bad_key(cbuf);
    ASSERT_EQ(bad_key.write_map(1U), odx::Status::Ok);
    ASSERT_EQ(bad_key.write_uint(1U), odx::Status::Ok);
    ASSERT_EQ(bad_key.write_uint(1U), odx::Status::Ok);
    EXPECT_EQ(odx::decode_cbor<NegCovStruct>(bad_key.encoded(), full_out), odx::Status::CborType);
}

} /* namespace */
