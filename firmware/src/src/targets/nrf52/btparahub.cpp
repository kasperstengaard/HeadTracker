/*
 * Wing Hand hub - receives from TWO HeadTracker gloves at once and merges them.
 *
 * Only compiled into the hub firmware (west build ... -- -DHT_HUB=y). In that build it replaces
 * the stock single-board "Receive" mode (btpararmt.cpp) and provides the same BTRmt* functions,
 * so the rest of HeadTracker (channel calculation, PPM output, GUI) works unchanged.
 *
 * - Connects only to the two glove addresses in hub_config.h (LEFT / RIGHT), never to others.
 * - Keeps scanning until both gloves are connected; reconnects a glove after it restarts.
 * - Each packet is decoded on its own, so packets from the two gloves can never mix.
 * - Failsafe: a glove that has sent no valid packet for HUB_GLOVE_TIMEOUT_MS is treated as
 *   lost and its channels go to their failsafe values (throttle -> motor off).
 * - RGB LED: off = no glove, blinking blue = one glove, solid blue = both gloves.
 *
 * Based on btpararmt.cpp by Cliff Blackburn. GPL v3, see the original file header.
 */

#if defined(CONFIG_BT) && defined(HT_HUB)

#include <strings.h>

// The same file builds on HeadTracker v2.4x (Zephyr 3.x, west) and v2.2x (Zephyr 2.7, PlatformIO).
#if __has_include(<zephyr/kernel.h>)  // ---- Zephyr 3.x: HeadTracker v2.4x
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/buf.h>
#include <zephyr/sys/byteorder.h>

#include "PPMOut.h"
#include "soc_flash.h"

LOG_MODULE_REGISTER(btparahub);

#define HUB_SAVING_SETTINGS() (k_sem_count_get(&flashWriteSemaphore) == 1)
#define HUB_PPM_STOP() PpmOut_startStop(true)

#else  // ---- Zephyr 2.7: HeadTracker v2.2x
#include <bluetooth/bluetooth.h>
#include <bluetooth/conn.h>
#include <bluetooth/gatt.h>
#include <bluetooth/hci.h>
#include <bluetooth/uuid.h>
#include <net/buf.h>
#include <sys/byteorder.h>
#include <zephyr.h>

#include "PPMOut.h"
#include "log.h"
#include "soc_flash.h"

#undef LOG_INF  // Use HeadTracker v2.2x's own logger (shows in the GUI log)
#undef LOG_WRN
#undef LOG_ERR
#define LOG_INF(...) LOGI(__VA_ARGS__)
#define LOG_WRN(...) LOGW(__VA_ARGS__)
#define LOG_ERR(...) LOGE(__VA_ARGS__)
#ifndef BT_ATT_FIRST_ATTRIBUTE_HANDLE
#define BT_ATT_FIRST_ATTRIBUTE_HANDLE 0x0001
#define BT_ATT_LAST_ATTRIBUTE_HANDLE 0xffff
#endif
#define HUB_SAVING_SETTINGS() (pauseForFlash)
#define HUB_PPM_STOP() PpmOut_setPin(-1)  // Stays off: the pin is only re-applied on a settings change
#endif

#include "btpararmt.h"
#include "hub_config.h"
#include "hub_crash.h"
#include "io.h"
#include "opentxbt.h"
#include "trackersettings.h"

// ---- Compile-time checks of the table in hub_config.h ----------------------------------------
// (C++11: constexpr functions must be a single return statement, hence the recursion)
constexpr bool hubRowValid(const HubMapEntry &e)
{
  return e.glove < HUB_GLOVE_COUNT && e.src_ch >= 1 && e.src_ch <= TrackerSettings::BT_CHANNELS &&
         e.out_ch >= 1 && e.out_ch <= TrackerSettings::BT_CHANNELS && e.failsafe_us >= 900 &&
         e.failsafe_us <= 2100;
}
constexpr bool hubMapValid(size_t i = 0)
{
  return i >= sizeof(HUB_MAP) / sizeof(HUB_MAP[0]) ? true
                                                   : hubRowValid(HUB_MAP[i]) && hubMapValid(i + 1);
}
static_assert(hubMapValid(), "hub_config.h: HUB_MAP has an invalid glove, channel or failsafe value");
static_assert(HUB_GLOVE_TIMEOUT_MS >= 50 && HUB_GLOVE_TIMEOUT_MS <= 1000,
              "hub_config.h: HUB_GLOVE_TIMEOUT_MS out of range");

// ---- Per-glove state --------------------------------------------------------------------------
struct GloveSlot {
  const char *name;
  const char *cfgaddr;

  struct bt_conn *conn;
  struct bt_gatt_discover_params disc;
  struct bt_gatt_subscribe_params sub;
  struct bt_uuid_16 discuuid;
  uint8_t discstage;

  // Latest decoded channels (us) and when they arrived
  volatile uint16_t ch[TrackerSettings::BT_CHANNELS];
  volatile uint32_t lastrxms;
  volatile bool hasdata;

  // Link statistics for the status log (reset every report)
  volatile uint32_t statpkts;     // Valid packets received
  volatile uint32_t statbunched;  // Packets arriving < 3 ms after the previous one (queue draining)
  volatile uint32_t statmaxgap;   // Longest gap between packets (ms)
  volatile uint32_t statlastus;
  uint32_t statlastreport;
};

static GloveSlot slots[HUB_GLOVE_COUNT] = {
    {"LEFT", HUB_LEFT_GLOVE_ADDR},    // index HUB_LEFT
    {"RIGHT", HUB_RIGHT_GLOVE_ADDR},  // index HUB_RIGHT
};

static bool armed[ARRAY_SIZE(HUB_MAP)];  // Throttle re-arm state per table row
static volatile bool isscanning = false;
static volatile bool isconnecting = false;
static char _address[18] = "00:00:00:00:00:00";

// Fast scan while no glove is connected. Once one glove is connected, scan gently for the other:
// the bench test showed a full-speed scan delaying the connected glove's packets (bunched, gaps of
// ~40 ms). 20 ms of every 160 ms still finds an advertising glove within about a second.
static struct bt_le_scan_param scnparams_gentle = {
    .type = BT_LE_SCAN_TYPE_PASSIVE,
    .options = BT_LE_SCAN_OPT_NONE,
    .interval = 0x0100,  // 160 ms
    .window = 0x0020,    // 20 ms
};
static struct bt_le_scan_param scnparams = {
    .type = BT_LE_SCAN_TYPE_PASSIVE,  // Gloves put everything in the advertisement; no scan requests
    .options = BT_LE_SCAN_OPT_NONE,
    .interval = BT_GAP_SCAN_FAST_INTERVAL,
    .window = BT_GAP_SCAN_FAST_WINDOW,
};

// Connection interval 10 ms (8 x 1.25 ms), no latency, 1 s link timeout.
// The gloves send a packet every 12.5 ms, so the link must run FASTER than that: at 20 ms the
// packets queued up in the glove and the bench test showed a very long delay. (The earlier
// crowding/timeouts were caused by the gloves' Coded PHY request, now refused in hub.conf.)
#define HUB_CONN_INTERVAL 8
static struct bt_le_conn_param *hubconparms =
    BT_LE_CONN_PARAM(HUB_CONN_INTERVAL, HUB_CONN_INTERVAL, 0, BT_CONN_LOST_TIME);

static void start_scan_if_needed();

static GloveSlot *slotForConn(struct bt_conn *conn)
{
  for (auto &s : slots)
    if (s.conn && s.conn == conn) return &s;
  return nullptr;
}

static bool gloveLive(const GloveSlot &s, uint32_t now)
{
  return s.conn != nullptr && s.hasdata && (now - s.lastrxms) <= HUB_GLOVE_TIMEOUT_MS;
}

// ---- Trainer frame decoder ----------------------------------------------------------------------
// Mirrors the glove's encoder (setTrainer/pushByte in btparahead.cpp) exactly:
//   every notification starts with one whole frame:
//   0x7E, 0x80, 12 channel bytes, CRC, 0x7E, then leftover bytes from earlier frames.
//   0x7E/0x7D in the 0x80 + channel bytes are escaped as 0x7D, byte^0x20.
//   The CRC (XOR of the 13 unescaped bytes) is sent as is, never escaped.
// Each notification is decoded on its own. The stock stream decoder (opentxbt.cpp) is not used:
// it mis-handles escaped bytes and the leftovers, and drops ~1 in 8 frames depending on the
// hand position - harmless in stock Receive mode, but a dropout (throttle cut) for the hub.
static constexpr uint8_t START_STOP = 0x7E;
static constexpr uint8_t BYTE_STUFF = 0x7D;
static constexpr uint8_t STUFF_MASK = 0x20;

static bool slotDecodeNotification(GloveSlot &s, const uint8_t *d, uint16_t len)
{
  if (len < 2 || d[0] != START_STOP) return false;

  uint8_t frame[BLUETOOTH_PACKET_SIZE];  // 0x80, 12 channel bytes, CRC
  uint8_t n = 0;
  bool escaped = false;
  for (uint16_t i = 1; i < len && n < BLUETOOTH_PACKET_SIZE; i++) {
    uint8_t b = d[i];
    if (n == BLUETOOTH_PACKET_SIZE - 1) {
      frame[n++] = b;  // CRC byte: taken as is
    } else if (escaped) {
      frame[n++] = b ^ STUFF_MASK;
      escaped = false;
    } else if (b == BYTE_STUFF) {
      escaped = true;
    } else if (b == START_STOP) {
      return false;  // Frame ended early: corrupt
    } else {
      frame[n++] = b;
    }
  }
  if (n != BLUETOOTH_PACKET_SIZE || frame[0] != 0x80) return false;

  uint8_t crc = 0x00;
  for (int i = 0; i < BLUETOOTH_PACKET_SIZE - 1; i++) crc ^= frame[i];
  if (crc != frame[BLUETOOTH_PACKET_SIZE - 1]) return false;

  // Decode, and reject the whole frame if any value is outside what a glove can send. The XOR
  // checksum is weak: a corrupted escape byte can shift the frame and still pass it, but the
  // shifted frame then (in all cases found by the tests) contains an impossible value.
  // (Bluetooth's own link-layer CRC already discards almost all corrupted packets before this.)
  uint16_t vals[TrackerSettings::BT_CHANNELS];
  for (uint8_t channel = 0, i = 1; channel < TrackerSettings::BT_CHANNELS; channel += 2, i += 3) {
    vals[channel] = frame[i] + ((frame[i + 1] & 0xf0) << 4);
    vals[channel + 1] = ((frame[i + 1] & 0x0f) << 4) + ((frame[i + 2] & 0xf0) >> 4) +
                        ((frame[i + 2] & 0x0f) << 8);
  }
  for (uint16_t v : vals)
    if (v < TrackerSettings::MIN_PWM || v > TrackerSettings::MAX_PWM) return false;

  for (int c = 0; c < TrackerSettings::BT_CHANNELS; c++) s.ch[c] = vals[c];
  s.lastrxms = k_uptime_get_32();
  s.hasdata = true;
  return true;
}

// ---- GATT: subscribe to the glove's trainer data (0xFFF0 service, 0xFFF6 characteristic) ------
static uint8_t notify_func(struct bt_conn *conn, struct bt_gatt_subscribe_params *params,
                           const void *data, uint16_t length)
{
  GloveSlot *s = CONTAINER_OF(params, GloveSlot, sub);
  if (!data) {
    LOG_INF("%s glove unsubscribed", s->name);
    params->value_handle = 0U;
    return BT_GATT_ITER_STOP;
  }
  if (slotDecodeNotification(*s, (const uint8_t *)data, length)) {
    uint32_t nowus = k_cyc_to_us_floor32(k_cycle_get_32());
    uint32_t gapus = nowus - s->statlastus;
    if (s->statpkts > 0) {
      if (gapus < 3000) s->statbunched++;
      if (gapus / 1000 > s->statmaxgap) s->statmaxgap = gapus / 1000;
    }
    s->statlastus = nowus;
    s->statpkts++;
  }
  return BT_GATT_ITER_CONTINUE;
}

static void discoveryFailed(GloveSlot *s, struct bt_conn *conn, const char *what)
{
  LOG_ERR("%s glove: %s - disconnecting to retry", s->name, what);
  bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}

// Same discovery steps as the stock Receive mode, which is proven against HeadTracker gloves
static uint8_t discover_func(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                             struct bt_gatt_discover_params *params)
{
  GloveSlot *s = CONTAINER_OF(params, GloveSlot, disc);

  if (!attr) {
    if (s->discstage < 3) discoveryFailed(s, conn, "trainer service not found");
    (void)memset(params, 0, sizeof(*params));
    return BT_GATT_ITER_STOP;
  }

  int err = 0;
  if (s->discstage == 0) {  // Found service 0xFFF0 -> look for characteristic 0xFFF6
    memcpy(&s->discuuid, &frskychar, sizeof(s->discuuid));
    params->uuid = &s->discuuid.uuid;
    params->start_handle = attr->handle + 2;
    params->type = BT_GATT_DISCOVER_DESCRIPTOR;
    s->discstage = 1;
    err = bt_gatt_discover(conn, params);
  } else if (s->discstage == 1) {  // Found 0xFFF6 -> look for its CCC descriptor
    s->sub.value_handle = attr->handle;
    memcpy(&s->discuuid, &ccc, sizeof(s->discuuid));
    params->uuid = &s->discuuid.uuid;
    params->start_handle = attr->handle + 1;
    params->type = BT_GATT_DISCOVER_DESCRIPTOR;
    s->discstage = 2;
    err = bt_gatt_discover(conn, params);
  } else if (s->discstage == 2) {  // Found CCC -> subscribe to notifications
    s->sub.notify = notify_func;
    s->sub.value = BT_GATT_CCC_NOTIFY;
    s->sub.ccc_handle = attr->handle;
    s->discstage = 3;
    err = bt_gatt_subscribe(conn, &s->sub);
    if (err == -EALREADY) err = 0;
    if (!err) LOG_INF("%s glove: subscribed to channel data", s->name);
  }

  if (err) {
    char msg[40];
    snprintf(msg, sizeof(msg), "GATT step %d failed (err %d)", s->discstage, err);
    discoveryFailed(s, conn, msg);
  }
  return BT_GATT_ITER_STOP;
}

// ---- Scanning and connecting -----------------------------------------------------------------
static bool advHasFrskyService(struct net_buf_simple *ad)
{
  // Walk the advertising data looking for UUID16 0xFFF0
  struct net_buf_simple_state st;
  net_buf_simple_save(ad, &st);
  bool found = false;
  while (ad->len > 1 && !found) {
    uint8_t len = net_buf_simple_pull_u8(ad);
    if (len == 0U || len > ad->len) break;
    uint8_t type = ad->data[0];
    if (type == BT_DATA_UUID16_SOME || type == BT_DATA_UUID16_ALL) {
      for (int i = 1; i + 1 < len; i += 2) {
        if (sys_get_le16(&ad->data[i]) == 0xFFF0) found = true;
      }
    }
    net_buf_simple_pull(ad, len);
  }
  net_buf_simple_restore(ad, &st);
  return found;
}

static void device_found(const bt_addr_le_t *addr, int8_t rssi, uint8_t type,
                         struct net_buf_simple *ad)
{
  if (isconnecting) return;
  if (type != BT_GAP_ADV_TYPE_ADV_IND && type != BT_GAP_ADV_TYPE_ADV_DIRECT_IND) return;

  char addrstr[BT_ADDR_LE_STR_LEN];
  bt_addr_le_to_str(addr, addrstr, sizeof(addrstr));
  addrstr[17] = 0;

  GloveSlot *target = nullptr;
  for (auto &s : slots) {
    if (s.conn == nullptr && strncasecmp(addrstr, s.cfgaddr, 17) == 0) target = &s;
  }

  if (!target) {
    // Not one of our gloves. If it's a HeadTracker/FrSky device, list it so the address can be
    // read in the GUI / log when setting up hub_config.h.
    if (type == BT_GAP_ADV_TYPE_ADV_IND && advHasFrskyService(ad)) {
      trkset.setDataBtRmt(addrstr);
      static uint32_t lastlog = 0;
      if (k_uptime_get_32() - lastlog > 2000) {
        lastlog = k_uptime_get_32();
        LOG_INF("Seen tracker %s (not configured as LEFT or RIGHT)", addrstr);
      }
    }
    return;
  }

  // One of our gloves - stop scanning (required before connecting) and connect
  bt_le_scan_stop();
  isscanning = false;
  isconnecting = true;
  LOG_INF("Connecting to %s glove %s (rssi %d)", target->name, addrstr, rssi);

  struct bt_conn_le_create_param createparm = {
      .options = (BT_CONN_LE_OPT_NONE),
      .interval = (0x0060),  // 60 ms
      .window = (0x0030),    // Listen half the time: leaves room for the first glove's link
      .interval_coded = 0,
      .window_coded = 0,
      .timeout = 0,
  };
  int err = bt_conn_le_create(addr, &createparm, hubconparms, &target->conn);
  if (err) {
    LOG_ERR("Create connection to %s glove failed (err %d)", target->name, err);
    target->conn = nullptr;
    isconnecting = false;
    start_scan_if_needed();
  }
}

// After a crash or lockup reset the hub waits before connecting the gloves. Otherwise,
// with the gloves on, a repeating fault restarts it in a loop too fast for the GUI to connect
// and read the crash report. (Outputs stay at failsafe meanwhile.)
#define HUB_HOLD_AFTER_FAULT_MS 20000
static uint32_t scanholduntil = 0;
static bool scanheld = false;

static void start_scan_if_needed()
{
  if (isscanning || isconnecting || scanheld) return;

  bool needscan = false;
  bool anyconnected = false;
  for (auto &s : slots) {
    if (s.conn == nullptr) needscan = true;
    else anyconnected = true;
  }
  if (!needscan) return;  // Both gloves connected - keep the radio free for them

  int err = bt_le_scan_start(anyconnected ? &scnparams_gentle : &scnparams, device_found);
  if (err && err != -EALREADY) {
    LOG_ERR("Scanning failed to start (err %d)", err);
    return;
  }
  isscanning = true;
  LOG_INF("Scanning for gloves");
}

static void hubconnected(struct bt_conn *conn, uint8_t err)
{
  GloveSlot *s = slotForConn(conn);
  if (!s) return;  // Not a connection we made
  isconnecting = false;

  if (err) {
    LOG_ERR("Failed to connect to %s glove (err %d)", s->name, err);
    bt_conn_unref(s->conn);
    s->conn = nullptr;
    start_scan_if_needed();
    return;
  }

  LOG_INF("%s glove connected", s->name);

  // Fresh decoder and GATT state for this connection
  s->hasdata = false;
  memset(&s->sub, 0, sizeof(s->sub));
  memset(&s->disc, 0, sizeof(s->disc));

  memcpy(&s->discuuid, &frskyserv, sizeof(s->discuuid));
  s->disc.uuid = &s->discuuid.uuid;
  s->disc.func = discover_func;
  s->disc.start_handle = BT_ATT_FIRST_ATTRIBUTE_HANDLE;
  s->disc.end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE;
  s->disc.type = BT_GATT_DISCOVER_PRIMARY;
  s->discstage = 0;
  int derr = bt_gatt_discover(conn, &s->disc);
  if (derr) discoveryFailed(s, conn, "could not start discovery");

  // Look for the other glove if it isn't connected yet
  start_scan_if_needed();
}

static void hubdisconnected(struct bt_conn *conn, uint8_t reason)
{
  GloveSlot *s = slotForConn(conn);
  if (!s) return;

  LOG_WRN("%s glove disconnected (reason 0x%02x)", s->name, reason);
  s->hasdata = false;  // -> failsafe immediately
  bt_conn_unref(s->conn);
  s->conn = nullptr;
  start_scan_if_needed();
}

// The gloves ask for 12.5 ms right after connecting (stock Head mode does this once). That is
// exactly their send rate, so any missed event would leave a queue that never drains. Keep
// HUB_CONN_INTERVAL: refuse requests that don't allow it. The glove ignores a refusal.
static bool hubparamrequested(struct bt_conn *conn, struct bt_le_conn_param *param)
{
  if (param->interval_min <= HUB_CONN_INTERVAL && param->interval_max >= HUB_CONN_INTERVAL)
    return true;
  GloveSlot *s = slotForConn(conn);
  LOG_INF("%s glove asked for a %d x 1.25 ms interval - keeping %d", s ? s->name : "?",
          param->interval_min, HUB_CONN_INTERVAL);
  return false;
}

static void hubphyupdated(struct bt_conn *conn, struct bt_conn_le_phy_info *param)
{
  GloveSlot *s = slotForConn(conn);
  auto name = [](uint8_t p) { return p == 1 ? "1M" : p == 2 ? "2M" : p == 4 ? "Coded" : "?"; };
  LOG_INF("%s glove radio mode: %s", s ? s->name : "?", name(param->tx_phy));
}

static struct bt_conn_cb hubconn_callbacks = {.connected = hubconnected,
                                              .disconnected = hubdisconnected,
                                              .le_param_req = hubparamrequested,
                                              .le_param_updated = leparamupdated,
                                              .le_phy_updated = hubphyupdated};

// ---- Crash report ------------------------------------------------------------------------------
// On a crash, hub_fatal.c resets the hub (so PPM can't keep sending the last throttle) and leaves
// a record of where it crashed. It is copied at start and shown in the GUI log.
static HubCrashRecord lastcrash;  // Valid if count > 0
static uint32_t lastresetreason = 0;

static const char *resetReasonText(uint32_t r)
{
  if (r & (1u << 1)) return "watchdog";
  if (r & (1u << 3)) return "CPU lockup";
  if (r & (1u << 2)) return "software (crash handler, GUI or firmware update)";
  if (r & (1u << 0)) return "reset button";
  if (r == 0) return "power on";
  return "other";
}

// ---- Stall guard ------------------------------------------------------------------------------
// PPM is generated by a timer interrupt that keeps repeating the last channel values on its own.
// If the channel calculation thread ever stopped, the radio would keep getting the last throttle.
// This kernel timer checks that the calculation is still running; if it has stalled, PPM output
// is switched off for good (until reboot), so the radio sees "trainer lost", same as hub off.
#define HUB_STALL_LIMIT_MS 250
static volatile uint32_t lastcalcms = 0;
static volatile bool calcseen = false;
static volatile bool ppmkilled = false;  // Set by the timer; reported by BTRmtExecute

static void stallguard_fn(struct k_timer *t)
{
  if (!calcseen || ppmkilled) return;  // Not started yet, or already stopped
  uint32_t now = k_uptime_get_32();
  if (HUB_SAVING_SETTINGS()) {  // Saving settings pauses the calculation
    lastcalcms = now;
    return;
  }
  if (now - lastcalcms > HUB_STALL_LIMIT_MS) {
    ppmkilled = true;
    HUB_PPM_STOP();  // (No logging here: this runs in an interrupt, the logger can't)
  }
}
K_TIMER_DEFINE(stallguard_timer, stallguard_fn, NULL);

// ---- BTRmt* interface used by ble.cpp / sense.cpp ----------------------------------------------
void BTRmtStart()
{
  bleconnected = false;
  for (auto &s : slots) {
    s.conn = nullptr;
    s.hasdata = false;
  }
  for (auto &a : armed) a = false;

  LOG_INF("Starting Wing Hand hub. LEFT=%s RIGHT=%s", HUB_LEFT_GLOVE_ADDR, HUB_RIGHT_GLOVE_ADDR);

  if (hub_crashrec.magic == HUB_CRASH_MAGIC && hub_crashrec.check == hubCrashCheck(&hub_crashrec))
    lastcrash = hub_crashrec;  // We were restarted by the crash handler
  lastresetreason = hubResetReason();
  LOG_INF("Last reset: %s", resetReasonText(lastresetreason));
  if (lastcrash.count > 0 || (lastresetreason & ((1u << 1) | (1u << 3)))) {
    scanheld = true;
    scanholduntil = k_uptime_get_32() + HUB_HOLD_AFTER_FAULT_MS;
    LOG_WRN("Restarted after a fault: waiting %d s before connecting the gloves",
            HUB_HOLD_AFTER_FAULT_MS / 1000);
  }

  static bool cbregistered = false;  // Register once: Zephyr 2.7 corrupts its list on a repeat
  if (!cbregistered) {
    bt_conn_cb_register(&hubconn_callbacks);
    cbregistered = true;
  }

  bt_addr_le_t addrarry[CONFIG_BT_ID_MAX];
  size_t addrcnt = 1;
  bt_id_get(addrarry, &addrcnt);
  if (addrcnt > 0) bt_addr_le_to_str(&addrarry[0], _address, sizeof(_address));

  isscanning = false;
  isconnecting = false;
  start_scan_if_needed();

  k_timer_start(&stallguard_timer, K_MSEC(50), K_MSEC(50));
}

static void closeConnection(struct bt_conn *conn, void *data)
{
  bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}

void BTRmtStop()
{
  bt_le_scan_stop();
  isscanning = false;
  LOG_INF("Stopping Wing Hand hub");
  bt_conn_foreach(BT_CONN_TYPE_ALL, closeConnection, NULL);
  for (auto &s : slots) s.hasdata = false;
  // Callbacks stay registered; they ignore connections that aren't ours (Zephyr 2.7 can't
  // unregister, and BTRmtStart only registers once)
}

void BTRmtExecute()
{
  uint32_t now = k_uptime_get_32();

  if (scanheld && (int32_t)(now - scanholduntil) >= 0) {
    scanheld = false;
    start_scan_if_needed();
  }
  int live = 0;
  for (auto &s : slots)
    if (gloveLive(s, now)) live++;

  bleconnected = live > 0;

  // LED: off = none, blinking blue = one glove, solid blue = both
  if (live >= HUB_GLOVE_COUNT) {
    setLEDFlag(LED_BTCONNECTED);
    clearLEDFlag(LED_BTSCANNING);
  } else if (live > 0) {
    setLEDFlag(LED_BTSCANNING);
    clearLEDFlag(LED_BTCONNECTED);
  } else {
    clearLEDFlag(LED_BTSCANNING);
    clearLEDFlag(LED_BTCONNECTED);
  }

  // Status line in the GUI log every 2 seconds
  static uint32_t laststatus = 0;
  if (now - laststatus > 2000) {
    laststatus = now;
    LOG_INF("Hub: LEFT %s, RIGHT %s", gloveLive(slots[HUB_LEFT], now) ? "OK" : "--",
            gloveLive(slots[HUB_RIGHT], now) ? "OK" : "--");
    // Link quality per glove. A glove sends 80 packets/s. "bunched" packets arrive back to back:
    // they had queued up in the glove, i.e. delay. Should be ~0.
    for (auto &g : slots)
      if (gloveLive(g, now)) {
        uint32_t secs = (now - g.statlastreport) / 1000;
        LOG_INF("  %s: %u packets/s, %u bunched, longest gap %u ms, ch1 %u ch4 %u", g.name,
                (unsigned)(secs ? g.statpkts / secs : g.statpkts), (unsigned)g.statbunched,
                (unsigned)g.statmaxgap, (unsigned)g.ch[0], (unsigned)g.ch[3]);
      }
    for (auto &g : slots) {
      g.statpkts = 0;
      g.statbunched = 0;
      g.statmaxgap = 0;
      g.statlastreport = now;
    }
    if (lastcrash.count > 0 || (lastresetreason & ((1u << 1) | (1u << 3))))
      LOG_WRN("Last reset: %s (0x%x)", resetReasonText(lastresetreason), (unsigned)lastresetreason);
    if (ppmkilled) LOG_ERR("Channel calculation stalled - PPM output stopped. Reboot the hub.");
    if (lastcrash.count > 0 && lastcrash.reason == HUB_CRASH_REASON_CTLR_ASSERT &&
        lastcrash.pc >= 0x10000 && lastcrash.pc < 0x100000)  // File name string in flash
      LOG_ERR("Hub restarted after crash #%u: Bluetooth controller assert %s:%u",
              (unsigned)lastcrash.count, (const char *)lastcrash.pc, (unsigned)lastcrash.lr);
    else if (lastcrash.count > 0)  // Repeated so it's seen whenever the GUI is opened
      LOG_ERR("Hub restarted after crash #%u: reason %u, pc 0x%08x, lr 0x%08x, thread 0x%08x",
              (unsigned)lastcrash.count, (unsigned)lastcrash.reason, (unsigned)lastcrash.pc,
              (unsigned)lastcrash.lr, (unsigned)lastcrash.thread);
  }
}

// Called every channel calculation cycle (sense.cpp step 4) for each output channel 0..7.
// Always returns a valid value (never 0) so this hub fully controls trainer channels 1-8.
uint16_t BTRmtGetChannel(int channel)
{
  if (channel < 0 || channel >= TrackerSettings::BT_CHANNELS) return 0;

  uint32_t now = k_uptime_get_32();
  if (channel == 0) {  // Heartbeat for the stall guard, once per calculation cycle
    lastcalcms = now;
    calcseen = true;
  }

  for (size_t row = 0; row < ARRAY_SIZE(HUB_MAP); row++) {
    const HubMapEntry &e = HUB_MAP[row];
    if (e.out_ch - 1 != channel) continue;

    const GloveSlot &s = slots[e.glove];
    if (!gloveLive(s, now)) {
      armed[row] = false;  // Must re-arm after any dropout
      return e.failsafe_us;
    }

    uint16_t v = s.ch[e.src_ch - 1];
    if (e.throttle) {
      if (HUB_THROTTLE_INVERT) v = 3000 - v;  // Mirror around centre (1500)
      if (HUB_THROTTLE_REARM_BELOW_US > 0 && !armed[row]) {
        if (v <= HUB_THROTTLE_REARM_BELOW_US) {
          armed[row] = true;
          LOG_INF("Throttle armed (%s hand flat)", s.name);
        } else {
          return e.failsafe_us;
        }
      }
    }
    return v;
  }
  return HUB_UNUSED_CH_US;
}

void BTRmtSetChannel(int channel, const uint16_t value) {}  // Receive only

const char *BTRmtGetAddress() { return _address; }

bool BTRmtGetConnected() { return bleconnected; }

int8_t BTRmtGetRSSI() { return -1; }

void BTRmtSendButtonPress(bool longpress)
{
  // The hub has no use for forwarding its button; each glove centres itself at power-up.
}

// Called by the shared decoder in opentxbt.cpp, which the hub doesn't use.
void btChannelsDecoded(uint16_t *channels) {}

#endif
