/*
 * dp_codec.c - DP 业务点 TLV 编解码参考实现（C99，无动态内存）
 */
#include "dp_codec.h"

#include <stdio.h>
#include <string.h>

/* ---------- 小端读写 ---------- */

static uint16_t get_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get_le32(const uint8_t *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

/*
 * 返回定长值字节数；0 表示变长（STRING）；-1 表示类型非法或描述表缺 vlen。
 * desc_vlen 只在 BYTES 时使用。
 */
static int type_fixed_len(uint8_t type, uint8_t desc_vlen)
{
    switch (type) {
    case DP_TYPE_U8:
    case DP_TYPE_I8:
    case DP_TYPE_BOOL:
    case DP_TYPE_ENUM:
        return 1;
    case DP_TYPE_U16:
    case DP_TYPE_I16:
        return 2;
    case DP_TYPE_U32:
        return 4;
    case DP_TYPE_VERSION3:
        return 3;
    case DP_TYPE_BYTES:
        return (desc_vlen > 0) ? (int)desc_vlen : -1;
    case DP_TYPE_STRING:
        return 0;
    default:
        return -1;
    }
}

/* ---------- 点位构造 ---------- */

void dp_item_clear(dp_item_t *it)
{
    if (it) {
        memset(it, 0, sizeof(*it));
    }
}

void dp_item_u8(dp_item_t *it, uint8_t dpid, uint8_t val)
{
    dp_item_clear(it);
    it->dpid = dpid;
    it->type = DP_TYPE_U8;
    it->len = 1;
    it->v.u8 = val;
}

void dp_item_i8(dp_item_t *it, uint8_t dpid, int8_t val)
{
    dp_item_clear(it);
    it->dpid = dpid;
    it->type = DP_TYPE_I8;
    it->len = 1;
    it->v.i8 = val;
}

void dp_item_u16(dp_item_t *it, uint8_t dpid, uint16_t val)
{
    dp_item_clear(it);
    it->dpid = dpid;
    it->type = DP_TYPE_U16;
    it->len = 2;
    it->v.u16 = val;
}

void dp_item_i16(dp_item_t *it, uint8_t dpid, int16_t val)
{
    dp_item_clear(it);
    it->dpid = dpid;
    it->type = DP_TYPE_I16;
    it->len = 2;
    it->v.i16 = val;
}

void dp_item_u32(dp_item_t *it, uint8_t dpid, uint32_t val)
{
    dp_item_clear(it);
    it->dpid = dpid;
    it->type = DP_TYPE_U32;
    it->len = 4;
    it->v.u32 = val;
}

void dp_item_bool(dp_item_t *it, uint8_t dpid, uint8_t val)
{
    dp_item_clear(it);
    it->dpid = dpid;
    it->type = DP_TYPE_BOOL;
    it->len = 1;
    it->v.u8 = val ? 1u : 0u;
}

void dp_item_enum(dp_item_t *it, uint8_t dpid, uint8_t val)
{
    dp_item_clear(it);
    it->dpid = dpid;
    it->type = DP_TYPE_ENUM;
    it->len = 1;
    it->v.u8 = val;
}

void dp_item_version3(dp_item_t *it, uint8_t dpid,
                      uint8_t major, uint8_t minor, uint8_t patch)
{
    dp_item_clear(it);
    it->dpid = dpid;
    it->type = DP_TYPE_VERSION3;
    it->len = 3;
    it->v.b[0] = major;
    it->v.b[1] = minor;
    it->v.b[2] = patch;
}

void dp_item_bytes(dp_item_t *it, uint8_t dpid,
                   const uint8_t *data, uint8_t len)
{
    dp_item_clear(it);
    it->dpid = dpid;
    it->type = DP_TYPE_BYTES;
    it->len = len;
    it->bytes = data;
}

void dp_item_string(dp_item_t *it, uint8_t dpid,
                    const uint8_t *data, uint8_t len)
{
    dp_item_clear(it);
    it->dpid = dpid;
    it->type = DP_TYPE_STRING;
    it->len = len;
    it->bytes = data;
}

const dp_desc_t *dp_desc_find(const dp_desc_t *table, size_t table_n,
                              uint8_t dpid)
{
    size_t i;

    if (!table) {
        return NULL;
    }
    for (i = 0; i < table_n; i++) {
        if (table[i].dpid == dpid) {
            return &table[i];
        }
    }
    return NULL;
}

const dp_desc_t *dp_desc_find_by_name(const dp_desc_t *table, size_t table_n,
                                      const char *name)
{
    size_t i;

    if (!table || !name) {
        return NULL;
    }
    for (i = 0; i < table_n; i++) {
        if (table[i].name && strcmp(table[i].name, name) == 0) {
            return &table[i];
        }
    }
    return NULL;
}

/* ---------- TLV 编码 ---------- */

int dp_tlv_encode(const dp_item_t *items, size_t cnt,
                  uint8_t *out, size_t cap, size_t *out_len)
{
    size_t pos = 0;
    size_t i;

    if ((!items && cnt > 0) || (!out && cap > 0)) {
        return DP_ERR_ARG;
    }

    for (i = 0; i < cnt; i++) {
        const dp_item_t *it = &items[i];
        int exp = type_fixed_len(it->type, it->len);
        uint8_t tlen;

        if (exp < 0) {
            return DP_ERR_RANGE;
        }
        if (it->type != DP_TYPE_BYTES && it->type != DP_TYPE_STRING &&
            it->len != (uint8_t)exp) {
            return DP_ERR_RANGE;
        }
        if (it->type == DP_TYPE_BOOL && it->v.u8 > 1u) {
            return DP_ERR_RANGE;
        }
        if (it->len > 254u) { /* len 字段 = 1 + 值字节数，必须 ≤ 255 */
            return DP_ERR_RANGE;
        }
        if ((it->type == DP_TYPE_BYTES || it->type == DP_TYPE_STRING) &&
            it->len > 0 && it->bytes == NULL) {
            return DP_ERR_ARG;
        }
        if (pos + 2u + it->len > cap) {
            return DP_ERR_SPACE;
        }

        tlen = (uint8_t)(it->len + 1u);
        out[pos++] = it->dpid;
        out[pos++] = tlen;

        switch (it->type) {
        case DP_TYPE_U8:
        case DP_TYPE_BOOL:
        case DP_TYPE_ENUM:
            out[pos] = it->v.u8;
            break;
        case DP_TYPE_I8:
            out[pos] = (uint8_t)it->v.i8;
            break;
        case DP_TYPE_U16:
            put_le16(&out[pos], it->v.u16);
            break;
        case DP_TYPE_I16:
            put_le16(&out[pos], (uint16_t)it->v.i16);
            break;
        case DP_TYPE_U32:
            put_le32(&out[pos], it->v.u32);
            break;
        case DP_TYPE_VERSION3:
            out[pos + 0] = it->v.b[0];
            out[pos + 1] = it->v.b[1];
            out[pos + 2] = it->v.b[2];
            break;
        case DP_TYPE_BYTES:
        case DP_TYPE_STRING:
            if (it->len > 0) {
                memcpy(&out[pos], it->bytes, it->len);
            }
            break;
        default:
            return DP_ERR_RANGE;
        }
        pos += it->len;
    }

    if (out_len) {
        *out_len = pos;
    }
    return DP_OK;
}

/* ---------- TLV 解码 ---------- */

int dp_tlv_decode(const uint8_t *buf, size_t len,
                  const dp_desc_t *table, size_t table_n,
                  int allow_unknown,
                  dp_item_t *out, size_t cap, size_t *out_cnt)
{
    size_t pos = 0;
    size_t n = 0;

    if ((!buf && len > 0) || (!out && cap > 0) || !out_cnt) {
        return DP_ERR_ARG;
    }

    while (pos < len) {
        uint8_t dpid, tlen, vlen;
        const uint8_t *val;
        const dp_desc_t *desc;
        dp_item_t *it;
        int exp;

        if (len - pos < 2u) {
            return DP_ERR_FORMAT;
        }
        dpid = buf[pos + 0];
        tlen = buf[pos + 1];
        if (tlen < 1u) {
            return DP_ERR_FORMAT;
        }
        vlen = (uint8_t)(tlen - 1u);
        if (len - pos - 2u < vlen) {
            return DP_ERR_FORMAT;
        }
        val = &buf[pos + 2u];

        desc = dp_desc_find(table, table_n, dpid);
        if (!desc) {
            if (!allow_unknown) {
                return DP_ERR_UNKNOWN;
            }
            pos += 2u + vlen;
            continue;
        }

        exp = type_fixed_len(desc->type, desc->vlen);
        if (exp < 0) {
            return DP_ERR_FORMAT;
        }
        if (exp > 0 && vlen != (uint8_t)exp) {
            return DP_ERR_FORMAT;
        }
        if (n >= cap) {
            return DP_ERR_SPACE;
        }

        it = &out[n];
        dp_item_clear(it);
        it->dpid = dpid;
        it->type = desc->type;
        it->len = vlen;

        switch (desc->type) {
        case DP_TYPE_U8:
        case DP_TYPE_ENUM:
            it->v.u8 = val[0];
            break;
        case DP_TYPE_I8:
            it->v.i8 = (int8_t)val[0];
            break;
        case DP_TYPE_BOOL:
            if (val[0] > 1u) {
                return DP_ERR_RANGE;
            }
            it->v.u8 = val[0];
            break;
        case DP_TYPE_U16:
            it->v.u16 = get_le16(val);
            break;
        case DP_TYPE_I16:
            it->v.i16 = (int16_t)get_le16(val);
            break;
        case DP_TYPE_U32:
            it->v.u32 = get_le32(val);
            break;
        case DP_TYPE_VERSION3:
            it->v.b[0] = val[0];
            it->v.b[1] = val[1];
            it->v.b[2] = val[2];
            break;
        case DP_TYPE_BYTES:
        case DP_TYPE_STRING:
            it->bytes = (vlen > 0) ? val : NULL;
            break;
        default:
            return DP_ERR_FORMAT;
        }

        n++;
        pos += 2u + vlen;
    }

    *out_cnt = n;
    return DP_OK;
}

/* ---------- JSON 键值输出 ---------- */

int dp_json_kv_emit(const dp_item_t *it, const dp_desc_t *desc,
                    char *out, size_t cap, size_t *out_len)
{
    int n = 0;
    size_t i;

    if (!it || !desc || !desc->name || !out || cap == 0u) {
        return DP_ERR_ARG;
    }
    if (it->dpid != desc->dpid ||
        it->type != desc->type) {
        return DP_ERR_ARG;
    }

    {
        int exp = type_fixed_len(desc->type, desc->vlen);
        if (exp < 0) {
            return DP_ERR_ARG;
        }
        if (desc->type != DP_TYPE_STRING && it->len != (uint8_t)exp) {
            return DP_ERR_ARG;
        }
    }

    if ((it->type == DP_TYPE_BYTES || it->type == DP_TYPE_STRING) &&
        it->len > 0 && it->bytes == NULL) {
        return DP_ERR_ARG;
    }

    switch (it->type) {
    case DP_TYPE_U8:
        n = snprintf(out, cap, "\"%s\":%u", desc->name, (unsigned)it->v.u8);
        break;
    case DP_TYPE_I8:
        n = snprintf(out, cap, "\"%s\":%d", desc->name, (int)it->v.i8);
        break;
    case DP_TYPE_U16:
        n = snprintf(out, cap, "\"%s\":%u", desc->name, (unsigned)it->v.u16);
        break;
    case DP_TYPE_I16:
        n = snprintf(out, cap, "\"%s\":%d", desc->name, (int)it->v.i16);
        break;
    case DP_TYPE_U32:
        n = snprintf(out, cap, "\"%s\":%lu", desc->name,
                     (unsigned long)it->v.u32);
        break;
    case DP_TYPE_BOOL:
        n = snprintf(out, cap, "\"%s\":%u", desc->name,
                     (unsigned)(it->v.u8 ? 1u : 0u));
        break;
    case DP_TYPE_ENUM:
        n = snprintf(out, cap, "\"%s\":%u", desc->name, (unsigned)it->v.u8);
        break;
    case DP_TYPE_VERSION3:
        n = snprintf(out, cap, "\"%s\":\"%u.%u.%u\"", desc->name,
                     (unsigned)it->v.b[0], (unsigned)it->v.b[1],
                     (unsigned)it->v.b[2]);
        break;
    case DP_TYPE_BYTES: {
        size_t p = (size_t)snprintf(out, cap, "\"%s\":[", desc->name);
        if (p >= cap) {
            return DP_ERR_SPACE;
        }
        for (i = 0; i < it->len; i++) {
            n = snprintf(out + p, cap - p, "%s%u", (i == 0u) ? "" : ",",
                         (unsigned)it->bytes[i]);
            if (n < 0 || (size_t)n >= cap - p) {
                return DP_ERR_SPACE;
            }
            p += (size_t)n;
        }
        n = snprintf(out + p, cap - p, "]");
        if (n < 0 || (size_t)n >= cap - p) {
            return DP_ERR_SPACE;
        }
        n = (int)(p + (size_t)n);
        break;
    }
    case DP_TYPE_STRING: {
        static const char hex[] = "0123456789ABCDEF";
        size_t p = (size_t)snprintf(out, cap, "\"%s\":\"", desc->name);
        if (p >= cap) {
            return DP_ERR_SPACE;
        }
        for (i = 0; i < it->len; i++) {
            if (p + 2u >= cap) {
                return DP_ERR_SPACE;
            }
            out[p++] = hex[(it->bytes[i] >> 4) & 0x0Fu];
            out[p++] = hex[it->bytes[i] & 0x0Fu];
        }
        if (p + 1u >= cap) {
            return DP_ERR_SPACE;
        }
        out[p++] = '"';
        out[p] = '\0';
        n = (int)p;
        break;
    }
    default:
        return DP_ERR_RANGE;
    }

    if (n < 0 || (size_t)n >= cap) {
        return DP_ERR_SPACE;
    }
    if (out_len) {
        *out_len = (size_t)n;
    }
    return DP_OK;
}

/* ---------- cmd4 读请求 ---------- */

int dp_cmd4_req_encode(const dp_item_t *items, size_t cnt,
                       uint8_t *out, size_t cap, size_t *out_len)
{
    size_t i;

    if ((!items && cnt > 0) || !out || cnt > 255u) {
        return DP_ERR_ARG;
    }
    if (cnt > DP_ITEM_MAX) {
        return DP_ERR_RANGE;
    }
    if (1u + cnt > cap) {
        return DP_ERR_SPACE;
    }
    out[0] = (uint8_t)cnt;
    for (i = 0; i < cnt; i++) {
        out[1u + i] = items[i].dpid;
    }
    if (out_len) {
        *out_len = 1u + cnt;
    }
    return DP_OK;
}

int dp_cmd4_req_decode(const uint8_t *buf, size_t len,
                       dp_item_t *out, size_t cap, size_t *out_cnt)
{
    size_t cnt;
    size_t i;

    if (!buf || !out || !out_cnt) {
        return DP_ERR_ARG;
    }
    if (len < 1u) {
        return DP_ERR_FORMAT;
    }
    cnt = buf[0];
    if (cnt > DP_ITEM_MAX) {
        return DP_ERR_RANGE;
    }
    if (len != 1u + cnt) {
        return DP_ERR_FORMAT;
    }
    if (cnt > cap) {
        return DP_ERR_SPACE;
    }
    for (i = 0; i < cnt; i++) {
        dp_item_clear(&out[i]);
        out[i].dpid = buf[1u + i];
    }
    *out_cnt = cnt;
    return DP_OK;
}

const char *dp_strerror(int err)
{
    switch (err) {
    case DP_OK:          return "ok";
    case DP_ERR_ARG:     return "invalid argument";
    case DP_ERR_SPACE:   return "buffer too small";
    case DP_ERR_FORMAT:  return "malformed tlv";
    case DP_ERR_RANGE:   return "value out of range";
    case DP_ERR_UNKNOWN: return "unknown dp";
    case DP_ERR_RO:      return "read-only dp";
    default:             return "unknown error";
    }
}
