// Minimal host-side stand-ins for the Zephyr APIs used by btparahub.cpp.
// Test-only: lets the hub logic run on a PC. Not part of any firmware build.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : ((v) > (hi) ? (hi) : (v)))
#define CONTAINER_OF(ptr, type, field) ((type *)(((char *)(ptr)) - offsetof(type, field)))
#define CONFIG_BT_ID_MAX 1

// ---- time / kernel (test controls the clock) ----
extern uint32_t test_now_ms;
static inline uint32_t k_uptime_get_32() { return test_now_ms; }
static inline uint32_t k_cycle_get_32() { return test_now_ms * 1000; }
static inline uint32_t k_cyc_to_us_floor32(uint32_t c) { return c; }
struct k_sem { int count; };
static inline int k_sem_count_get(struct k_sem *s) { return s->count; }
struct k_timer { void (*fn)(struct k_timer *); };
#define K_TIMER_DEFINE(name, fn, stop) struct k_timer name = {fn}
#define K_MSEC(x) (x)
static inline void k_timer_start(struct k_timer *, int, int) {}

// ---- logging ----
#define LOG_MODULE_REGISTER(x)
#ifdef TEST_VERBOSE
#define LOG_INF(...) (printf("  [INF] " __VA_ARGS__), printf("\n"))
#define LOG_WRN(...) (printf("  [WRN] " __VA_ARGS__), printf("\n"))
#define LOG_ERR(...) (printf("  [ERR] " __VA_ARGS__), printf("\n"))
#else
#define LOG_INF(...) do {} while (0)
#define LOG_WRN(...) do {} while (0)
#define LOG_ERR(...) do {} while (0)
#endif

// ---- byte order / buffers ----
static inline uint16_t sys_get_le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
struct net_buf_simple { uint8_t *data; uint16_t len; };
struct net_buf_simple_state { uint8_t *data; uint16_t len; };
static inline void net_buf_simple_save(struct net_buf_simple *b, struct net_buf_simple_state *s) { s->data = b->data; s->len = b->len; }
static inline void net_buf_simple_restore(struct net_buf_simple *b, struct net_buf_simple_state *s) { b->data = s->data; b->len = s->len; }
static inline uint8_t net_buf_simple_pull_u8(struct net_buf_simple *b) { uint8_t v = b->data[0]; b->data++; b->len--; return v; }
static inline void *net_buf_simple_pull(struct net_buf_simple *b, size_t n) { b->data += n; b->len -= n; return b->data; }

// ---- Bluetooth ----
struct bt_conn { int id; };
typedef struct { uint8_t type; uint8_t a[6]; } bt_addr_le_t;
#define BT_ADDR_LE_STR_LEN 30
static inline int bt_addr_le_to_str(const bt_addr_le_t *addr, char *str, size_t len)
{
  return snprintf(str, len, "%02X:%02X:%02X:%02X:%02X:%02X (random)", addr->a[5], addr->a[4],
                  addr->a[3], addr->a[2], addr->a[1], addr->a[0]);
}
struct bt_uuid { uint8_t type; };
struct bt_uuid_16 { struct bt_uuid uuid; uint16_t val; };
struct bt_gatt_attr { const struct bt_uuid *uuid; uint16_t handle; };
struct bt_gatt_discover_params;
typedef uint8_t (*bt_gatt_discover_func_t)(struct bt_conn *, const struct bt_gatt_attr *, struct bt_gatt_discover_params *);
struct bt_gatt_discover_params { const struct bt_uuid *uuid; bt_gatt_discover_func_t func; uint16_t start_handle, end_handle; uint8_t type; };
struct bt_gatt_subscribe_params;
typedef uint8_t (*bt_gatt_notify_func_t)(struct bt_conn *, struct bt_gatt_subscribe_params *, const void *, uint16_t);
struct bt_gatt_subscribe_params { bt_gatt_notify_func_t notify; uint16_t value_handle, ccc_handle, value; };
enum { BT_GATT_ITER_STOP = 0, BT_GATT_ITER_CONTINUE = 1 };
enum { BT_GATT_DISCOVER_PRIMARY = 0, BT_GATT_DISCOVER_DESCRIPTOR = 3 };
#define BT_GATT_CCC_NOTIFY 1
#define BT_ATT_FIRST_ATTRIBUTE_HANDLE 1
#define BT_ATT_LAST_ATTRIBUTE_HANDLE 0xffff
struct bt_le_scan_param { uint8_t type; uint32_t options; uint16_t interval, window; };
#define BT_LE_SCAN_TYPE_ACTIVE 1
#define BT_LE_SCAN_TYPE_PASSIVE 0
#define BT_LE_SCAN_OPT_NONE 0
#define BT_GAP_SCAN_FAST_INTERVAL 0x60
#define BT_GAP_SCAN_FAST_WINDOW 0x30
struct bt_le_conn_param { uint16_t interval_min, interval_max, latency, timeout; };
#define BT_LE_CONN_PARAM(a, b, c, d) (&test_conn_param)
extern struct bt_le_conn_param test_conn_param;
struct bt_conn_le_create_param { uint32_t options; uint16_t interval, window, interval_coded, window_coded, timeout; };
#define BT_CONN_LE_OPT_NONE 0
struct bt_conn_le_phy_info { uint8_t tx_phy, rx_phy; };
struct bt_conn_cb {
  void (*connected)(struct bt_conn *, uint8_t);
  void (*disconnected)(struct bt_conn *, uint8_t);
  bool (*le_param_req)(struct bt_conn *, struct bt_le_conn_param *);
  void (*le_param_updated)(struct bt_conn *, uint16_t, uint16_t, uint16_t);
  void (*le_phy_updated)(struct bt_conn *, struct bt_conn_le_phy_info *);
};
#define BT_GAP_ADV_TYPE_ADV_IND 0
#define BT_GAP_ADV_TYPE_ADV_DIRECT_IND 1
#define BT_GAP_ADV_TYPE_SCAN_RSP 4
#define BT_DATA_UUID16_SOME 0x02
#define BT_DATA_UUID16_ALL 0x03
#define BT_CONN_TYPE_ALL 0xff
#define BT_HCI_ERR_REMOTE_USER_TERM_CONN 0x13
typedef void (*bt_le_scan_cb_t)(const bt_addr_le_t *, int8_t, uint8_t, struct net_buf_simple *);
int bt_le_scan_start(const struct bt_le_scan_param *, bt_le_scan_cb_t);
int bt_le_scan_stop(void);
int bt_conn_le_create(const bt_addr_le_t *, const struct bt_conn_le_create_param *, const struct bt_le_conn_param *, struct bt_conn **);
void bt_conn_unref(struct bt_conn *);
int bt_conn_disconnect(struct bt_conn *, uint8_t);
int bt_gatt_discover(struct bt_conn *, struct bt_gatt_discover_params *);
int bt_gatt_subscribe(struct bt_conn *, struct bt_gatt_subscribe_params *);
int bt_conn_cb_register(struct bt_conn_cb *);
int bt_conn_cb_unregister(struct bt_conn_cb *);
int bt_id_get(bt_addr_le_t *, size_t *);
void bt_conn_foreach(int, void (*)(struct bt_conn *, void *), void *);
