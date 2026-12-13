/*
 * Wing Hand hub configuration - the ONE place to edit the hub.
 *
 * Only used when building the hub firmware (west build ... -- -DHT_HUB=y).
 * Glove firmware is not affected by anything in this file.
 *
 * Signal path:  LEFT glove + RIGHT glove --(BLE)--> hub --(PPM on D10)--> radio trainer jack
 *
 * All values are in microseconds (us): 1000 = -100 %, 1500 = centre (0 %), 2000 = +100 %.
 */

#pragma once

#include <stdint.h>

// -------------------------------------------------------------------------------------------
// 1) Which glove is which.
//    The Bluetooth address of each glove, exactly as the HeadTracker GUI shows it when that
//    glove is connected over USB. Upper or lower case both work.
//    The hub ONLY connects to these two addresses - never to "whichever glove shows up first".
//    While an address is left at 00:00:00:00:00:00 that glove is never connected.
// -------------------------------------------------------------------------------------------
#define HUB_LEFT_GLOVE_ADDR  "DB:2F:4C:02:57:DF"  // "glove 1"
#define HUB_RIGHT_GLOVE_ADDR "E6:28:CC:13:35:BE"  // "glove 2" (today's flying glove)

// -------------------------------------------------------------------------------------------
// 2) Throttle direction.
//    0 = tilting the LEFT hand the "positive" way (same way that raises TR1 today) adds throttle.
//    1 = reversed: tilting the other way adds throttle.
// -------------------------------------------------------------------------------------------
#define HUB_THROTTLE_INVERT 0

// -------------------------------------------------------------------------------------------
// 3) Output channel table.
//    Each row: take channel <src_ch> from <glove> and put it on hub output channel <out_ch>.
//    Channel numbers are 1-based, like TR1..TR8 on the radio. Outputs 1..8 are available.
//    Both gloves must use the same GUI channel settings. On these gloves the board is mounted
//    turned 90 degrees, so: ch1 = hand pitch (GUI "Roll"), ch4 = hand roll (GUI "Tilt"),
//    ch2 = yaw (GUI "Pan", unused).
//
//    failsafe_us : value sent while that glove is not connected or has gone silent.
//    throttle    : true for the throttle row. It gets HUB_THROTTLE_INVERT and the
//                  re-arm rule below.
//    Any hub output channel not listed here is sent at HUB_UNUSED_CH_US.
// -------------------------------------------------------------------------------------------
enum HubGlove : uint8_t { HUB_LEFT = 0, HUB_RIGHT = 1, HUB_GLOVE_COUNT = 2 };

struct HubMapEntry {
  HubGlove glove;
  uint8_t src_ch;
  uint8_t out_ch;
  uint16_t failsafe_us;
  bool throttle;
};

static constexpr HubMapEntry HUB_MAP[] = {
    // glove      src out  failsafe throttle
    {HUB_RIGHT,   1,  1,   1500,    false},  // TR1 elevator  <- right hand pitch
    {HUB_RIGHT,   4,  4,   1500,    false},  // TR4 rudder    <- right hand roll
    {HUB_LEFT,    1,  5,   1000,    true},   // TR5 throttle  <- left hand pitch (1000 = motor off)
};

#define HUB_UNUSED_CH_US 1500

// -------------------------------------------------------------------------------------------
// 4) Failsafe timing.
//    A glove sends ~80 packets/s. If no valid packet arrives from a glove for this long, its
//    channels switch to their failsafe values (much faster than the 1 s Bluetooth link timeout).
// -------------------------------------------------------------------------------------------
#define HUB_GLOVE_TIMEOUT_MS 150

// -------------------------------------------------------------------------------------------
// 5) Throttle re-arm.
//    After the LEFT glove (re)connects - at power-up or after a dropout - the throttle output
//    stays at its failsafe value until the left hand is at or below this value (i.e. hand
//    flat or tilted to the "off" side; 1500 = flat). This stops the motor jumping to a
//    random throttle when a glove reconnects. Set to 0 to disable re-arming.
//    (Compared after HUB_THROTTLE_INVERT is applied.)
// -------------------------------------------------------------------------------------------
#define HUB_THROTTLE_REARM_BELOW_US 1550
