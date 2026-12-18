// Host-side tests for the Wing Hand hub logic (btparahub.cpp).
// Runs on a normal PC - no board, no Bluetooth. See run_tests.sh.
//
// The glove side is simulated with an exact copy of HeadTracker's glove encoder
// (pushByte/setTrainer from btparahead.cpp), sending the full 32-byte notification
// buffer, stale bytes included, exactly as a real glove does.

#define CONFIG_BT 1
#define HT_HUB 1
#include HUB_SRC  // set by run_tests.sh (location differs between v2.2x and v2.4x)

#include <stdlib.h>
#include <initializer_list>

// ---- Stub globals -------------------------------------------------------------------------------
uint32_t test_now_ms = 1000;
uint32_t test_ledflags = 0;
int test_ppm_stopped = 0;
struct k_sem flashWriteSemaphore = {0};
TrackerSettings trkset;
// Normally in hub_fatal.c (board only)
struct HubCrashRecord hub_crashrec;
uint32_t hubCrashCheck(const struct HubCrashRecord *r)
{
  return r->magic ^ r->count ^ r->reason ^ r->pc ^ r->lr ^ r->thread ^ 0xA5A5A5A5u;
}
uint32_t test_resetreason = 0;
uint32_t hubResetReason(void) { return test_resetreason; }
volatile bool bleconnected = false;
struct bt_uuid_16 ccc, frskyserv, frskychar;
struct bt_le_conn_param test_conn_param;
bool leparamrequested(struct bt_conn *, struct bt_le_conn_param *) { return true; }
void leparamupdated(struct bt_conn *, uint16_t, uint16_t, uint16_t) {}
void lephyupdated(struct bt_conn *, struct bt_conn_le_phy_info *) {}
int bt_le_scan_start(const struct bt_le_scan_param *, bt_le_scan_cb_t) { return 0; }
int bt_le_scan_stop(void) { return 0; }
static struct bt_conn fakeconns[8];
static int nfakeconns = 0;
int bt_conn_le_create(const bt_addr_le_t *, const struct bt_conn_le_create_param *,
                      const struct bt_le_conn_param *, struct bt_conn **conn)
{
  *conn = &fakeconns[nfakeconns++ % 8];  // Like Zephyr: hands back a new connection object
  return 0;
}
void bt_conn_unref(struct bt_conn *) {}
int bt_conn_disconnect(struct bt_conn *, uint8_t) { return 0; }
int bt_gatt_discover(struct bt_conn *, struct bt_gatt_discover_params *) { return 0; }
int bt_gatt_subscribe(struct bt_conn *, struct bt_gatt_subscribe_params *) { return 0; }
int bt_conn_cb_register(struct bt_conn_cb *) { return 0; }
int bt_conn_cb_unregister(struct bt_conn_cb *) { return 0; }
int bt_id_get(bt_addr_le_t *, size_t *cnt) { *cnt = 0; return 0; }
void bt_conn_foreach(int, void (*)(struct bt_conn *, void *), void *) {}

// ---- Glove simulator (copied from btparahead.cpp) -------------------------------------------------
struct Glove {
  uint8_t buffer[BLUETOOTH_LINE_LENGTH + 1];
  uint8_t bufferIndex;
  uint8_t crc;
  uint8_t btdataoutput[BLUETOOTH_LINE_LENGTH];  // persists between packets, like the glove's global
  uint16_t chan_vals[8];
  struct bt_conn conn;

  void pushByte(uint8_t byte)
  {
    crc ^= byte;
    if (byte == START_STOP || byte == BYTE_STUFF) {
      buffer[bufferIndex++] = BYTE_STUFF;
      byte ^= STUFF_MASK;
    }
    buffer[bufferIndex++] = byte;
  }
  int setTrainer(uint8_t *addr)
  {
    bufferIndex = 0;
    crc = 0x00;
    buffer[bufferIndex++] = START_STOP;
    pushByte(0x80);
    for (int channel = 0; channel < 8; channel += 2) {
      uint16_t v1 = chan_vals[channel];
      uint16_t v2 = chan_vals[channel + 1];
      pushByte(v1 & 0x00ff);
      pushByte(((v1 & 0x0f00) >> 4) + ((v2 & 0x00f0) >> 4));
      pushByte(((v2 & 0x000f) << 4) + ((v2 & 0x0f00) >> 8));
    }
    buffer[bufferIndex++] = crc;
    buffer[bufferIndex++] = START_STOP;
    memcpy(addr, buffer, bufferIndex);
    return bufferIndex;
  }
  // Glove sends one notification: the whole 32-byte buffer
  void send(GloveSlot &slot)
  {
    setTrainer(btdataoutput);
    notify_func(&conn, &slot.sub, btdataoutput, sizeof(btdataoutput));
  }
};

static Glove gL, gR;

// ---- Tiny test framework --------------------------------------------------------------------------
static int failures = 0, checks = 0;
#define CHECK(cond, ...)                                  \
  do {                                                    \
    checks++;                                             \
    if (!(cond)) {                                        \
      failures++;                                         \
      if (failures <= 25) {                               \
        printf("  FAIL %s:%d: ", __FILE__, __LINE__);     \
        printf(__VA_ARGS__);                              \
        printf("\n");                                     \
      }                                                   \
    }                                                     \
  } while (0)

// out channel is 1-based like the radio's TR1..TR8
static uint16_t out(int ch) { return BTRmtGetChannel(ch - 1); }

static void resetAll()
{
  test_now_ms += 10000;
  BTRmtStart();
  memset(&gL, 0, sizeof(gL));
  memset(&gR, 0, sizeof(gR));
  for (int i = 0; i < 8; i++) gL.chan_vals[i] = gR.chan_vals[i] = 1500;
  gL.conn.id = 1;
  gR.conn.id = 2;
  test_ppm_stopped = 0;
}
static void connectGlove(GloveSlot &s, Glove &g) { s.conn = &g.conn; s.hasdata = false; }

// ---- Tests ------------------------------------------------------------------------------------------

// Every value a glove can send, on every channel, must arrive unchanged.
static void test_decode_every_value()
{
  printf("decode: every value 988..2012 on every channel\n");
  resetAll();
  connectGlove(slots[HUB_RIGHT], gR);
  int bad = 0;
  for (int ch = 0; ch < 8; ch++) {
    for (int v = 988; v <= 2012; v++) {
      gR.chan_vals[ch] = v;
      slots[HUB_RIGHT].hasdata = false;
      gR.send(slots[HUB_RIGHT]);
      bool ok = slots[HUB_RIGHT].hasdata && slots[HUB_RIGHT].ch[ch] == v;
      if (!ok) bad++;
      CHECK(ok, "ch%d value %d -> %s %d", ch + 1, v, slots[HUB_RIGHT].hasdata ? "decoded as" : "packet DROPPED,", slots[HUB_RIGHT].ch[ch]);
    }
    gR.chan_vals[ch] = 1500;
  }
  printf("  %d of %d packets wrong or dropped\n", bad, 8 * 1025);
}

// Random hand positions on both gloves, packets interleaved: no cross-talk, nothing dropped.
static void test_two_gloves_interleaved()
{
  printf("two gloves: 20000 random interleaved packets\n");
  resetAll();
  connectGlove(slots[HUB_LEFT], gL);
  connectGlove(slots[HUB_RIGHT], gR);
  srand(42);
  int bad = 0;
  for (int n = 0; n < 20000; n++) {
    Glove &g = (n % 2) ? gR : gL;
    GloveSlot &s = (n % 2) ? slots[HUB_RIGHT] : slots[HUB_LEFT];
    for (int c = 0; c < 8; c++) g.chan_vals[c] = 988 + rand() % 1025;
    s.hasdata = false;
    g.send(s);
    bool ok = s.hasdata;
    for (int c = 0; c < 8 && ok; c++) ok = s.ch[c] == g.chan_vals[c];
    // the other glove's channels must be untouched
    Glove &o = (n % 2) ? gL : gR;
    GloveSlot &os = (n % 2) ? slots[HUB_LEFT] : slots[HUB_RIGHT];
    if (n > 0)
      for (int c = 0; c < 8 && ok; c++) ok = os.ch[c] == o.chan_vals[c];
    if (!ok) bad++;
  }
  CHECK(bad == 0, "%d of 20000 packets wrong, dropped or mixed up", bad);
  printf("  %d of 20000 packets wrong, dropped or mixed up\n", bad);
}

// The channel table: R pitch -> 1, R roll -> 4, L pitch -> 5, others centre
static void test_mapping()
{
  printf("mapping: right pitch->TR1, right roll->TR4, left pitch->TR2\n");
  resetAll();
  connectGlove(slots[HUB_LEFT], gL);
  connectGlove(slots[HUB_RIGHT], gR);
  gL.chan_vals[0] = 1500;  // left hand flat -> arms throttle
  gL.send(slots[HUB_LEFT]);
  gR.send(slots[HUB_RIGHT]);
  out(2);
  gR.chan_vals[0] = 1700;  // right pitch
  gR.chan_vals[1] = 1111;  // right yaw (unused)
  gR.chan_vals[3] = 1300;  // right roll
  gL.chan_vals[0] = 1800;  // left pitch
  gL.chan_vals[3] = 1222;  // left roll (unused)
  gL.send(slots[HUB_LEFT]);
  gR.send(slots[HUB_RIGHT]);
  CHECK(out(1) == 1700, "TR1 = %d, want 1700 (right pitch)", out(1));
  CHECK(out(4) == 1300, "TR4 = %d, want 1300 (right roll)", out(4));
  CHECK(out(2) == 1800, "TR2 = %d, want 1800 (left pitch)", out(2));
  for (int c : {3, 5, 6, 7, 8}) CHECK(out(c) == 1500, "TR%d = %d, want 1500 (unused)", c, out(c));
  for (int c = 1; c <= 8; c++) CHECK(out(c) != 0, "TR%d is 0 (would let other inputs through)", c);
}

static void test_failsafe()
{
  printf("failsafe: no gloves, timeout, disconnect\n");
  resetAll();
  // Nothing connected at all
  CHECK(out(1) == 1500 && out(4) == 1500, "no gloves: TR1/TR4 = %d/%d, want 1500", out(1), out(4));
  CHECK(out(2) == 1000, "no gloves: TR2 = %d, want 1000 (motor off)", out(2));

  connectGlove(slots[HUB_LEFT], gL);
  connectGlove(slots[HUB_RIGHT], gR);
  gL.chan_vals[0] = 1500;
  gL.send(slots[HUB_LEFT]);
  out(2);  // arm
  gL.chan_vals[0] = 1900;
  gR.chan_vals[0] = 1800;
  gR.chan_vals[3] = 1200;
  gL.send(slots[HUB_LEFT]);
  gR.send(slots[HUB_RIGHT]);
  CHECK(out(2) == 1900, "throttle running: TR2 = %d, want 1900", out(2));

  // Left glove goes silent; right keeps sending
  test_now_ms += HUB_GLOVE_TIMEOUT_MS;
  gR.send(slots[HUB_RIGHT]);
  CHECK(out(2) == 1900, "at exactly the timeout TR2 = %d, want still 1900", out(2));
  test_now_ms += 1;
  gR.send(slots[HUB_RIGHT]);
  CHECK(out(2) == 1000, "left silent > timeout: TR2 = %d, want 1000", out(2));
  CHECK(out(1) == 1800 && out(4) == 1200, "right unaffected: TR1/TR4 = %d/%d", out(1), out(4));

  // Right glove disconnects -> immediately centred
  hubdisconnected(&gR.conn, 0x08);
  CHECK(out(1) == 1500 && out(4) == 1500, "right disconnected: TR1/TR4 = %d/%d, want 1500", out(1), out(4));

  // LED: nothing live -> off
  BTRmtExecute();
  CHECK((test_ledflags & (LED_BTCONNECTED | LED_BTSCANNING)) == 0, "LED should be off with no live glove");
}

static void test_rearm()
{
  printf("throttle re-arm after (re)connect\n");
  resetAll();
  connectGlove(slots[HUB_LEFT], gL);
  gL.chan_vals[0] = 1800;  // hand tilted when the glove connects
  gL.send(slots[HUB_LEFT]);
  CHECK(out(2) == 1000, "connected with tilted hand: TR2 = %d, want 1000 (not armed)", out(2));
  gL.chan_vals[0] = 1600;
  gL.send(slots[HUB_LEFT]);
  CHECK(out(2) == 1000, "still above re-arm level: TR2 = %d, want 1000", out(2));
  gL.chan_vals[0] = 1520;  // flat
  gL.send(slots[HUB_LEFT]);
  CHECK(out(2) == 1520, "hand flat: TR2 = %d, want 1520 (armed)", out(2));
  gL.chan_vals[0] = 1900;
  gL.send(slots[HUB_LEFT]);
  CHECK(out(2) == 1900, "armed, throttle up: TR2 = %d, want 1900", out(2));

  // Dropout and back with the hand still tilted -> must re-arm again
  test_now_ms += HUB_GLOVE_TIMEOUT_MS + 50;
  CHECK(out(2) == 1000, "dropout: TR2 = %d, want 1000", out(2));
  gL.send(slots[HUB_LEFT]);
  CHECK(out(2) == 1000, "back with tilted hand: TR2 = %d, want 1000 until flat", out(2));
  gL.chan_vals[0] = 1450;
  gL.send(slots[HUB_LEFT]);
  CHECK(out(2) == 1450, "flat again: TR2 = %d, want 1450", out(2));
}

static void test_led()
{
  printf("LED: none / one / both\n");
  resetAll();
  BTRmtExecute();
  CHECK((test_ledflags & (LED_BTCONNECTED | LED_BTSCANNING)) == 0, "no glove: LED should be off");
  connectGlove(slots[HUB_LEFT], gL);
  gL.send(slots[HUB_LEFT]);
  BTRmtExecute();
  CHECK((test_ledflags & LED_BTSCANNING) && !(test_ledflags & LED_BTCONNECTED), "one glove: LED should blink");
  connectGlove(slots[HUB_RIGHT], gR);
  gR.send(slots[HUB_RIGHT]);
  BTRmtExecute();
  CHECK((test_ledflags & LED_BTCONNECTED) && !(test_ledflags & LED_BTSCANNING), "two gloves: LED should be solid");
}

static void test_stall_guard()
{
  printf("stall guard: PPM stops if the calculation stops\n");
  resetAll();
  calcseen = false;
  ppmkilled = false;
  stallguard_fn(nullptr);
  CHECK(!test_ppm_stopped, "must not trigger before the first calculation");
  out(1);  // calculation running
  test_now_ms += 200;
  stallguard_fn(nullptr);
  CHECK(!test_ppm_stopped, "200 ms: must not trigger yet");
  flashWriteSemaphore.count = 1;  // settings being saved
  test_now_ms += 1000;
  stallguard_fn(nullptr);
  CHECK(!test_ppm_stopped, "must not trigger while settings are saved");
  flashWriteSemaphore.count = 0;
  test_now_ms += HUB_STALL_LIMIT_MS + 1;
  stallguard_fn(nullptr);
  CHECK(test_ppm_stopped, "calculation stalled: PPM must be stopped");
}

static void test_wrong_address_ignored()
{
  printf("addresses: only configured gloves are connected\n");
  resetAll();
  bt_addr_le_t a = {1, {0x11, 0x22, 0x33, 0x44, 0x55, 0x66}};
  uint8_t adv[] = {3, BT_DATA_UUID16_SOME, 0xF0, 0xFF};
  struct net_buf_simple ad = {adv, sizeof(adv)};
  device_found(&a, -50, BT_GAP_ADV_TYPE_ADV_IND, &ad);
  CHECK(slots[HUB_LEFT].conn == nullptr && slots[HUB_RIGHT].conn == nullptr,
        "an unknown tracker must never be connected");
  CHECK(!isconnecting, "must not start connecting to an unknown tracker");
}

// Corrupted or truncated packets must be rejected (never turned into wrong values)
static void test_corrupt_rejected()
{
  printf("corrupt packets: every single-bit error and every truncation rejected\n");
  resetAll();
  connectGlove(slots[HUB_RIGHT], gR);
  srand(7);
  int accepted_wrong = 0, total = 0;
  for (int n = 0; n < 300; n++) {
    for (int c = 0; c < 8; c++) gR.chan_vals[c] = 988 + rand() % 1025;
    int flen = gR.setTrainer(gR.btdataoutput);
    // single-bit errors anywhere inside the frame
    for (int byte = 0; byte < flen; byte++) {
      for (int bit = 0; bit < 8; bit++) {
        uint8_t pkt[BLUETOOTH_LINE_LENGTH];
        memcpy(pkt, gR.btdataoutput, sizeof(pkt));
        pkt[byte] ^= (1 << bit);
        slots[HUB_RIGHT].hasdata = false;
        bool ok = slotDecodeNotification(slots[HUB_RIGHT], pkt, sizeof(pkt));
        bool same = true;
        for (int c = 0; c < 8; c++) same = same && slots[HUB_RIGHT].ch[c] == gR.chan_vals[c];
        total++;
        if (ok && !same) { accepted_wrong++; printf("    byte %d bit %d: orig %02X -> %02X; decoded:", byte, bit, gR.btdataoutput[byte], pkt[byte]); for (int c = 0; c < 8; c++) printf(" %d/%d", slots[HUB_RIGHT].ch[c], gR.chan_vals[c]); printf("\n"); }
      }
    }
    // truncated packets
    for (int len = 0; len < flen - 1; len++) {
      total++;
      if (slotDecodeNotification(slots[HUB_RIGHT], gR.btdataoutput, len)) accepted_wrong++;
    }
  }
  CHECK(accepted_wrong == 0, "%d of %d corrupted packets were accepted with wrong values", accepted_wrong, total);
  printf("  %d of %d corrupted packets accepted with wrong values\n", accepted_wrong, total);
}

// The configured gloves go into the right slot, whichever order they show up in
static void test_addresses_assigned()
{
  printf("addresses: LEFT and RIGHT gloves land in the right slot\n");
  resetAll();
  uint8_t adv[] = {3, BT_DATA_UUID16_SOME, 0xF0, 0xFF};
  struct net_buf_simple ad = {adv, sizeof(adv)};
  // Parse "AA:BB:CC:DD:EE:FF" into Zephyr's byte order (reversed)
  auto parse = [](const char *str, bt_addr_le_t &a) {
    unsigned b[6];
    sscanf(str, "%x:%x:%x:%x:%x:%x", &b[5], &b[4], &b[3], &b[2], &b[1], &b[0]);
    a.type = 1;
    for (int i = 0; i < 6; i++) a.a[i] = (uint8_t)b[i];
  };
  bt_addr_le_t right, left;
  parse(HUB_RIGHT_GLOVE_ADDR, right);
  parse(HUB_LEFT_GLOVE_ADDR, left);

  device_found(&right, -50, BT_GAP_ADV_TYPE_ADV_IND, &ad);  // right shows up first
  CHECK(isconnecting && slots[HUB_RIGHT].conn != nullptr, "RIGHT glove address must start a RIGHT connection");
  CHECK(slots[HUB_LEFT].conn == nullptr, "RIGHT glove must not be put in the LEFT slot");
  struct bt_conn *rc = slots[HUB_RIGHT].conn;
  hubconnected(rc, 0);
  CHECK(!isconnecting, "connecting flag must clear after connect");

  device_found(&right, -50, BT_GAP_ADV_TYPE_ADV_IND, &ad);  // already connected: ignored
  CHECK(!isconnecting, "an already connected glove must not be connected twice");

  device_found(&left, -50, BT_GAP_ADV_TYPE_ADV_IND, &ad);
  CHECK(isconnecting && slots[HUB_LEFT].conn != nullptr, "LEFT glove address must start a LEFT connection");
  CHECK(slots[HUB_RIGHT].conn == rc, "RIGHT slot must be unchanged");
}

static void test_crash_report()
{
  printf("Crash report after a crash reset, ignored after power-on\n");
  memset(&hub_crashrec, 0x5A, sizeof(hub_crashrec));  // Random RAM at power-on
  lastcrash = HubCrashRecord{};
  BTRmtStop();
  BTRmtStart();
  CHECK(lastcrash.count == 0, "garbage RAM taken as a crash record");

  hub_crashrec = HubCrashRecord{HUB_CRASH_MAGIC, 2, 0, 0x1234, 0x5678, 0x2000abcd, 0};
  hub_crashrec.check = hubCrashCheck(&hub_crashrec);
  BTRmtStop();
  BTRmtStart();
  CHECK(lastcrash.count == 2 && lastcrash.pc == 0x1234, "crash record not picked up");

  // After a crash the hub must not connect gloves for a while (so the GUI can read the report)
  CHECK(scanheld, "after a crash: glove connections should be on hold");
  slots[HUB_RIGHT].conn = nullptr;
  test_now_ms += 1000;
  BTRmtExecute();
  CHECK(scanheld && !isscanning, "hold must last %d ms", HUB_HOLD_AFTER_FAULT_MS);
  test_now_ms += HUB_HOLD_AFTER_FAULT_MS;
  BTRmtExecute();
  CHECK(!scanheld && isscanning, "scanning must resume after the hold");

  // Normal start (no crash record): no hold
  memset(&hub_crashrec, 0, sizeof(hub_crashrec));
  lastcrash = HubCrashRecord{};
  BTRmtStop();
  BTRmtStart();
  CHECK(!scanheld && isscanning, "normal start: should scan straight away");
}

static void test_param_requests()
{
  printf("Connection-parameter requests: refuse the gloves' 12.5 ms, keep %d\n", HUB_CONN_INTERVAL);
  struct bt_le_conn_param fast = {10, 10, 0, 100}, ok = {HUB_CONN_INTERVAL, HUB_CONN_INTERVAL, 0, 100};
  CHECK(!hubparamrequested(nullptr, &fast), "12.5 ms request must be refused");
  struct bt_le_conn_param slow = {16, 16, 0, 100};
  CHECK(!hubparamrequested(nullptr, &slow), "20 ms request must be refused");
  CHECK(hubparamrequested(nullptr, &ok), "%d request should be accepted", HUB_CONN_INTERVAL);
}

int main()
{
  test_decode_every_value();
  test_two_gloves_interleaved();
  test_corrupt_rejected();
  test_mapping();
  test_failsafe();
  test_rearm();
  test_led();
  test_stall_guard();
  test_wrong_address_ignored();
  test_addresses_assigned();
  test_crash_report();
  test_param_requests();
  printf("\n%d checks, %d failures -> %s\n", checks, failures, failures ? "FAILED" : "ALL PASSED");
  return failures ? 1 : 0;
}
