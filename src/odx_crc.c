/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_crc.h"

#if !defined(ODX_CRC32C_SMALL_TABLE) || (ODX_CRC32C_SMALL_TABLE == 0)
static const uint32_t k_odx_crc32c_table[256] = {
    0x00000000U, 0xF26B8303U, 0xE13B70F7U, 0x1350F3F4U, 0xC79A971FU, 0x35F1141CU, 0x26A1E7E8U, 0xD4CA64EBU, 0x8AD958CFU,
    0x78B2DBCCU, 0x6BE22838U, 0x9989AB3BU, 0x4D43CFD0U, 0xBF284CD3U, 0xAC78BF27U, 0x5E133C24U, 0x105EC76FU, 0xE235446CU,
    0xF165B798U, 0x030E349BU, 0xD7C45070U, 0x25AFD373U, 0x36FF2087U, 0xC494A384U, 0x9A879FA0U, 0x68EC1CA3U, 0x7BBCEF57U,
    0x89D76C54U, 0x5D1D08BFU, 0xAF768BBCU, 0xBC267848U, 0x4E4DFB4BU, 0x20BD8EDEU, 0xD2D60DDDU, 0xC186FE29U, 0x33ED7D2AU,
    0xE72719C1U, 0x154C9AC2U, 0x061C6936U, 0xF477EA35U, 0xAA64D611U, 0x580F5512U, 0x4B5FA6E6U, 0xB93425E5U, 0x6DFE410EU,
    0x9F95C20DU, 0x8CC531F9U, 0x7EAEB2FAU, 0x30E349B1U, 0xC288CAB2U, 0xD1D83946U, 0x23B3BA45U, 0xF779DEAEU, 0x05125DADU,
    0x1642AE59U, 0xE4292D5AU, 0xBA3A117EU, 0x4851927DU, 0x5B016189U, 0xA96AE28AU, 0x7DA08661U, 0x8FCB0562U, 0x9C9BF696U,
    0x6EF07595U, 0x417B1DBCU, 0xB3109EBFU, 0xA0406D4BU, 0x522BEE48U, 0x86E18AA3U, 0x748A09A0U, 0x67DAFA54U, 0x95B17957U,
    0xCBA24573U, 0x39C9C670U, 0x2A993584U, 0xD8F2B687U, 0x0C38D26CU, 0xFE53516FU, 0xED03A29BU, 0x1F682198U, 0x5125DAD3U,
    0xA34E59D0U, 0xB01EAA24U, 0x42752927U, 0x96BF4DCCU, 0x64D4CECFU, 0x77843D3BU, 0x85EFBE38U, 0xDBFC821CU, 0x2997011FU,
    0x3AC7F2EBU, 0xC8AC71E8U, 0x1C661503U, 0xEE0D9600U, 0xFD5D65F4U, 0x0F36E6F7U, 0x61C69362U, 0x93AD1061U, 0x80FDE395U,
    0x72966096U, 0xA65C047DU, 0x5437877EU, 0x4767748AU, 0xB50CF789U, 0xEB1FCBADU, 0x197448AEU, 0x0A24BB5AU, 0xF84F3859U,
    0x2C855CB2U, 0xDEEEDFB1U, 0xCDBE2C45U, 0x3FD5AF46U, 0x7198540DU, 0x83F3D70EU, 0x90A324FAU, 0x62C8A7F9U, 0xB602C312U,
    0x44694011U, 0x5739B3E5U, 0xA55230E6U, 0xFB410CC2U, 0x092A8FC1U, 0x1A7A7C35U, 0xE811FF36U, 0x3CDB9BDDU, 0xCEB018DEU,
    0xDDE0EB2AU, 0x2F8B6829U, 0x82F63B78U, 0x709DB87BU, 0x63CD4B8FU, 0x91A6C88CU, 0x456CAC67U, 0xB7072F64U, 0xA457DC90U,
    0x563C5F93U, 0x082F63B7U, 0xFA44E0B4U, 0xE9141340U, 0x1B7F9043U, 0xCFB5F4A8U, 0x3DDE77ABU, 0x2E8E845FU, 0xDCE5075CU,
    0x92A8FC17U, 0x60C37F14U, 0x73938CE0U, 0x81F80FE3U, 0x55326B08U, 0xA759E80BU, 0xB4091BFFU, 0x466298FCU, 0x1871A4D8U,
    0xEA1A27DBU, 0xF94AD42FU, 0x0B21572CU, 0xDFEB33C7U, 0x2D80B0C4U, 0x3ED04330U, 0xCCBBC033U, 0xA24BB5A6U, 0x502036A5U,
    0x4370C551U, 0xB11B4652U, 0x65D122B9U, 0x97BAA1BAU, 0x84EA524EU, 0x7681D14DU, 0x2892ED69U, 0xDAF96E6AU, 0xC9A99D9EU,
    0x3BC21E9DU, 0xEF087A76U, 0x1D63F975U, 0x0E330A81U, 0xFC588982U, 0xB21572C9U, 0x407EF1CAU, 0x532E023EU, 0xA145813DU,
    0x758FE5D6U, 0x87E466D5U, 0x94B49521U, 0x66DF1622U, 0x38CC2A06U, 0xCAA7A905U, 0xD9F75AF1U, 0x2B9CD9F2U, 0xFF56BD19U,
    0x0D3D3E1AU, 0x1E6DCDEEU, 0xEC064EEDU, 0xC38D26C4U, 0x31E6A5C7U, 0x22B65633U, 0xD0DDD530U, 0x0417B1DBU, 0xF67C32D8U,
    0xE52CC12CU, 0x1747422FU, 0x49547E0BU, 0xBB3FFD08U, 0xA86F0EFCU, 0x5A048DFFU, 0x8ECEE914U, 0x7CA56A17U, 0x6FF599E3U,
    0x9D9E1AE0U, 0xD3D3E1ABU, 0x21B862A8U, 0x32E8915CU, 0xC083125FU, 0x144976B4U, 0xE622F5B7U, 0xF5720643U, 0x07198540U,
    0x590AB964U, 0xAB613A67U, 0xB831C993U, 0x4A5A4A90U, 0x9E902E7BU, 0x6CFBAD78U, 0x7FAB5E8CU, 0x8DC0DD8FU, 0xE330A81AU,
    0x115B2B19U, 0x020BD8EDU, 0xF0605BEEU, 0x24AA3F05U, 0xD6C1BC06U, 0xC5914FF2U, 0x37FACCF1U, 0x69E9F0D5U, 0x9B8273D6U,
    0x88D28022U, 0x7AB90321U, 0xAE7367CAU, 0x5C18E4C9U, 0x4F48173DU, 0xBD23943EU, 0xF36E6F75U, 0x0105EC76U, 0x12551F82U,
    0xE03E9C81U, 0x34F4F86AU, 0xC69F7B69U, 0xD5CF889DU, 0x27A40B9EU, 0x79B737BAU, 0x8BDCB4B9U, 0x988C474DU, 0x6AE7C44EU,
    0xBE2DA0A5U, 0x4C4623A6U, 0x5F16D052U, 0xAD7D5351U};
#endif

static const uint32_t k_odx_crc32c_nibble[16] = {
    0x00000000U, 0x105EC76FU, 0x20BD8EDEU, 0x30E349B1U, 0x417B1DBCU, 0x5125DAD3U, 0x61C69362U, 0x7198540DU,
    0x82F63B78U, 0x92A8FC17U, 0xA24BB5A6U, 0xB21572C9U, 0xC38D26C4U, 0xD3D3E1ABU, 0xE330A81AU, 0xF36E6F75U};

uint32_t odx_crc32c_init(void) { return 0xFFFFFFFFU; }

uint32_t odx_crc32c_nibble_update(uint32_t crc, const void *data, size_t len) {
    if ((data == NULL) || (len == 0U)) { return crc; }
    const uint8_t *bytes = (const uint8_t *)data;
    for (size_t i = 0U; i < len; ++i) {
        uint8_t b = bytes[i];
        crc = (crc >> 4U) ^ k_odx_crc32c_nibble[(crc ^ (uint32_t)b) & 0x0FU];
        crc = (crc >> 4U) ^ k_odx_crc32c_nibble[(crc ^ ((uint32_t)b >> 4U)) & 0x0FU];
    }
    return crc;
}

uint32_t odx_crc32c_nibble(const void *data, size_t len) {
    uint32_t crc = odx_crc32c_init();
    crc = odx_crc32c_nibble_update(crc, data, len);
    return odx_crc32c_finalize(crc);
}

#if defined(ODX_CRC32C_SMALL_TABLE) && (ODX_CRC32C_SMALL_TABLE != 0)
uint32_t odx_crc32c_update(uint32_t crc, const void *data, size_t len) {
    return odx_crc32c_nibble_update(crc, data, len);
}
#else
uint32_t odx_crc32c_update(uint32_t crc, const void *data, size_t len) {
    if ((data == NULL) || (len == 0U)) { return crc; }
    const uint8_t *bytes = (const uint8_t *)data;
    for (size_t i = 0U; i < len; ++i) {
        uint8_t idx = (uint8_t)((crc ^ bytes[i]) & 0xFFU);
        crc = (crc >> 8U) ^ k_odx_crc32c_table[idx];
    }
    return crc;
}
#endif

uint32_t odx_crc32c_finalize(uint32_t crc) { return crc ^ 0xFFFFFFFFU; }

uint32_t odx_crc32c(const void *data, size_t len) {
    uint32_t crc = odx_crc32c_init();
    crc = odx_crc32c_update(crc, data, len);
    return odx_crc32c_finalize(crc);
}

/* Shared 16-byte nibble table for CRC-8K/3 (Koopman 0xA6, explicit 0x14D, reflected 0xB2). */
static const uint8_t k_odx_crc8_fast_nibble[16] = {0x00U, 0x4FU, 0x9EU, 0xD1U, 0x59U, 0x16U, 0xC7U, 0x88U,
                                                   0xB2U, 0xFDU, 0x2CU, 0x63U, 0xEBU, 0xA4U, 0x75U, 0x3AU};

uint8_t odx_crc8_fast_init(void) { return 0xFFU; }

uint8_t odx_crc8_fast_update(uint8_t crc, const void *data, size_t len) {
    if ((data == NULL) || (len == 0U)) { return crc; }
    const uint8_t *bytes = (const uint8_t *)data;
    for (size_t i = 0U; i < len; ++i) {
        uint8_t b = bytes[i];
        crc = (uint8_t)((crc >> 4U) ^ k_odx_crc8_fast_nibble[(crc ^ b) & 0x0FU]);
        crc = (uint8_t)((crc >> 4U) ^ k_odx_crc8_fast_nibble[(crc ^ (uint8_t)(b >> 4U)) & 0x0FU]);
    }
    return crc;
}

uint8_t odx_crc8_fast_finalize(uint8_t crc) { return (uint8_t)(crc ^ 0xFFU); }

uint8_t odx_crc8_fast(const void *data, size_t len) {
    uint8_t crc = odx_crc8_fast_init();
    crc = odx_crc8_fast_update(crc, data, len);
    return odx_crc8_fast_finalize(crc);
}

/* Koopman CRC-16F/4.2 (Koopman 0xD175, explicit 0x1A2EB, reflected 0xD745). */
static const uint16_t k_odx_crc16_k4_nibble[16] = {0x0000U, 0x449BU, 0x8936U, 0xCDADU, 0xBCE7U, 0xF87CU,
                                                   0x35D1U, 0x714AU, 0xD745U, 0x93DEU, 0x5E73U, 0x1AE8U,
                                                   0x6BA2U, 0x2F39U, 0xE294U, 0xA60FU};

uint16_t odx_crc16_k4_init(void) { return 0xFFFFU; }

uint16_t odx_crc16_k4_update(uint16_t crc, const void *data, size_t len) {
    if ((data == NULL) || (len == 0U)) { return crc; }
    const uint8_t *bytes = (const uint8_t *)data;
    for (size_t i = 0U; i < len; ++i) {
        uint8_t b = bytes[i];
        crc = (uint16_t)((crc >> 4U) ^ k_odx_crc16_k4_nibble[(crc ^ (uint16_t)b) & 0x0FU]);
        crc = (uint16_t)((crc >> 4U) ^ k_odx_crc16_k4_nibble[(crc ^ (uint16_t)(b >> 4U)) & 0x0FU]);
    }
    return crc;
}

uint16_t odx_crc16_k4_finalize(uint16_t crc) { return (uint16_t)(crc ^ 0xFFFFU); }

uint16_t odx_crc16_k4(const void *data, size_t len) {
    uint16_t crc = odx_crc16_k4_init();
    crc = odx_crc16_k4_update(crc, data, len);
    return odx_crc16_k4_finalize(crc);
}

/* Koopman CRC-32K/6.2 (Koopman 0x992C1A4C, explicit 0x132583499, reflected 0x992C1A4C). */
static const uint32_t k_odx_crc32_k6_nibble[16] = {
    0x00000000U, 0x8A099905U, 0x264B0693U, 0xAC429F96U, 0x4C960D26U, 0xC69F9423U, 0x6ADD0BB5U, 0xE0D492B0U,
    0x992C1A4CU, 0x13258349U, 0xBF671CDFU, 0x356E85DAU, 0xD5BA176AU, 0x5FB38E6FU, 0xF3F111F9U, 0x79F888FCU};

uint32_t odx_crc32_k6_init(void) { return 0xFFFFFFFFU; }

uint32_t odx_crc32_k6_update(uint32_t crc, const void *data, size_t len) {
    if ((data == NULL) || (len == 0U)) { return crc; }
    const uint8_t *bytes = (const uint8_t *)data;
    for (size_t i = 0U; i < len; ++i) {
        uint8_t b = bytes[i];
        crc = (crc >> 4U) ^ k_odx_crc32_k6_nibble[(crc ^ (uint32_t)b) & 0x0FU];
        crc = (crc >> 4U) ^ k_odx_crc32_k6_nibble[(crc ^ ((uint32_t)b >> 4U)) & 0x0FU];
    }
    return crc;
}

uint32_t odx_crc32_k6_finalize(uint32_t crc) { return crc ^ 0xFFFFFFFFU; }

uint32_t odx_crc32_k6(const void *data, size_t len) {
    uint32_t crc = odx_crc32_k6_init();
    crc = odx_crc32_k6_update(crc, data, len);
    return odx_crc32_k6_finalize(crc);
}

uint32_t odx_crc_compute(odx_crc_profile_t profile, const void *data, size_t len) {
    switch (profile) {
    case ODX_CRC32C:
        return odx_crc32c(data, len);
    case ODX_CRC8_FAST:
        return (uint32_t)odx_crc8_fast(data, len);
    case ODX_CRC16_K4:
        return (uint32_t)odx_crc16_k4(data, len);
    case ODX_CRC32_K6:
        return odx_crc32_k6(data, len);
    default:
        return 0U;
    }
}

static uint32_t odx_crc32_2seg(uint32_t init, uint32_t (*upd)(uint32_t, const void *, size_t),
                               uint32_t (*fin)(uint32_t), const void *seg1, size_t len1, const void *seg2,
                               size_t len2) {
    uint32_t crc = init;
    if (len1 > 0U) { crc = upd(crc, seg1, len1); }
    if (len2 > 0U) { crc = upd(crc, seg2, len2); }
    return fin(crc);
}

static uint32_t odx_crc8_2seg(const void *seg1, size_t len1, const void *seg2, size_t len2) {
    uint8_t crc = odx_crc8_fast_init();
    if (len1 > 0U) { crc = odx_crc8_fast_update(crc, seg1, len1); }
    if (len2 > 0U) { crc = odx_crc8_fast_update(crc, seg2, len2); }
    return (uint32_t)odx_crc8_fast_finalize(crc);
}

static uint32_t odx_crc16_2seg(const void *seg1, size_t len1, const void *seg2, size_t len2) {
    uint16_t crc = odx_crc16_k4_init();
    if (len1 > 0U) { crc = odx_crc16_k4_update(crc, seg1, len1); }
    if (len2 > 0U) { crc = odx_crc16_k4_update(crc, seg2, len2); }
    return (uint32_t)odx_crc16_k4_finalize(crc);
}

uint32_t odx_crc_compute_2seg(odx_crc_profile_t profile, const void *seg1, size_t len1, const void *seg2, size_t len2) {
    switch (profile) {
    case ODX_CRC32C:
        return odx_crc32_2seg(odx_crc32c_init(), odx_crc32c_update, odx_crc32c_finalize, seg1, len1, seg2, len2);
    case ODX_CRC8_FAST:
        return odx_crc8_2seg(seg1, len1, seg2, len2);
    case ODX_CRC16_K4:
        return odx_crc16_2seg(seg1, len1, seg2, len2);
    case ODX_CRC32_K6:
        return odx_crc32_2seg(odx_crc32_k6_init(), odx_crc32_k6_update, odx_crc32_k6_finalize, seg1, len1, seg2, len2);
    default:
        return 0U;
    }
}

uint8_t odx_crc_profile_size(odx_crc_profile_t profile) {
    switch (profile) {
    case ODX_CRC8_FAST:
        return 1U;
    case ODX_CRC16_K4:
        return 2U;
    case ODX_CRC32C:
    case ODX_CRC32_K6:
        return 4U;
    default:
        return 0U;
    }
}

uint16_t odx_crc_profile_max_frame(odx_crc_profile_t profile, bool strict_hd6) {
    switch (profile) {
    case ODX_CRC8_FAST:
        return strict_hd6 ? 0U : ODX_MAX_FRAME_SIZE;
    case ODX_CRC16_K4:
        return strict_hd6 ? 0U : 4095U;
    case ODX_CRC32C:
        return strict_hd6 ? 659U : ODX_MAX_FRAME_SIZE;
    case ODX_CRC32_K6:
        return ODX_MAX_FRAME_SIZE;
    default:
        return 0U;
    }
}
