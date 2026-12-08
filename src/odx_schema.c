/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_schema.h"

#include <string.h>

#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_endian.h"

uint16_t odx_field_type_default_size(odx_field_type_t type) {
    static const uint8_t k_sizes[] = {0U, 1U, 1U, 2U, 2U, 4U, 4U, 8U, 8U, 4U, 8U, 4U, 0U};
    uint32_t idx = (uint32_t)type;
    if (idx >= (sizeof(k_sizes) / sizeof(k_sizes[0]))) { return 0U; }
    return (uint16_t)k_sizes[idx];
}

static bool odx_field_size_valid(uint8_t type, uint16_t size) {
    if (type == (uint8_t)ODX_FIELD_BITMASK) { return (size == 1U) || (size == 2U) || (size == 4U) || (size == 8U); }
    if (type == (uint8_t)ODX_FIELD_BYTES) { return size >= 1U; }
    uint16_t def_sz = odx_field_type_default_size((odx_field_type_t)type);
    return (def_sz != 0U) && (size == def_sz);
}

static odx_status_t odx_schema_validate_field(const odx_schema_desc_t *schema, uint16_t i) {
    const odx_field_desc_t *f = &schema->fields[i];
    if (!odx_field_size_valid(f->type, f->size)) { return ODX_ERR_SCHEMA_INVALID; }
    if (((uint32_t)f->offset + (uint32_t)f->size) > (uint32_t)schema->rec_size) { return ODX_ERR_SCHEMA_INVALID; }
    size_t nlen = 0U;
    while ((nlen < ODX_SCHEMA_NAME_MAX) && (f->name[nlen] != '\0')) {
        nlen++;
    }
    if ((nlen == 0U) || (nlen >= ODX_SCHEMA_NAME_MAX)) { return ODX_ERR_SCHEMA_INVALID; }
    for (uint16_t j = 0U; j < i; ++j) {
        if ((schema->fields[j].field_id == f->field_id) || (strcmp(schema->fields[j].name, f->name) == 0)) {
            return ODX_ERR_SCHEMA_INVALID;
        }
    }
    return ODX_OK;
}

odx_status_t odx_schema_validate(const odx_schema_desc_t *schema) {
    if ((schema == NULL) || (schema->fields == NULL)) { return ODX_ERR_INVALID_ARG; }
    if ((schema->rec_size == 0U) || (schema->field_count == 0U) || (schema->field_count > ODX_SCHEMA_MAX_FIELDS)) {
        return ODX_ERR_SCHEMA_INVALID;
    }
    for (uint16_t i = 0U; i < schema->field_count; ++i) {
        odx_status_t st = odx_schema_validate_field(schema, i);
        if (st != ODX_OK) { return st; }
    }
    return ODX_OK;
}

uint16_t odx_schema_compute_id(uint16_t rec_size, const odx_field_desc_t *fields, uint16_t field_count) {
    if ((fields == NULL) || (field_count == 0U)) { return 0U; }
    uint8_t hdr_buf[4];
    odx_le_write_u16(&hdr_buf[0], rec_size);
    odx_le_write_u16(&hdr_buf[2], field_count);

    uint32_t crc = odx_crc32c_init();
    crc = odx_crc32c_update(crc, hdr_buf, sizeof(hdr_buf));
    for (uint16_t i = 0U; i < field_count; ++i) {
        uint8_t fbuf[8];
        odx_le_write_u16(&fbuf[0], fields[i].field_id);
        fbuf[2] = fields[i].type;
        fbuf[3] = 0U;
        odx_le_write_u16(&fbuf[4], fields[i].offset);
        odx_le_write_u16(&fbuf[6], fields[i].size);
        crc = odx_crc32c_update(crc, fbuf, sizeof(fbuf));
        size_t nlen = 0U;
        while ((nlen < ODX_SCHEMA_NAME_MAX) && (fields[i].name[nlen] != '\0')) {
            nlen++;
        }
        crc = odx_crc32c_update(crc, fields[i].name, nlen);
    }
    crc = odx_crc32c_finalize(crc);
    uint16_t folded = (uint16_t)((crc ^ (crc >> 16U)) & 0xFFFFU);
    return (folded == 0U) ? 1U : folded;
}

odx_status_t odx_schema_init(odx_schema_desc_t *out, uint16_t rec_size, const odx_field_desc_t *fields,
                             uint16_t field_count) {
    if ((out == NULL) || (fields == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_schema_desc_t tmp;
    tmp.rec_size = rec_size;
    tmp.field_count = field_count;
    tmp.fields = fields;
    tmp.schema_id = odx_schema_compute_id(rec_size, fields, field_count);
    odx_status_t st = odx_schema_validate(&tmp);
    if (st != ODX_OK) { return st; }
    *out = tmp;
    return ODX_OK;
}

static odx_status_t odx_schema_enc_kv_u16(odx_cbor_enc_t *enc, const char *key, uint16_t val) {
    odx_status_t st = odx_cbor_enc_cstr(enc, key);
    return (st == ODX_OK) ? odx_cbor_enc_uint(enc, val) : st;
}

static odx_status_t odx_schema_enc_field(odx_cbor_enc_t *enc, const odx_field_desc_t *f) {
    odx_status_t st = odx_cbor_enc_array(enc, 5U);
    if (st == ODX_OK) { st = odx_cbor_enc_uint(enc, f->field_id); }
    if (st == ODX_OK) { st = odx_cbor_enc_uint(enc, f->type); }
    if (st == ODX_OK) { st = odx_cbor_enc_uint(enc, f->offset); }
    if (st == ODX_OK) { st = odx_cbor_enc_uint(enc, f->size); }
    if (st == ODX_OK) { st = odx_cbor_enc_cstr(enc, f->name); }
    return st;
}

static odx_status_t odx_schema_enc_header(odx_cbor_enc_t *enc, const odx_schema_desc_t *schema, uint16_t id) {
    odx_status_t st = odx_cbor_enc_map(enc, 3U);
    if (st == ODX_OK) { st = odx_schema_enc_kv_u16(enc, "id", id); }
    if (st == ODX_OK) { st = odx_schema_enc_kv_u16(enc, "sz", schema->rec_size); }
    if (st == ODX_OK) { st = odx_cbor_enc_cstr(enc, "f"); }
    if (st == ODX_OK) { st = odx_cbor_enc_array(enc, schema->field_count); }
    return st;
}

odx_status_t odx_schema_encode_cbor(const odx_schema_desc_t *schema, uint8_t *out, size_t out_cap, size_t *out_len) {
    if ((schema == NULL) || (out == NULL) || (out_len == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_status_t st = odx_schema_validate(schema);
    if (st != ODX_OK) { return st; }
    uint16_t id = (schema->schema_id != 0U)
                      ? schema->schema_id
                      : odx_schema_compute_id(schema->rec_size, schema->fields, schema->field_count);

    odx_cbor_enc_t enc;
    odx_cbor_enc_init(&enc, out, out_cap);
    st = odx_schema_enc_header(&enc, schema, id);
    if (st != ODX_OK) { return st; }

    for (uint16_t i = 0U; i < schema->field_count; ++i) {
        st = odx_schema_enc_field(&enc, &schema->fields[i]);
        if (st != ODX_OK) { return st; }
    }

    *out_len = odx_cbor_enc_size(&enc);
    return ODX_OK;
}

static bool odx_key_eq(const char *k, size_t klen, const char *lit) {
    size_t lit_len = strlen(lit);
    return (klen == lit_len) && (memcmp(k, lit, lit_len) == 0);
}

static bool odx_schema_field_bounds_ok(const uint64_t uvals[4], const char *fname, size_t fname_len) {
    if ((uvals[0] > 0xFFFFULL) || (uvals[1] > 0xFFULL) || (uvals[2] > 0xFFFFULL) || (uvals[3] > 0xFFFFULL)) {
        return false;
    }
    return (fname != NULL) && (fname_len > 0U) && (fname_len < ODX_SCHEMA_NAME_MAX) &&
           (memchr(fname, '\0', fname_len) == NULL);
}

static odx_status_t odx_schema_decode_field(odx_cbor_dec_t *dec, odx_field_desc_t *out) {
    size_t elem_cnt = 0U;
    odx_status_t st = odx_cbor_dec_get_array(dec, &elem_cnt);
    if ((st != ODX_OK) || (elem_cnt != 5U)) { return (st != ODX_OK) ? st : ODX_ERR_SCHEMA_INVALID; }

    uint64_t uvals[4] = {0ULL, 0ULL, 0ULL, 0ULL};
    for (size_t i = 0U; i < 4U; ++i) {
        st = odx_cbor_dec_get_uint(dec, &uvals[i]);
        if (st != ODX_OK) { return st; }
    }
    const char *fname = NULL;
    size_t fname_len = 0U;
    st = odx_cbor_dec_get_text(dec, &fname, &fname_len);
    if (st != ODX_OK) { return st; }
    if (!odx_schema_field_bounds_ok(uvals, fname, fname_len)) { return ODX_ERR_SCHEMA_INVALID; }

    memset(out, 0, sizeof(*out));
    out->field_id = (uint16_t)uvals[0];
    out->type = (uint8_t)uvals[1];
    out->offset = (uint16_t)uvals[2];
    out->size = (uint16_t)uvals[3];
    memcpy(out->name, fname, fname_len);
    out->name[fname_len] = '\0';
    return ODX_OK;
}

typedef struct {
    uint64_t sid;
    uint64_t rsz;
    size_t fcnt;
    bool got_id;
    bool got_sz;
    bool got_f;
    odx_field_desc_t *fields_buf;
    uint16_t fields_cap;
} odx_schema_dec_acc_t;

static odx_status_t odx_schema_decode_fields_arr(odx_cbor_dec_t *dec, odx_schema_dec_acc_t *acc) {
    odx_status_t st = odx_cbor_dec_get_array(dec, &acc->fcnt);
    if (st != ODX_OK) { return st; }
    if ((acc->fcnt == 0U) || (acc->fcnt > ODX_SCHEMA_MAX_FIELDS)) { return ODX_ERR_SCHEMA_INVALID; }
    if (acc->fcnt > (size_t)acc->fields_cap) { return ODX_ERR_BUFFER_TOO_SMALL; }
    for (size_t fi = 0U; fi < acc->fcnt; ++fi) {
        st = odx_schema_decode_field(dec, &acc->fields_buf[fi]);
        if (st != ODX_OK) { return st; }
    }
    acc->got_f = true;
    return ODX_OK;
}

static odx_status_t odx_schema_decode_kv(odx_cbor_dec_t *dec, const char *k, size_t klen, odx_schema_dec_acc_t *acc) {
    if (odx_key_eq(k, klen, "id")) {
        odx_status_t st = odx_cbor_dec_get_uint(dec, &acc->sid);
        if (st == ODX_OK) { acc->got_id = true; }
        return st;
    }
    if (odx_key_eq(k, klen, "sz")) {
        odx_status_t st = odx_cbor_dec_get_uint(dec, &acc->rsz);
        if (st == ODX_OK) { acc->got_sz = true; }
        return st;
    }
    if (odx_key_eq(k, klen, "f")) { return odx_schema_decode_fields_arr(dec, acc); }
    return odx_cbor_dec_skip(dec);
}

static odx_status_t odx_schema_finalize_decoded(const odx_schema_dec_acc_t *acc, odx_field_desc_t *fields_buf,
                                                odx_schema_desc_t *out_schema) {
    if (!acc->got_id || !acc->got_sz || !acc->got_f || (acc->sid == 0ULL) || (acc->sid > 0xFFFFULL) ||
        (acc->rsz == 0ULL) || (acc->rsz > 0xFFFFULL)) {
        return ODX_ERR_SCHEMA_INVALID;
    }
    out_schema->schema_id = (uint16_t)acc->sid;
    out_schema->rec_size = (uint16_t)acc->rsz;
    out_schema->field_count = (uint16_t)acc->fcnt;
    out_schema->fields = fields_buf;
    return odx_schema_validate(out_schema);
}

odx_status_t odx_schema_decode_cbor(const uint8_t *buf, size_t len, odx_field_desc_t *fields_buf, uint16_t fields_cap,
                                    odx_schema_desc_t *out_schema) {
    if ((buf == NULL) || (fields_buf == NULL) || (out_schema == NULL)) { return ODX_ERR_INVALID_ARG; }
    odx_status_t st = odx_cbor_validate(buf, len);
    if (st != ODX_OK) { return st; }

    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, buf, len);
    size_t pairs = 0U;
    st = odx_cbor_dec_get_map(&dec, &pairs);
    if (st != ODX_OK) { return st; }

    odx_schema_dec_acc_t acc = {0ULL, 0ULL, 0U, false, false, false, fields_buf, fields_cap};
    for (size_t i = 0U; i < pairs; ++i) {
        const char *k = NULL;
        size_t klen = 0U;
        st = odx_cbor_dec_get_text(&dec, &k, &klen);
        if (st == ODX_OK) { st = odx_schema_decode_kv(&dec, k, klen, &acc); }
        if (st != ODX_OK) { return st; }
    }
    return odx_schema_finalize_decoded(&acc, fields_buf, out_schema);
}

odx_status_t odx_schema_find_field(const odx_schema_desc_t *schema, const char *name, uint16_t *out_idx) {
    if ((schema == NULL) || (schema->fields == NULL) || (name == NULL) || (out_idx == NULL)) {
        return ODX_ERR_INVALID_ARG;
    }
    for (uint16_t i = 0U; i < schema->field_count; ++i) {
        if (strcmp(schema->fields[i].name, name) == 0) {
            *out_idx = i;
            return ODX_OK;
        }
    }
    return ODX_ERR_SCHEMA_UNKNOWN;
}

static odx_status_t odx_schema_read_unsigned(uint8_t type, uint16_t size, const uint8_t *src, uint64_t *out_u64) {
    uint16_t w = (type == (uint8_t)ODX_FIELD_BITMASK) ? size : odx_field_type_default_size((odx_field_type_t)type);
    if (w == 1U) {
        *out_u64 = src[0];
    } else if (w == 2U) {
        *out_u64 = odx_le_read_u16(src);
    } else if (w == 4U) {
        *out_u64 = odx_le_read_u32(src);
    } else if (w == 8U) {
        *out_u64 = odx_le_read_u64(src);
    } else {
        return ODX_ERR_SCHEMA_INVALID;
    }
    return ODX_OK;
}

static odx_status_t odx_schema_read_signed(uint8_t type, const uint8_t *src, int64_t *out_i64) {
    if (type == (uint8_t)ODX_FIELD_I8) {
        *out_i64 = (int64_t)((uint64_t)src[0] ^ 0x80ULL) - 128;
    } else if (type == (uint8_t)ODX_FIELD_I16) {
        *out_i64 = odx_le_read_i16(src);
    } else if (type == (uint8_t)ODX_FIELD_I32) {
        *out_i64 = odx_le_read_i32(src);
    } else {
        *out_i64 = odx_le_read_i64(src);
    }
    return ODX_OK;
}

static odx_status_t odx_schema_read_nonint(const odx_field_desc_t *f, const uint8_t *src, odx_field_val_t *out_val) {
    if (f->type == (uint8_t)ODX_FIELD_F32) { return odx_f32_le_read(src, &out_val->v.f32); }
    if (f->type == (uint8_t)ODX_FIELD_F64) { return odx_f64_le_read(src, &out_val->v.f64); }
    if (f->type == (uint8_t)ODX_FIELD_BYTES) {
        out_val->v.bytes.ptr = src;
        out_val->v.bytes.len = f->size;
        return ODX_OK;
    }
    return ODX_ERR_SCHEMA_INVALID;
}

static odx_status_t odx_schema_read_typed(const odx_field_desc_t *f, const uint8_t *src, odx_field_val_t *out_val) {
    if ((f->type == (uint8_t)ODX_FIELD_U8) || (f->type == (uint8_t)ODX_FIELD_U16) ||
        (f->type == (uint8_t)ODX_FIELD_U32) || (f->type == (uint8_t)ODX_FIELD_U64) ||
        (f->type == (uint8_t)ODX_FIELD_BITMASK)) {
        return odx_schema_read_unsigned(f->type, f->size, src, &out_val->v.u64);
    }
    if ((f->type == (uint8_t)ODX_FIELD_I8) || (f->type == (uint8_t)ODX_FIELD_I16) ||
        (f->type == (uint8_t)ODX_FIELD_I32) || (f->type == (uint8_t)ODX_FIELD_I64)) {
        return odx_schema_read_signed(f->type, src, &out_val->v.i64);
    }
    return odx_schema_read_nonint(f, src, out_val);
}

odx_status_t odx_schema_read_field(const odx_schema_desc_t *schema, uint16_t field_idx, const uint8_t *rec,
                                   uint16_t rec_len, odx_field_val_t *out_val) {
    if ((schema == NULL) || (schema->fields == NULL) || (rec == NULL) || (out_val == NULL) ||
        (field_idx >= schema->field_count)) {
        return ODX_ERR_INVALID_ARG;
    }
    const odx_field_desc_t *f = &schema->fields[field_idx];
    if ((rec_len < schema->rec_size) || (((uint32_t)f->offset + (uint32_t)f->size) > (uint32_t)rec_len)) {
        return ODX_ERR_BAD_LENGTH;
    }
    memset(out_val, 0, sizeof(*out_val));
    out_val->type = f->type;
    return odx_schema_read_typed(f, rec + f->offset, out_val);
}
