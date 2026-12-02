/*
 * dp_codec.h - DP 业务点 TLV 编解码参考实现
 *
 * 线格式（每个业务点）:
 *   dpid(1) | len(1) | value(len-1)
 *   len = 1 + 值字节数
 *
 * 规则与点位清单见《DP业务点表》。
 * 本文件只做编解码，不包含命令帧（0xA5）、分片（0xA6）与 MQTT。
 */
#ifndef DP_CODEC_H
#define DP_CODEC_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DP_TLV_MAX   240u   /* 单个逻辑帧 payload 上限 */
#define DP_ITEM_MAX  16u    /* 一条命令最多点位数（cmd4 读请求规则） */

typedef enum {
    DP_TYPE_U8 = 1,
    DP_TYPE_I8,
    DP_TYPE_U16,
    DP_TYPE_I16,
    DP_TYPE_U32,
    DP_TYPE_BOOL,
    DP_TYPE_ENUM,
    DP_TYPE_VERSION3,   /* u8[3] major.minor.patch */
    DP_TYPE_BYTES,      /* 定长字节串，长度由描述表 vlen 指定 */
    DP_TYPE_STRING      /* 变长字节串，JSON 侧为 hex 字符串 */
} dp_type_t;

typedef enum {
    DP_OK = 0,
    DP_ERR_ARG = -1,
    DP_ERR_SPACE = -2,
    DP_ERR_FORMAT = -3,
    DP_ERR_RANGE = -4,
    DP_ERR_UNKNOWN = -5,
    DP_ERR_RO = -6
} dp_err_t;

/* 描述表：固件里按产品线裁剪，只保留用到的点 */
typedef struct {
    uint8_t dpid;
    uint8_t type;       /* dp_type_t */
    uint8_t rw;         /* 0 = R, 1 = RW */
    uint8_t vlen;       /* 定长值字节数；STRING 填 0 */
    const char *name;   /* MQTT JSON 字段名 */
    const char *role;   /* DP 表「角色」列：report_period / alert_state /
                           time_valid / cache_*；无角色填 NULL */
    uint8_t read_all;   /* DP 表「读全部」列：1 = 参与 cmd4 读全部，0 = 拉取型 */
} dp_desc_t;

/* 一个业务点的值；BYTES/STRING 的 bytes 指向源缓冲，不拥有内存 */
typedef struct {
    uint8_t dpid;
    uint8_t type;
    uint8_t len;        /* 值字节数 */
    union {
        uint8_t  u8;
        int8_t   i8;
        uint16_t u16;
        int16_t  i16;
        uint32_t u32;
        uint8_t  b[8];  /* VERSION3 等短字节串 */
    } v;
    const uint8_t *bytes; /* BYTES / STRING 使用；len 为 0 时为 NULL */
} dp_item_t;

void dp_item_clear(dp_item_t *it);
void dp_item_u8(dp_item_t *it, uint8_t dpid, uint8_t val);
void dp_item_i8(dp_item_t *it, uint8_t dpid, int8_t val);
void dp_item_u16(dp_item_t *it, uint8_t dpid, uint16_t val);
void dp_item_i16(dp_item_t *it, uint8_t dpid, int16_t val);
void dp_item_u32(dp_item_t *it, uint8_t dpid, uint32_t val);
void dp_item_bool(dp_item_t *it, uint8_t dpid, uint8_t val);
void dp_item_enum(dp_item_t *it, uint8_t dpid, uint8_t val);
void dp_item_version3(dp_item_t *it, uint8_t dpid,
                      uint8_t major, uint8_t minor, uint8_t patch);
void dp_item_bytes(dp_item_t *it, uint8_t dpid,
                   const uint8_t *data, uint8_t len);
void dp_item_string(dp_item_t *it, uint8_t dpid,
                    const uint8_t *data, uint8_t len);

/* 按 dpid 查点位定义（表已按产品线裁剪，dpid 表内唯一）。 */
const dp_desc_t *dp_desc_find(const dp_desc_t *table, size_t table_n,
                              uint8_t dpid);
/* 按 DP 名查点位定义（MQTT `params` 用）。 */
const dp_desc_t *dp_desc_find_by_name(const dp_desc_t *table, size_t table_n,
                                      const char *name);

/*
 * 把点位列表编码为 TLV 序列。
 * 返回 DP_OK；out_len 为写入字节数（可不传）。
 * 失败：DP_ERR_ARG 参数错、DP_ERR_SPACE 缓冲不足、DP_ERR_RANGE 类型/长度不符。
 */
int dp_tlv_encode(const dp_item_t *items, size_t cnt,
                  uint8_t *out, size_t cap, size_t *out_len);

/*
 * 解码 TLV 序列。
 * table/table_n 用于校验类型与长度；allow_unknown：
 *   1 = 跳过未知点位（cmd4 读全部的场景）
 *   0 = 遇到未知点位返回 DP_ERR_UNKNOWN（cmd4 写入的场景）
 * 返回 DP_OK；out_cnt 为解析出的点位数。
 */
int dp_tlv_decode(const uint8_t *buf, size_t len,
                  const dp_desc_t *table, size_t table_n,
                  int allow_unknown,
                  dp_item_t *out, size_t cap, size_t *out_cnt);

/*
 * 把一个点位输出为 MQTT JSON 的键值片段，如 `"temp":253`。
 * VERSION3 -> "1.2.0"；BYTES -> [1,0,0,0]；STRING -> "A1B2"。
 * 不输出外层花括号；调用方负责拼接。
 */
int dp_json_kv_emit(const dp_item_t *it, const dp_desc_t *desc,
                    char *out, size_t cap, size_t *out_len);

/*
 * cmd4 读请求的 payload：cnt(1) | dpid × cnt。
 * 只关心点位编号，不关心值；解码出的 item 只填 dpid。
 */
int dp_cmd4_req_encode(const dp_item_t *items, size_t cnt,
                       uint8_t *out, size_t cap, size_t *out_len);
int dp_cmd4_req_decode(const uint8_t *buf, size_t len,
                       dp_item_t *out, size_t cap, size_t *out_cnt);

const char *dp_strerror(int err);

#ifdef __cplusplus
}
#endif

#endif /* DP_CODEC_H */
