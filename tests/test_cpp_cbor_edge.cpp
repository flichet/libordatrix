/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include "ordatrix/ordatrix.hpp"
#include "mock_io.h"

#include <array>
#include <cstring>
#include <limits>
#include <vector>

#pragma pack(push, 1)
struct PackedInner {
    uint8_t tag;
    uint32_t code;
    double scale;

    ODX_FIELDS(PackedInner, odx::field<1>("tag", &PackedInner::tag), odx::field<2>("code", &PackedInner::code),
               odx::field<3>("scale", &PackedInner::scale))
};

struct PackedOuterTel {
    uint8_t mode;
    uint32_t seq;
    float temp;
    double power;
    std::array<char, 6> label;

    ODX_FIELDS(PackedOuterTel, odx::field<1>("mode", &PackedOuterTel::mode), odx::field<2>("seq", &PackedOuterTel::seq),
               odx::field<3>("temp", &PackedOuterTel::temp), odx::field<4>("power", &PackedOuterTel::power),
               odx::field<5>("label", &PackedOuterTel::label))
};

struct PackedCmd {
    uint8_t flags;
    PackedInner inner;
    std::array<char, 8> name;

    ODX_FIELDS(PackedCmd, odx::field<1>("flags", &PackedCmd::flags), odx::field<2>("inner", &PackedCmd::inner),
               odx::field<3>("name", &PackedCmd::name))
};

struct PackedExtC {
    uint8_t flag;
    uint64_t stamp;
};
#pragma pack(pop)

ODX_DESCRIBE_STRUCT(PackedExtC, odx::field<1>("flag", &PackedExtC::flag), odx::field<2>("stamp", &PackedExtC::stamp));

namespace {

template <typename T> T packed_val(T v) noexcept { return v; }

TEST(CppCborEdge, PackedStructsAndSchemaViewUnpack) {
    PackedOuterTel in{7U, 0x12345678U, 42.5F, -12.75, {"motor"}};
    std::array<uint8_t, odx::wire_size_v<PackedOuterTel>> wire{};
    ASSERT_EQ(odx::pack_record(in, wire), odx::Status::Ok);

    PackedOuterTel out{};
    ASSERT_EQ(odx::unpack_record<PackedOuterTel>(wire, out), odx::Status::Ok);
    EXPECT_EQ(packed_val(out.mode), 7U);
    EXPECT_EQ(packed_val(out.seq), 0x12345678U);
    EXPECT_FLOAT_EQ(packed_val(out.temp), 42.5F);
    EXPECT_DOUBLE_EQ(packed_val(out.power), -12.75);
    EXPECT_STREQ(out.label.data(), "motor");

    odx::SchemaDef<PackedOuterTel> def{};
    std::array<uint8_t, 512> cbor{};
    size_t slen = 0U;
    ASSERT_EQ(def.encode_cbor(cbor, slen), odx::Status::Ok);

    odx::SchemaView view{};
    EXPECT_EQ(view.unpack<PackedOuterTel>(wire, out), odx::Status::SchemaInvalid);
    ASSERT_EQ(view.decode(std::span<const uint8_t>(cbor.data(), slen)), odx::Status::Ok);

    PackedOuterTel via_view{};
    ASSERT_EQ(view.unpack<PackedOuterTel>(wire, via_view), odx::Status::Ok);
    EXPECT_EQ(packed_val(via_view.seq), 0x12345678U);
    EXPECT_DOUBLE_EQ(packed_val(via_view.power), -12.75);

    PackedExtC ext_mismatch{};
    EXPECT_EQ(view.unpack<PackedExtC>(wire, ext_mismatch), odx::Status::SchemaInvalid);

    odx_mock_bus_t bus{};
    odx_mock_bus_init(&bus, false);
    odx::DgramTx tx{};
    ASSERT_EQ(tx.init(bus.dgram_io_a, &bus.ctx_a, 1U, 1U), odx::Status::Ok);
    EXPECT_EQ(tx.push(10U, in), odx::Status::Ok);
    EXPECT_EQ(tx.flush(), odx::Status::Ok);

    PackedExtC ext_in{3U, 0x0102030405060708ULL};
    std::array<uint8_t, odx::wire_size_v<PackedExtC>> ext_wire{};
    ASSERT_EQ(odx::pack_record(ext_in, ext_wire), odx::Status::Ok);
    PackedExtC ext_out{};
    ASSERT_EQ(odx::unpack_record<PackedExtC>(ext_wire, ext_out), odx::Status::Ok);
    EXPECT_EQ(packed_val(ext_out.stamp), 0x0102030405060708ULL);

    /* Non-packed and packed CBOR encode/decode round-trip */
    PackedCmd cmd_in{5U, PackedInner{9U, 999U, 3.25}, {"run1"}};
    std::array<uint8_t, 256> cmd_cbor{};
    size_t clen = 0U;
    ASSERT_EQ(odx::encode_cbor(cmd_in, cmd_cbor, clen), odx::Status::Ok);
    PackedCmd cmd_out{};
    ASSERT_EQ(odx::decode_cbor<PackedCmd>(std::span<const uint8_t>(cmd_cbor.data(), clen), cmd_out), odx::Status::Ok);
    EXPECT_EQ(packed_val(cmd_out.flags), 5U);
    EXPECT_EQ(packed_val(cmd_out.inner.tag), 9U);
    EXPECT_EQ(packed_val(cmd_out.inner.code), 999U);
    EXPECT_DOUBLE_EQ(packed_val(cmd_out.inner.scale), 3.25);
    EXPECT_STREQ(cmd_out.name.data(), "run1");
}

TEST(CppCborEdge, StrictDecodeMissingDupExtraTruncatedTrailingAndNul) {
    std::array<uint8_t, 256> buf{};
    PackedInner out{};

    /* 1. Empty map {} -> CborMissing */
    const std::array<uint8_t, 1> empty_map{{0xA0U}};
    EXPECT_EQ(odx::decode_cbor<PackedInner>(empty_map, out), odx::Status::CborMissing);

    /* 2. Duplicate known key -> CborSyntax */
    odx::CborEncoder dup_enc(buf);
    ASSERT_EQ(dup_enc.write_map(4U), odx::Status::Ok);
    ASSERT_EQ(dup_enc.write_text("tag"), odx::Status::Ok);
    ASSERT_EQ(dup_enc.write_uint(1U), odx::Status::Ok);
    ASSERT_EQ(dup_enc.write_text("tag"), odx::Status::Ok);
    ASSERT_EQ(dup_enc.write_uint(2U), odx::Status::Ok);
    ASSERT_EQ(dup_enc.write_text("code"), odx::Status::Ok);
    ASSERT_EQ(dup_enc.write_uint(3U), odx::Status::Ok);
    ASSERT_EQ(dup_enc.write_text("scale"), odx::Status::Ok);
    ASSERT_EQ(dup_enc.write_f64(1.0), odx::Status::Ok);
    EXPECT_EQ(odx::decode_cbor<PackedInner>(dup_enc.encoded(), out), odx::Status::CborSyntax);

    /* 3. Unknown extra keys containing nested array + nested map alongside all required fields */
    odx::CborEncoder ext_enc(buf);
    ASSERT_EQ(ext_enc.write_map(5U), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_text("extra_arr"), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_array(2U), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_uint(10U), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_array(1U), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_uint(20U), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_text("tag"), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_uint(4U), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_text("extra_map"), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_map(1U), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_text("nested"), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_bool(true), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_text("code"), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_uint(88U), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_text("scale"), odx::Status::Ok);
    ASSERT_EQ(ext_enc.write_f64(2.5), odx::Status::Ok);
    ASSERT_EQ(odx::decode_cbor<PackedInner>(ext_enc.encoded(), out), odx::Status::Ok);
    EXPECT_EQ(packed_val(out.tag), 4U);
    EXPECT_EQ(packed_val(out.code), 88U);
    EXPECT_DOUBLE_EQ(packed_val(out.scale), 2.5);

    /* 4. Byte-by-byte truncation 1 .. full_len - 1 and trailing garbage bytes */
    PackedCmd cmd_in{1U, PackedInner{2U, 3U, 4.5}, {"abc"}};
    size_t full_len = 0U;
    ASSERT_EQ(odx::encode_cbor(cmd_in, buf, full_len), odx::Status::Ok);
    PackedCmd cmd_out{};
    for (size_t cut = 1U; cut < full_len; ++cut) {
        EXPECT_NE(odx::decode_cbor<PackedCmd>(std::span<const uint8_t>(buf.data(), cut), cmd_out), odx::Status::Ok);
    }
    buf[full_len] = 0x00U;
    EXPECT_EQ(odx::decode_cbor<PackedCmd>(std::span<const uint8_t>(buf.data(), full_len + 1U), cmd_out),
              odx::Status::CborSyntax);

    /* 5. std::array<char, 8> length 0, N-1 (7), N (8), N+1 (9), and embedded '\0' */
    auto make_name_cbor = [&](std::string_view sv) -> std::span<const uint8_t> {
        odx::CborEncoder e(buf);
        EXPECT_EQ(e.write_map(3U), odx::Status::Ok);
        EXPECT_EQ(e.write_text("flags"), odx::Status::Ok);
        EXPECT_EQ(e.write_uint(1U), odx::Status::Ok);
        EXPECT_EQ(e.write_text("inner"), odx::Status::Ok);
        EXPECT_EQ(e.write_map(3U), odx::Status::Ok);
        EXPECT_EQ(e.write_text("tag"), odx::Status::Ok);
        EXPECT_EQ(e.write_uint(1U), odx::Status::Ok);
        EXPECT_EQ(e.write_text("code"), odx::Status::Ok);
        EXPECT_EQ(e.write_uint(2U), odx::Status::Ok);
        EXPECT_EQ(e.write_text("scale"), odx::Status::Ok);
        EXPECT_EQ(e.write_f64(1.0), odx::Status::Ok);
        EXPECT_EQ(e.write_text("name"), odx::Status::Ok);
        EXPECT_EQ(e.write_text(sv), odx::Status::Ok);
        return e.encoded();
    };
    EXPECT_EQ(odx::decode_cbor<PackedCmd>(make_name_cbor(""), cmd_out), odx::Status::Ok);
    EXPECT_STREQ(cmd_out.name.data(), "");
    EXPECT_EQ(odx::decode_cbor<PackedCmd>(make_name_cbor("1234567"), cmd_out), odx::Status::Ok);
    EXPECT_STREQ(cmd_out.name.data(), "1234567");
    EXPECT_EQ(odx::decode_cbor<PackedCmd>(make_name_cbor("12345678"), cmd_out), odx::Status::BufferTooSmall);
    EXPECT_EQ(odx::decode_cbor<PackedCmd>(make_name_cbor("123456789"), cmd_out), odx::Status::BufferTooSmall);
    const char nul_chars[] = {'a', 'b', '\0', 'c'};
    EXPECT_EQ(odx::decode_cbor<PackedCmd>(make_name_cbor(std::string_view(nul_chars, 4U)), cmd_out),
              odx::Status::CborSyntax);

    /* 6. Nested NaN/Inf in double & embedded NUL / >64KB guards on SchemaView */
    cmd_in.inner.scale = std::numeric_limits<double>::quiet_NaN();
    EXPECT_EQ(odx::encode_cbor(cmd_in, buf, full_len), odx::Status::NotFinite);
    cmd_in.inner.scale = -std::numeric_limits<double>::infinity();
    EXPECT_EQ(odx::encode_cbor(cmd_in, buf, full_len), odx::Status::NotFinite);

    odx::SchemaView view{};
    odx::SchemaDef<PackedOuterTel> def{};
    ASSERT_EQ(def.encode_cbor(buf, full_len), odx::Status::Ok);
    ASSERT_EQ(view.decode(std::span<const uint8_t>(buf.data(), full_len)), odx::Status::Ok);
    odx_field_val_t fv{};
    const char bad_fname[] = {'m', '\0', 'd'};
    std::array<uint8_t, odx::wire_size_v<PackedOuterTel>> rec_ok{};
    EXPECT_EQ(view.read_field(std::string_view(bad_fname, 3U), rec_ok, fv), odx::Status::InvalidArg);
    static std::vector<uint8_t> huge_rec(70000U, 0U);
    EXPECT_EQ(view.read_field("mode", huge_rec, fv), odx::Status::BadLength);

    /* 7. SchemaDef copy ops, SchemaView::unpack field-level mismatches, and non-map CBOR root */
    odx::SchemaDef<PackedOuterTel> def_copy(def);
    auto &def_alias = def_copy;
    def_copy = def_alias;
    def_copy = def;
    EXPECT_NE(def_copy.desc().fields, def.desc().fields);
    ASSERT_EQ(def_copy.desc().schema_id, def.desc().schema_id);

    EXPECT_EQ(view.read_field("field_name_way_too_long_for_32_byte_limit", rec_ok, fv), odx::Status::InvalidArg);
    EXPECT_EQ(view.unpack<PackedInner>(rec_ok, out), odx::Status::SchemaInvalid);

    PackedOuterTel dummy_out{};
    const auto make_forged_view = [&](auto mutate_fn) -> odx::SchemaView {
        std::array<odx_field_desc_t, 5> fds{};
        for (size_t idx = 0U; idx < 5U; ++idx) {
            fds[idx] = def.desc().fields[idx];
        }
        odx_schema_desc_t sd{def.desc().schema_id, def.desc().rec_size, 5U, fds.data()};
        mutate_fn(sd, fds);
        std::array<uint8_t, 512> enc_buf{};
        size_t enc_len = 0U;
        EXPECT_EQ(odx_schema_encode_cbor(&sd, enc_buf.data(), enc_buf.size(), &enc_len), ODX_OK);
        odx::SchemaView mv{};
        EXPECT_EQ(mv.decode(std::span<const uint8_t>(enc_buf.data(), enc_len)), odx::Status::Ok);
        return mv;
    };
    EXPECT_EQ(make_forged_view([](auto &sd, auto &) { sd.rec_size++; }).unpack<PackedOuterTel>(rec_ok, dummy_out),
              odx::Status::SchemaInvalid);
    EXPECT_EQ(make_forged_view([](auto &sd, auto &) { sd.field_count = 4U; }).unpack<PackedOuterTel>(rec_ok, dummy_out),
              odx::Status::SchemaInvalid);
    EXPECT_EQ(
        make_forged_view([](auto &, auto &fds) { fds[0].field_id = 99U; }).unpack<PackedOuterTel>(rec_ok, dummy_out),
        odx::Status::SchemaInvalid);
    EXPECT_EQ(make_forged_view([](auto &, auto &fds) {
                  fds[0].type = ODX_FIELD_I8;
              }).unpack<PackedOuterTel>(rec_ok, dummy_out),
              odx::Status::SchemaInvalid);
    EXPECT_EQ(make_forged_view([](auto &, auto &fds) {
                  fds[4].offset = 18U;
                  fds[4].size = 5U;
              }).unpack<PackedOuterTel>(rec_ok, dummy_out),
              odx::Status::SchemaInvalid);

    uint16_t ok_u16 = 0U;
    EXPECT_EQ(def.encode_cbor(buf, ok_u16), odx::Status::Ok);
    EXPECT_GT(ok_u16, 0U);

    std::array<uint8_t, 4> short_schema_buf{};
    uint16_t short_len = 0U;
    EXPECT_EQ(def.encode_cbor(short_schema_buf, short_len), odx::Status::BufferTooSmall);

    const std::array<uint8_t, 1> scalar_cbor{{0x05U}};
    EXPECT_EQ(odx::decode_cbor<PackedInner>(scalar_cbor, out), odx::Status::CborType);

    odx::CborDecoder raw_dec(empty_map);
    size_t p = 0U;
    EXPECT_EQ(raw_dec.read_map(p), odx::Status::Ok);
}

} /* namespace */
