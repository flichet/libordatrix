/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_version.h"
#include "ordatrix/odx_types.h"

#define ODX_VER_STR_(x) #x
#define ODX_VER_STR(x) ODX_VER_STR_(x)

const char *odx_version_string(void) {
    return ODX_VER_STR(ODX_VERSION_MAJOR_NUM) "." ODX_VER_STR(ODX_VERSION_MINOR_NUM) "." ODX_VER_STR(
        ODX_VERSION_PATCH_NUM);
}

uint32_t odx_version_packed(void) {
    return ((uint32_t)ODX_VERSION_MAJOR << 16U) | ((uint32_t)ODX_VERSION_MINOR << 8U) | (uint32_t)ODX_VERSION_PATCH;
}

const char *odx_status_str(odx_status_t st) {
#ifdef ODX_DISABLE_STATUS_STRINGS
    (void)st;
    return "";
#else
    typedef struct {
        odx_status_t code;
        char name[20];
    } odx_status_entry_t;
    static const odx_status_entry_t k_entries[] = {
        {ODX_OK, "OK"},
        {ODX_ERR_INVALID_ARG, "INVALID_ARG"},
        {ODX_ERR_BUFFER_TOO_SMALL, "BUFFER_TOO_SMALL"},
        {ODX_ERR_MTU_EXCEEDED, "MTU_EXCEEDED"},
        {ODX_ERR_BAD_MAGIC, "BAD_MAGIC"},
        {ODX_ERR_BAD_VERSION, "BAD_VERSION"},
        {ODX_ERR_BAD_MSG_TYPE, "BAD_MSG_TYPE"},
        {ODX_ERR_BAD_LENGTH, "BAD_LENGTH"},
        {ODX_ERR_BAD_CRC, "BAD_CRC"},
        {ODX_ERR_BAD_NODE_ID, "BAD_NODE_ID"},
        {ODX_ERR_BAD_BOOT_ID, "BAD_BOOT_ID"},
        {ODX_ERR_NOT_FINITE, "NOT_FINITE"},
        {ODX_ERR_STALE, "STALE"},
        {ODX_ERR_IO, "IO"},
        {ODX_ERR_TX_BUSY, "TX_BUSY"},
        {ODX_ERR_TIMEOUT, "TIMEOUT"},
        {ODX_ERR_SBO_NOT_ARMED, "SBO_NOT_ARMED"},
        {ODX_ERR_SBO_BAD_TOKEN, "SBO_BAD_TOKEN"},
        {ODX_ERR_SBO_CMD_MISMATCH, "SBO_CMD_MISMATCH"},
        {ODX_ERR_SBO_EXPIRED, "SBO_EXPIRED"},
        {ODX_ERR_CBOR_SYNTAX, "CBOR_SYNTAX"},
        {ODX_ERR_CBOR_TYPE, "CBOR_TYPE"},
        {ODX_ERR_CBOR_DEPTH, "CBOR_DEPTH"},
        {ODX_ERR_SCHEMA_UNKNOWN, "SCHEMA_UNKNOWN"},
        {ODX_ERR_SCHEMA_INVALID, "SCHEMA_INVALID"},
        {ODX_ERR_BLOB_STATE, "BLOB_STATE"},
        {ODX_ERR_BLOB_OFFSET, "BLOB_OFFSET"},
        {ODX_ERR_BLOB_CRC, "BLOB_CRC"},
        {ODX_ERR_REJECTED, "REJECTED"},
        {ODX_ERR_NOT_SUPPORTED, "NOT_SUPPORTED"},
        {ODX_ERR_INCOMPLETE, "INCOMPLETE"},
        {ODX_ERR_CBOR_MISSING, "CBOR_MISSING"},
        {ODX_ERR_OUT_OF_RANGE, "OUT_OF_RANGE"},
        {ODX_ERR_READ_ONLY, "READ_ONLY"},
        {ODX_ERR_TOO_LARGE, "TOO_LARGE"},
    };
    for (size_t i = 0U; i < (sizeof(k_entries) / sizeof(k_entries[0])); ++i) {
        if (k_entries[i].code == st) { return k_entries[i].name; }
    }
    return "UNKNOWN";
#endif
}
