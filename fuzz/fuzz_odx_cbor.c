/* SPDX-License-Identifier: Apache-2.0 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ordatrix/ordatrix.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if ((data == NULL) || (size == 0U)) { return 0; }

    (void)odx_cbor_validate(data, size);

    odx_cbor_dec_t dec;
    odx_cbor_dec_init(&dec, data, size);
    odx_cbor_type_t tp = ODX_CBOR_TYPE_NULL;
    if (odx_cbor_dec_peek_type(&dec, &tp) == ODX_OK) {
        uint64_t u = 0ULL;
        int64_t s = 0;
        const uint8_t *bp = NULL;
        const char *sp = NULL;
        size_t n = 0U;
        bool b = false;
        float f32 = 0.0F;
        double f64 = 0.0;
        (void)odx_cbor_dec_get_uint(&dec, &u);
        (void)odx_cbor_dec_get_int(&dec, &s);
        (void)odx_cbor_dec_get_bytes(&dec, &bp, &n);
        (void)odx_cbor_dec_get_text(&dec, &sp, &n);
        (void)odx_cbor_dec_get_array(&dec, &n);
        (void)odx_cbor_dec_get_map(&dec, &n);
        (void)odx_cbor_dec_get_bool(&dec, &b);
        (void)odx_cbor_dec_get_null(&dec);
        (void)odx_cbor_dec_get_f32(&dec, &f32);
        (void)odx_cbor_dec_get_f64(&dec, &f64);
    }

    odx_cbor_dec_init(&dec, data, size);
    while (odx_cbor_dec_remaining(&dec) > 0U) {
        if (odx_cbor_dec_skip(&dec) != ODX_OK) { break; }
    }

    odx_field_desc_t fields[ODX_SCHEMA_MAX_FIELDS];
    odx_schema_desc_t schema;
    if (odx_schema_decode_cbor(data, size, fields, ODX_SCHEMA_MAX_FIELDS, &schema) == ODX_OK) {
        uint16_t rec_len = (uint16_t)((size > 256U) ? 256U : size);
        for (uint16_t i = 0U; i < schema.field_count; ++i) {
            odx_field_val_t val;
            (void)odx_schema_read_field(&schema, i, data, rec_len, &val);
        }
    }
    return 0;
}
