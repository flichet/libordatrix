-- SPDX-License-Identifier: Apache-2.0
-- Ordatrix (libordatrix) Wireshark Lua Dissector (v1.0.0)
-- Decodes 24-byte LE header (hdr_crc8 HEC + packed 24-bit flags/len), payloads (incl. BUF_SINGLE 0x44),
-- optional trailing 2-byte dst_node_id (ODX_FLAG_ADDRESSED), and 1/2/4-byte CRC trailer across all 4 profiles.

local odx_proto = Proto("ordatrix", "Ordatrix Industrial Binary Protocol")
local bitop = bit or bit32

local msg_types = {
    [0x01] = "TELEMETRY_BATCH", [0x02] = "TELEMETRY_FRAG",
    [0x10] = "HEARTBEAT",       [0x11] = "ACK",            [0x12] = "NACK",
    [0x20] = "SCHEMA_REQ",      [0x21] = "SCHEMA_RESP",
    [0x30] = "CMD_EXEC",        [0x31] = "CMD_PREPARE",    [0x32] = "CMD_PREPARE_ACK",
    [0x33] = "CMD_COMMIT",      [0x34] = "CMD_CANCEL",
    [0x40] = "BLOB_START",      [0x41] = "BLOB_CHUNK",     [0x42] = "BLOB_FINISH",
    [0x43] = "BLOB_ABORT",      [0x44] = "BUF_SINGLE",
}

local crc_profiles = {
    [0] = "CRC-32C (4 B)",
    [1] = "CRC-8-Fast (1 B)",
    [2] = "CRC-16-K4 (2 B)",
    [3] = "CRC-32-K6 (4 B)",
}

local nack_reasons = {
    [0]  = "NONE",          [1]  = "BAD_VERSION",      [2]  = "BAD_MSG_TYPE",
    [3]  = "BAD_NODE_ID",   [4]  = "BAD_LENGTH",       [5]  = "BAD_CRC",
    [6]  = "INVALID_PAYLOAD", [7] = "NOT_FINITE",      [8]  = "SBO_NOT_ARMED",
    [9]  = "SBO_BAD_TOKEN", [10] = "SBO_CMD_MISMATCH", [11] = "SBO_EXPIRED",
    [12] = "SCHEMA_UNKNOWN",[13] = "BLOB_STATE",       [14] = "BLOB_OFFSET",
    [15] = "BLOB_CRC",      [16] = "REJECTED",         [17] = "OUT_OF_RANGE",
    [18] = "READ_ONLY",     [19] = "TOO_LARGE",        [20] = "BUSY",
}

local sys_schema_cmds = {
    [0xFF00] = "SYS_HELLO",
    [0xFF01] = "SYS_PARAM_WRITE",
    [0xFF02] = "SYS_STREAM_CFG",
    [0xFF03] = "SYS_EVENT_PUSH",
    [0xFF10] = "SCHEMA_STREAM",
    [0xFF11] = "SCHEMA_LOG",
}

local event_push_kinds = {
    [1] = "STREAM",
    [2] = "LOG",
}

local f_magic         = ProtoField.uint16("ordatrix.magic", "Magic", base.HEX)
local f_proto_ver     = ProtoField.uint8("ordatrix.proto_ver", "Protocol Version", base.DEC)
local f_msg_type      = ProtoField.uint8("ordatrix.msg_type", "Message Type", base.HEX, msg_types)
local f_node_id       = ProtoField.uint16("ordatrix.node_id", "Node ID", base.DEC)
local f_schema_cmd    = ProtoField.uint16("ordatrix.schema_or_cmd", "Schema / Cmd / Blob Type", base.HEX, sys_schema_cmds)
local f_boot_id       = ProtoField.uint32("ordatrix.boot_id", "Boot ID", base.HEX)
local f_seq_req       = ProtoField.uint32("ordatrix.seq_or_req_id", "Seq / Request ID", base.DEC)
local f_tick_ms       = ProtoField.uint32("ordatrix.tick_ms", "Tick (ms)", base.DEC)
local f_flags         = ProtoField.uint16("ordatrix.flags", "Flags", base.HEX)
local f_flag_frag     = ProtoField.bool("ordatrix.flags.fragmented", "Fragmented", 16, nil, 0x0001)
local f_flag_resp     = ProtoField.bool("ordatrix.flags.is_response", "Is Response", 16, nil, 0x0002)
local f_flag_idemp    = ProtoField.bool("ordatrix.flags.idempotent_hit", "Idempotent Hit", 16, nil, 0x0004)
local f_flag_hback    = ProtoField.bool("ordatrix.flags.heartbeat_ack", "Heartbeat ACK", 16, nil, 0x0008)
local f_flag_deferred = ProtoField.bool("ordatrix.flags.deferred_crc", "Deferred CRC", 16, nil, 0x0010)
local f_flag_addr     = ProtoField.bool("ordatrix.flags.addressed", "Addressed", 16, nil, 0x0020)
local f_flag_tickus   = ProtoField.bool("ordatrix.flags.tick_us", "Tick us (Reserved)", 16, nil, 0x0040)
local f_flag_auth     = ProtoField.bool("ordatrix.flags.auth", "Auth (Reserved)", 16, nil, 0x0080)
local f_flag_crc_prof = ProtoField.uint16("ordatrix.flags.crc_profile", "CRC Profile", base.DEC, crc_profiles, 0x0300)
local f_flag_hd6      = ProtoField.bool("ordatrix.flags.strict_hd6", "Strict HD=6", 16, nil, 0x0400)
local f_flag_res11    = ProtoField.bool("ordatrix.flags.reserved_11", "Reserved Bit 11", 16, nil, 0x0800)
local f_payload_len   = ProtoField.uint16("ordatrix.payload_len", "Payload Length", base.DEC)
local f_hdr_crc8      = ProtoField.uint8("ordatrix.hdr_crc8", "Header CRC-8K/3 HEC", base.HEX)
local f_hdr_crc_valid = ProtoField.bool("ordatrix.hdr_crc8.valid", "Header CRC Valid")

local f_batch_recsz   = ProtoField.uint16("ordatrix.batch.rec_size", "Record Size", base.DEC)
local f_batch_reccnt  = ProtoField.uint16("ordatrix.batch.rec_count", "Record Count", base.DEC)
local f_batch_ttl     = ProtoField.uint16("ordatrix.batch.ttl_ms", "TTL (ms)", base.DEC)
local f_rec_tick      = ProtoField.uint32("ordatrix.batch.rec_tick_ms", "Record Tick (ms)", base.DEC)
local f_rec_data      = ProtoField.bytes("ordatrix.batch.rec_data", "Record Data")

local f_frag_gid      = ProtoField.uint32("ordatrix.frag.group_id", "Fragment Group ID", base.HEX)
local f_frag_total_sz = ProtoField.uint16("ordatrix.frag.total_size", "Total Record Size", base.DEC)
local f_frag_idx      = ProtoField.uint16("ordatrix.frag.part_idx", "Part Index", base.DEC)
local f_frag_total    = ProtoField.uint16("ordatrix.frag.part_total", "Part Total", base.DEC)
local f_frag_ttl      = ProtoField.uint16("ordatrix.frag.ttl_ms", "TTL (ms)", base.DEC)
local f_frag_data     = ProtoField.bytes("ordatrix.frag.data", "Fragment Data")

local f_ack_status    = ProtoField.int32("ordatrix.ack.status", "Status Code", base.DEC)
local f_nack_reason   = ProtoField.uint16("ordatrix.nack.reason", "NACK Reason", base.DEC, nack_reasons)
local f_nack_status   = ProtoField.int32("ordatrix.nack.status", "Status Code", base.DEC)
local f_sbo_token     = ProtoField.uint64("ordatrix.sbo.prepare_token", "Prepare Token", base.HEX)
local f_sbo_ttl       = ProtoField.uint32("ordatrix.sbo.ttl_ms", "Prepare TTL (ms)", base.DEC)

local f_blob_sz       = ProtoField.uint32("ordatrix.blob.total_size", "BLOB Total Size", base.DEC)
local f_blob_crc      = ProtoField.uint32("ordatrix.blob.expected_crc", "BLOB Expected CRC-32C", base.HEX)
local f_blob_off      = ProtoField.uint32("ordatrix.blob.offset", "BLOB Chunk Offset", base.DEC)
local f_blob_len      = ProtoField.uint16("ordatrix.blob.data_len", "BLOB Chunk Length", base.DEC)
local f_blob_data     = ProtoField.bytes("ordatrix.blob.data", "BLOB Chunk Data")
local f_blob_reason   = ProtoField.int32("ordatrix.blob.abort_reason", "BLOB Abort Reason", base.DEC)

local f_ev_kind       = ProtoField.uint8("ordatrix.event_push.kind", "Event Kind", base.DEC, event_push_kinds)
local f_ev_tick       = ProtoField.uint32("ordatrix.event_push.tick_ms", "Original Tick (ms)", base.DEC)
local f_ev_rec        = ProtoField.bytes("ordatrix.event_push.rec", "Event Record")
local f_ev_entry_id   = ProtoField.uint16("ordatrix.event_push.entry_id", "Entry ID", base.DEC)
local f_ev_val_type   = ProtoField.uint8("ordatrix.event_push.val_type", "Value Type", base.DEC)
local f_ev_val_raw    = ProtoField.bytes("ordatrix.event_push.scalar_le", "Scalar LE (8 B)")
local f_ev_log_lvl    = ProtoField.uint8("ordatrix.event_push.log_level", "Log Level", base.DEC)
local f_ev_log_txt    = ProtoField.string("ordatrix.event_push.log_text", "Log Text")

local f_arq_magic     = ProtoField.uint16("ordatrix.arq.magic", "ARQ Magic", base.HEX)
local f_arq_flags     = ProtoField.uint8("ordatrix.arq.flags", "ARQ Flags", base.HEX)
local f_arq_seq       = ProtoField.uint8("ordatrix.arq.seq", "ARQ Seq", base.DEC)
local f_arq_ack       = ProtoField.uint8("ordatrix.arq.ack_seq", "ARQ Ack Seq", base.DEC)
local f_arq_sack      = ProtoField.uint8("ordatrix.arq.sack_mask", "ARQ SACK Mask", base.HEX)
local f_arq_epoch     = ProtoField.uint16("ordatrix.arq.epoch_id", "ARQ Epoch ID", base.HEX)
local f_arq_plen      = ProtoField.uint16("ordatrix.arq.payload_len", "ARQ Payload Len", base.DEC)
local f_arq_tag       = ProtoField.uint8("ordatrix.arq.peer_tag", "ARQ Peer Tag", base.HEX)
local f_arq_hcrc8     = ProtoField.uint8("ordatrix.arq.hdr_crc8", "ARQ Header CRC-8K/3", base.HEX)

local f_payload       = ProtoField.bytes("ordatrix.payload", "Payload Bytes")
local f_dst_node_id   = ProtoField.uint16("ordatrix.dst_node_id", "Destination Node ID", base.DEC)
local f_crc8          = ProtoField.uint8("ordatrix.crc8", "Trailer CRC-8", base.HEX)
local f_crc16         = ProtoField.uint16("ordatrix.crc16", "Trailer CRC-16", base.HEX)
local f_crc32         = ProtoField.uint32("ordatrix.crc32", "Trailer CRC-32", base.HEX)
local f_crc_valid     = ProtoField.bool("ordatrix.crc.valid", "Trailer CRC Valid")

odx_proto.fields = {
    f_magic, f_proto_ver, f_msg_type, f_node_id, f_schema_cmd, f_boot_id, f_seq_req, f_tick_ms,
    f_flags, f_flag_frag, f_flag_resp, f_flag_idemp, f_flag_hback, f_flag_deferred,
    f_flag_addr, f_flag_tickus, f_flag_auth, f_flag_crc_prof, f_flag_hd6, f_flag_res11,
    f_payload_len, f_hdr_crc8, f_hdr_crc_valid,
    f_batch_recsz, f_batch_reccnt, f_batch_ttl, f_rec_tick, f_rec_data,
    f_frag_gid, f_frag_total_sz, f_frag_idx, f_frag_total, f_frag_ttl, f_frag_data,
    f_ack_status, f_nack_reason, f_nack_status, f_sbo_token, f_sbo_ttl,
    f_blob_sz, f_blob_crc, f_blob_off, f_blob_len, f_blob_data, f_blob_reason,
    f_ev_kind, f_ev_tick, f_ev_rec, f_ev_entry_id, f_ev_val_type, f_ev_val_raw, f_ev_log_lvl, f_ev_log_txt,
    f_arq_magic, f_arq_flags, f_arq_seq, f_arq_ack, f_arq_sack, f_arq_epoch, f_arq_plen, f_arq_tag, f_arq_hcrc8,
    f_payload, f_dst_node_id, f_crc8, f_crc16, f_crc32, f_crc_valid
}

local function to_u32(v) return (v < 0) and (v + 4294967296) or v end

local function make_tbl(rpoly, mask)
    local t = {}
    for i = 0, 255 do
        local c = i
        for _ = 1, 8 do
            c = (bitop.band(c, 1) == 1) and bitop.bxor(bitop.rshift(c, 1), rpoly) or bitop.rshift(c, 1)
        end
        t[i] = mask and bitop.band(c, mask) or c
    end
    return t
end

local tbl_crc32c, tbl_crc32k6 = make_tbl(0x82F63B78), make_tbl(0x992C1A4C)
local tbl_crc16k4, tbl_crc8k3 = make_tbl(0xD745), make_tbl(0xB2, 0xFF)

local function compute_crc32(tvb, len, tbl)
    local crc = 0xFFFFFFFF
    for idx = 0, len - 1 do
        local b = tvb(idx, 1):uint()
        crc = bitop.bxor(bitop.rshift(crc, 8), tbl[bitop.band(bitop.bxor(crc, b), 0xFF)])
    end
    return to_u32(bitop.bxor(crc, 0xFFFFFFFF))
end

local function compute_crc16k4(tvb, len)
    local crc = 0xFFFF
    for idx = 0, len - 1 do
        local b = tvb(idx, 1):uint()
        local ti = bitop.band(bitop.bxor(crc, b), 0xFF)
        crc = bitop.band(bitop.bxor(bitop.rshift(crc, 8), tbl_crc16k4[ti]), 0xFFFF)
    end
    return bitop.bxor(crc, 0xFFFF)
end

local function compute_crc8k3(tvb, len)
    local crc = 0xFF
    for idx = 0, len - 1 do
        crc = tbl_crc8k3[bitop.bxor(crc, tvb(idx, 1):uint())]
    end
    return bitop.bxor(crc, 0xFF)
end

local function crc_meta(profile)
    if profile == 1 then return 1, f_crc8 elseif profile == 2 then return 2, f_crc16 else return 4, f_crc32 end
end

local function decode_word24(tvb)
    local w24 = tvb(20, 1):uint() + tvb(21, 1):uint() * 256 + tvb(22, 1):uint() * 65536
    local flags = bitop.band(w24, 0x0FFF)
    return flags, bitop.rshift(w24, 12), bitop.band(bitop.rshift(flags, 8), 0x03)
end

local function decode_link_rec(rtree, rtvb, is_log)
    local rlen = rtvb:len()
    if not is_log and rlen == 12 then
        rtree:add_le(f_ev_entry_id, rtvb(0, 2))
        rtree:add(f_ev_val_type, rtvb(2, 1))
        rtree:add(f_ev_val_raw, rtvb(4, 8))
    elseif is_log and rlen >= 2 then
        local tlen = rtvb(1, 1):uint()
        rtree:add(f_ev_log_lvl, rtvb(0, 1))
        if (2 + tlen) <= rlen and tlen > 0 then rtree:add(f_ev_log_txt, rtvb(2, tlen)) end
    end
end

local function verify_trailer_crc(tvb, tree, body_len, prof)
    local crc_len, crc_field = crc_meta(prof)
    local wire_crc = (crc_len == 1) and tvb(body_len, 1):uint() or tvb(body_len, crc_len):le_uint()
    local calc_crc = (prof == 1) and compute_crc8k3(tvb, body_len)
        or ((prof == 2) and compute_crc16k4(tvb, body_len)
        or compute_crc32(tvb, body_len, (prof == 3) and tbl_crc32k6 or tbl_crc32c))
    local crc_item = tree:add_le(crc_field, tvb(body_len, crc_len))
    local valid_item = tree:add(f_crc_valid, wire_crc == calc_crc)
    valid_item:set_generated(true)
    if wire_crc ~= calc_crc then
        local fmt = (crc_len == 1) and " [BAD, expected 0x%02X]" or ((crc_len == 2) and " [BAD, expected 0x%04X]" or " [BAD, expected 0x%08X]")
        crc_item:append_text(string.format(fmt, calc_crc))
    else
        crc_item:append_text(string.format(" [OK: %s]", crc_profiles[prof] or "CRC-32C"))
    end
end

local dissect_frame

local function dissect_arq_frame(tvb, pinfo, tree, base_off)
    local tvb_len = tvb:len()
    if tvb_len < 13 then
        if pinfo.can_desegment and pinfo.can_desegment > 0 then
            pinfo.desegment_offset = base_off
            pinfo.desegment_len = DESEGMENT_ONE_MORE_SEGMENT or -1
            return -1
        end
        return 0
    end
    local flags = tvb(2, 1):uint()
    local prof = bitop.band(bitop.rshift(flags, 2), 0x03)
    local plen = tvb(8, 2):le_uint()
    local crc_len = select(1, crc_meta(prof))
    local frame_len = 12 + plen + crc_len
    if frame_len > 4096 then return 0 end
    if tvb_len < frame_len then
        if pinfo.can_desegment and pinfo.can_desegment > 0 and tvb(11, 1):uint() == compute_crc8k3(tvb, 11) then
            pinfo.desegment_offset = base_off
            pinfo.desegment_len = frame_len - tvb_len
            return -1
        end
        return 0
    end
    local pnames = { [0] = "DATA", [1] = "ACK", [2] = "RST_SYN", [3] = "RST_ACK" }
    local ptype = bitop.band(flags, 0x03)
    pinfo.cols.protocol = "Ordatrix-ARQ"
    pinfo.cols.info = string.format("AQ %s Seq=%u Ack=%u Epoch=0x%04X Len=%u", pnames[ptype] or "?",
        tvb(3, 1):uint(), tvb(4, 1):uint(), tvb(6, 2):le_uint(), plen)
    local sub = tree:add(odx_proto, tvb(0, frame_len), "Micro-ARQ Frame (AQ)")
    sub:add_le(f_arq_magic, tvb(0, 2)); sub:add(f_arq_flags, tvb(2, 1)); sub:add(f_arq_seq, tvb(3, 1))
    sub:add(f_arq_ack, tvb(4, 1)); sub:add(f_arq_sack, tvb(5, 1)); sub:add_le(f_arq_epoch, tvb(6, 2))
    sub:add_le(f_arq_plen, tvb(8, 2)); sub:add(f_arq_tag, tvb(10, 1))
    local wh = tvb(11, 1):uint()
    local ch = compute_crc8k3(tvb, 11)
    local hi = sub:add(f_arq_hcrc8, tvb(11, 1))
    hi:append_text((wh == ch) and " [OK]" or string.format(" [BAD, expected 0x%02X]", ch))
    if plen > 0 then
        local pt = tvb(12, plen)
        sub:add(f_payload, pt)
        if plen >= 25 and pt(0, 2):le_uint() == 0x584F then dissect_frame(pt:tvb(), pinfo, sub, 0) end
    end
    verify_trailer_crc(tvb, sub, 12 + plen, prof)
    return frame_len
end

dissect_frame = function(tvb, pinfo, tree, base_off)
    local tvb_len = tvb:len()
    if tvb_len >= 2 and tvb(0, 2):le_uint() == 0x5141 then
        return dissect_arq_frame(tvb, pinfo, tree, base_off)
    end
    local can_deseg = pinfo.can_desegment and pinfo.can_desegment > 0
    if tvb_len < 25 then
        local maybe_hdr = (tvb_len == 1 and tvb(0, 1):uint() == 0x4F) or
                          (tvb_len >= 2 and tvb(0, 2):le_uint() == 0x584F)
        if can_deseg and maybe_hdr then
            pinfo.desegment_offset = base_off
            pinfo.desegment_len = DESEGMENT_ONE_MORE_SEGMENT or -1
            return -1
        end
        return 0
    end
    if tvb(0, 2):le_uint() ~= 0x584F then
        return 0
    end

    local flags, pay_len, prof = decode_word24(tvb)
    local crc_len, crc_field = crc_meta(prof)
    local is_addr = (bitop.band(flags, 0x0020) ~= 0)
    local addr_len = is_addr and 2 or 0
    local frame_len = 24 + pay_len + addr_len + crc_len
    if frame_len > 4096 then
        return 0
    end
    if tvb_len < frame_len then
        if can_deseg and tvb(2, 1):uint() == 1 and
           tvb(23, 1):uint() == compute_crc8k3(tvb, 23) then
            pinfo.desegment_offset = base_off
            pinfo.desegment_len = frame_len - tvb_len
            return -1
        end
        return 0
    end

    local msg_type = tvb(3, 1):uint()
    local schema_cmd = tvb(6, 2):le_uint()
    pinfo.cols.protocol = "Ordatrix"
    local mname = msg_types[msg_type] or string.format("UNKNOWN(0x%02X)", msg_type)
    local node_id = tvb(4, 2):le_uint()
    local seq_req = tvb(12, 4):le_uint()
    local dst_suffix = is_addr and string.format(" Dst=%u", tvb(24 + pay_len, 2):le_uint()) or ""
    pinfo.cols.info = string.format("%s Node=%u%s Seq/Req=%u Len=%u", mname, node_id, dst_suffix, seq_req, pay_len)

    local subtree = tree:add(odx_proto, tvb(0, frame_len), "Ordatrix Frame")
    local hdr_tree = subtree:add(tvb(0, 24), "Header (24 B)")
    hdr_tree:add_le(f_magic, tvb(0, 2))
    hdr_tree:add(f_proto_ver, tvb(2, 1))
    hdr_tree:add(f_msg_type, tvb(3, 1))
    hdr_tree:add_le(f_node_id, tvb(4, 2))
    local schema_item = hdr_tree:add_le(f_schema_cmd, tvb(6, 2))
    if schema_cmd >= 0xFE01 and schema_cmd <= 0xFEFF then
        schema_item:append_text(string.format(" [SYS_ENUM_SCHEMA: Enum=%u]", schema_cmd - 0xFE00))
    elseif schema_cmd >= 0x8000 and schema_cmd <= 0xFDFF then
        schema_item:append_text(string.format(" [SYS_BROWSE: Cursor=%u]", schema_cmd - 0x8000))
    end
    hdr_tree:add_le(f_boot_id, tvb(8, 4))
    hdr_tree:add_le(f_seq_req, tvb(12, 4))
    hdr_tree:add_le(f_tick_ms, tvb(16, 4))

    local flag_tree = hdr_tree:add_le(f_flags, tvb(20, 2), flags)
    flag_tree:add_le(f_flag_frag, tvb(20, 2))
    flag_tree:add_le(f_flag_resp, tvb(20, 2))
    flag_tree:add_le(f_flag_idemp, tvb(20, 2))
    flag_tree:add_le(f_flag_hback, tvb(20, 2))
    flag_tree:add_le(f_flag_deferred, tvb(20, 2))
    flag_tree:add_le(f_flag_addr, tvb(20, 2))
    flag_tree:add_le(f_flag_tickus, tvb(20, 2))
    flag_tree:add_le(f_flag_auth, tvb(20, 2))
    flag_tree:add_le(f_flag_crc_prof, tvb(20, 2))
    flag_tree:add_le(f_flag_hd6, tvb(20, 2))
    flag_tree:add_le(f_flag_res11, tvb(20, 2))
    hdr_tree:add(f_payload_len, tvb(21, 2), pay_len)

    local wire_hec = tvb(23, 1):uint()
    local calc_hec = compute_crc8k3(tvb, 23)
    local hec_item = hdr_tree:add(f_hdr_crc8, tvb(23, 1))
    local hec_valid = hdr_tree:add(f_hdr_crc_valid, wire_hec == calc_hec)
    hec_valid:set_generated(true)
    hec_item:append_text((wire_hec == calc_hec) and " [OK]" or string.format(" [BAD, expected 0x%02X]", calc_hec))

    if pay_len > 0 then
        local pay_tvb = tvb(24, pay_len)
        local ptree = subtree:add(f_payload, pay_tvb)
        if msg_type == 0x01 and pay_len >= 8 then
            local rec_sz = pay_tvb(0, 2):le_uint()
            local rec_cnt = pay_tvb(2, 2):le_uint()
            ptree:add_le(f_batch_recsz, pay_tvb(0, 2))
            ptree:add_le(f_batch_reccnt, pay_tvb(2, 2))
            ptree:add_le(f_batch_ttl, pay_tvb(4, 2))
            local off = 8
            for i = 1, rec_cnt do
                if off + 4 + rec_sz <= pay_len then
                    local rtree = ptree:add(pay_tvb(off, 4 + rec_sz), string.format("Record %u", i))
                    rtree:add_le(f_rec_tick, pay_tvb(off, 4))
                    local dt = pay_tvb(off + 4, rec_sz)
                    rtree:add(f_rec_data, dt)
                    if schema_cmd == 0xFF10 or schema_cmd == 0xFF11 then
                        decode_link_rec(rtree, dt, schema_cmd == 0xFF11)
                    end
                    off = off + 4 + rec_sz
                end
            end
        elseif msg_type == 0x02 and pay_len >= 12 then
            ptree:add_le(f_frag_gid, pay_tvb(0, 4))
            ptree:add_le(f_frag_total_sz, pay_tvb(4, 2))
            ptree:add_le(f_frag_idx, pay_tvb(6, 2))
            ptree:add_le(f_frag_total, pay_tvb(8, 2))
            ptree:add_le(f_frag_ttl, pay_tvb(10, 2))
            if pay_len > 12 then
                ptree:add(f_frag_data, pay_tvb(12, pay_len - 12))
            end
        elseif msg_type == 0x11 and pay_len == 4 then
            ptree:add_le(f_ack_status, pay_tvb(0, 4))
        elseif msg_type == 0x12 and pay_len == 8 then
            ptree:add_le(f_nack_reason, pay_tvb(0, 2))
            ptree:add_le(f_nack_status, pay_tvb(4, 4))
        elseif msg_type == 0x30 and schema_cmd == 0xFF03 and pay_len >= 5 then
            local evk = pay_tvb(0, 1):uint()
            ptree:add(f_ev_kind, pay_tvb(0, 1))
            ptree:add_le(f_ev_tick, pay_tvb(1, 4))
            if pay_len > 5 then
                local er = pay_tvb(5, pay_len - 5)
                ptree:add(f_ev_rec, er)
                if evk == 1 or evk == 2 then decode_link_rec(ptree, er, evk == 2) end
            end
        elseif msg_type == 0x32 and pay_len == 12 then
            ptree:add_le(f_sbo_token, pay_tvb(0, 8))
            ptree:add_le(f_sbo_ttl, pay_tvb(8, 4))
        elseif msg_type == 0x33 and pay_len == 8 then
            ptree:add_le(f_sbo_token, pay_tvb(0, 8))
        elseif (msg_type == 0x40 or msg_type == 0x42) and pay_len == 8 then
            ptree:add_le(f_blob_sz, pay_tvb(0, 4))
            ptree:add_le(f_blob_crc, pay_tvb(4, 4))
        elseif msg_type == 0x41 and pay_len >= 8 then
            ptree:add_le(f_blob_off, pay_tvb(0, 4))
            local dlen = pay_tvb(4, 2):le_uint()
            local b_item = ptree:add_le(f_blob_len, pay_tvb(4, 2))
            if (8 + dlen) ~= pay_len then
                b_item:append_text(" [INVALID: mismatch with payload_len - 8]")
            end
            if pay_len > 8 then
                ptree:add(f_blob_data, pay_tvb(8, pay_len - 8))
            end
        elseif msg_type == 0x43 and pay_len == 4 then
            ptree:add_le(f_blob_reason, pay_tvb(0, 4))
        end
    elseif msg_type == 0x43 then
        local ai = subtree:add(tvb(0, 24), "BLOB Abort (0 B reason omitted)")
        ai:set_generated(true)
    end

    if is_addr then
        local dst_tvb = tvb(24 + pay_len, 2)
        local dst_id = dst_tvb:le_uint()
        local d_item = subtree:add_le(f_dst_node_id, dst_tvb)
        if dst_id == 0 then
            d_item:append_text(" [INVALID: 0x0000 forbidden]")
        elseif dst_id == 0xFFFF then
            d_item:append_text(" [BROADCAST]")
        end
    end

    local body_len = 24 + pay_len + addr_len
    verify_trailer_crc(tvb, subtree, body_len, prof)
    return frame_len
end

function odx_proto.dissector(tvb, pinfo, tree)
    local offset = 0
    local total = tvb:len()
    while offset < total do
        local consumed = dissect_frame(tvb(offset):tvb(), pinfo, tree, offset)
        if consumed < 0 then
            return total
        elseif consumed == 0 then
            break
        end
        offset = offset + consumed
    end
    return offset
end

local function heur_check(tvb, pinfo, tree)
    local n = tvb:len()
    local is_ox = (n >= 25 and tvb(0, 2):le_uint() == 0x584F and tvb(2, 1):uint() == 1 and
        tvb(23, 1):uint() == compute_crc8k3(tvb, 23))
    local is_aq = (n >= 13 and tvb(0, 2):le_uint() == 0x5141 and tvb(11, 1):uint() == compute_crc8k3(tvb, 11))
    if not is_ox and not is_aq then return false end
    odx_proto.dissector(tvb, pinfo, tree)
    return true
end

odx_proto:register_heuristic("udp", heur_check)
odx_proto:register_heuristic("tcp", heur_check)

odx_proto.prefs.udp_port = Pref.uint("Datagram (UDP) Port", 0, "Optional Ordatrix datagram UDP port (0 = heuristic)")
odx_proto.prefs.tcp_port = Pref.uint("Stream (TCP) Port", 0, "Optional Ordatrix session TCP port (0 = heuristic)")

local reg_udp_port = 0
local reg_tcp_port = 0

function odx_proto.prefs_changed()
    local udp_table = DissectorTable.get("udp.port")
    local tcp_table = DissectorTable.get("tcp.port")
    if reg_udp_port > 0 then udp_table:remove(reg_udp_port, odx_proto) end
    if reg_tcp_port > 0 then tcp_table:remove(reg_tcp_port, odx_proto) end
    reg_udp_port = odx_proto.prefs.udp_port
    reg_tcp_port = odx_proto.prefs.tcp_port
    if reg_udp_port > 0 then udp_table:add(reg_udp_port, odx_proto) end
    if reg_tcp_port > 0 then tcp_table:add(reg_tcp_port, odx_proto) end
end
