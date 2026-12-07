# Wing Hand hub: setup, flashing and bench test

Two gloves, one hub, one radio:

```
LEFT glove  (Nano 33 BLE Sense Rev2, stock HeadTracker v2.40) --BLE--\
                                                                      >-- HUB (Nano 33 BLE) --PPM D10--> X10S trainer jack
RIGHT glove (Nano 33 BLE Sense Rev2, stock HeadTracker v2.40) --BLE--/
```

- **Gloves:** stock firmware, no changes. Either glove can still fly the single-glove setup straight to the X10S.
- **Hub:** HeadTracker v2.40 built with `-DHT_HUB=y` (branch `wing-hand-hub`). Everything you can change is in `firmware/src/src/include/hub_config.h`.

## What the hub does

| Hub output | Source | When that glove is lost |
|---|---|---|
| CH1 (TR1) elevator | RIGHT glove ch1 (pitch) | 1500 (centre) |
| CH4 (TR4) rudder | RIGHT glove ch4 (roll) | 1500 (centre) |
| CH5 (TR5) throttle | LEFT glove ch1 (pitch) | 1000 (motor off) |
| all other channels | none | 1500 |

- **Lost glove:** a glove counts as lost after **150 ms** without a valid packet (`HUB_GLOVE_TIMEOUT_MS`).
- **Throttle re-arm:** after the left glove connects or reconnects, throttle stays at 1000 until the left hand is flat (≤ 1550). Then it follows the hand.
- **Throttle direction:** `HUB_THROTTLE_INVERT` in `hub_config.h` (0 or 1).
- **Stall guard:** if the hub's channel calculation ever stops for 250 ms, PPM output is switched off until the hub reboots. The radio then sees "trainer lost", the same as unplugging the hub.
- **RGB LED (blue):** off = no glove, blinking = one glove, solid = both. At power-up it shows the usual red calibration pattern for a few seconds first. Keep the hub still while it boots.
- **Status log:** every 2 s the hub writes `Hub: LEFT OK/--, RIGHT OK/--` to the GUI log.

## 1. Glove setup (GUI, both gloves identical)

1. Flash stock firmware: GUI → *Firmware → Upload Firmware* → *Github - Stable*, choose the **Rev2** Nano 33 BLE file → *Program*.
2. Set the output channels: Tilt (pitch) = **1**, Pan = 2 (unused), Roll = **4**. Set Bluetooth mode to *Head* (the mode your current glove uses with the X10S).
3. Write down each glove's **Bluetooth address**, shown in the GUI while that glove is connected over USB, and label the gloves LEFT and RIGHT.

## 2. Hub firmware

The hub only connects to the two addresses in `hub_config.h`:

```c
#define HUB_LEFT_GLOVE_ADDR  "AA:BB:CC:DD:EE:FF"
#define HUB_RIGHT_GLOVE_ADDR "11:22:33:44:55:66"
```

Send me the two addresses and I'll build the `.bin` files. Or build them yourself (section 7).

**First-flash file (addresses still 00:00…):** connects to nothing, so it outputs failsafe values permanently. It's useful for two things:
- It checks the wiring and the failsafe values on the Channel Monitor: TR1 and TR4 at 0 %, TR5 at −100 %.
- Its log shows `Seen tracker XX:XX:… (not configured as LEFT or RIGHT)` for every powered glove nearby, which is another way to read the addresses.

Pick the file that matches the **hub board's** revision (label on the board or box):
- ABX00030 (Nano 33 BLE Rev1) → `arduino_nano_33_ble_HUB-…bin`
- ABX00071 (Nano 33 BLE Rev2) → `arduino_nano_33_ble_rev2_HUB-…bin`

If you flash the wrong one, the LED goes **solid red** and nothing is output. That's harmless: flash the other file.

### Flashing (Windows, HeadTracker GUI v2.40)

1. Plug the hub into USB.
2. GUI → *Firmware → Upload Firmware*.
3. *Firmware Source* = **Local File** → *Choose Firmware File* → pick the hub `.bin`.
4. *Program*. The GUI puts the board into its bootloader and uploads.
5. Connect with the GUI. Under the PPM output settings set **channels = 5** and **frame length = 15000 µs**. This shortens the PPM frame from 22.5 ms for lower lag. Save.

**If the GUI can't find the board:** double-tap the reset button. The orange LED pulses, which means bootloader mode. Then press *Program* again.

### Back to stock firmware

Any board, any time: *Firmware → Upload Firmware* → *Github - Stable* → pick the stock file for that board → *Program*. If needed, double-tap reset first. Your settings stay on the board, but check them afterwards.

## 3. Wiring the hub

- **D10 → 1 kΩ resistor → trainer jack tip. GND → jack sleeve.** Leave the ring unconnected.
  - **Check the X10S jack pinout with a multimeter before plugging in.**
- **Power:** a USB power bank on the hub's USB port, or a 2S LiPo to VIN (4.5–21 V). **Not** a 1S LiPo on VIN (too low).
- **If the Channel Monitor shows garbage:** turn on *Invert PPM Output* in the hub's GUI.

## 4. Radio (X10S), hub mode

- **Trainer mode: Master/Jack.** This also stops the X10S's own Bluetooth from grabbing a glove.
- **Elevator:** mix source TR1. Unchanged.
- **Rudder:** mix source TR4. Unchanged.
- **Throttle:** change the mix source **TR1 → TR5**. Keep weight 110, offset −100, Replace, SF.
  - With that mix, centre (0 %) **and** −100 % are both motor off. That covers two cases:
    - a lost glove (the hub sends −100 %);
    - a dead or unplugged hub (the radio falls back to centre when the trainer signal disappears; **bench test 3c checks this**).

**Back to single-glove flying:** trainer mode Master/Bluetooth, pair with the glove as before, throttle mix source back to TR1, hub off.

## 5. Bench test, PROP OFF, X10S Channel Monitor

**Before you start:** prop removed, plane restrained, SF on.

1. **Each glove alone** (the other glove off):
   - RIGHT only:
     - Tilting the hand moves only TR1.
     - Rolling the hand moves only TR4.
     - TR5 stays at −100 %.
     - Check that elevator and rudder move the right way.
   - LEFT only:
     - Pitching the hand moves only TR5.
     - TR1 and TR4 stay at 0 %.
     - Flat hand = motor off; tilting the "on" way raises throttle. If it's the wrong way, set `HUB_THROTTLE_INVERT 1`.
     - Tilting the "off" way must keep the motor off.
2. **Both gloves together:** move each axis on its own.
   - Left pitch moves only TR5.
   - Right roll moves only TR4.
   - Right pitch moves only TR1.
   - The hub LED is solid blue.
3. **Failsafe** (with some throttle held on the left hand):
   - a. Switch the LEFT glove off. TR5 drops to −100 % at once and the motor stops. Switch it back on with the hand tilted: the motor stays off until you flatten your hand.
   - b. Switch the RIGHT glove off. TR1 and TR4 go to 0 %. Throttle is unaffected, and the motor keeps running if the left glove is still on.
   - c. Unplug the hub, or switch it off. **Watch what the X10S does: the motor must stay or go off.** If it doesn't, stop and tell me before flying.
4. **Range and lag:**
   - Walk 15–20 m away with the gloves and hub on you. Nothing should drop out, because the gloves are always near the hub; the plane's own link is unchanged.
   - Lag: film your hand and a servo horn at 240 fps and count frames from the start of the hand movement to the servo moving. Do it once in hub mode and once in single-glove mode to compare. One frame is 4.2 ms.
5. **Reboot order:**
   - Power up in every order: hub first, gloves first, left before right, and the reverse.
   - Reboot one glove mid-session.
   - Each time, the hub must show both gloves again within a few seconds, and throttle must need a flat hand before it arms.
   - **Remember:** a glove that reboots re-centres on whatever position your hand is in, so treat a glove reboot in the air as "land now".

## 6. Expected lag

Compared with today's single glove straight to the X10S:
- the hub adds its 7 ms calculation loop (about 3.5 ms on average);
- the PPM frame adds about 7.5 ms on average with the 15 ms setting (22.5 ms frame by default).

The glove-to-hub Bluetooth hop *replaces* the glove-to-X10S hop. So expect about **+10–15 ms on average, up to about +25 ms**. That's roughly 2–4 frames at 240 fps.

## 7. Logic tests (no hardware needed)

`firmware/src/tests/hub/run_tests.sh` runs the hub code on a normal PC. A copy of the glove's own packet encoder feeds it packets, and the tests check:
- every value 988–2012 on every channel decodes correctly;
- 20 000 interleaved packets from two gloves: no drops, no mix-ups;
- 43 000+ corrupted or truncated packets are all rejected;
- the channel table, the 150 ms failsafe, disconnects, the throttle re-arm, the LED states and the stall guard;
- an unknown tracker is never connected.

To run them (Linux, macOS or the Dev Container): `./run_tests.sh`.

These tests found a real problem before any hardware was involved. The stock HeadTracker packet decoder drops about 1 in 8 packets, depending on the hand angle: harmless in stock Receive mode, but a throttle cut for the hub. The hub now uses its own decoder and drops none.

## 8. Building it yourself (optional)

HeadTracker uses Zephyr 3.7.1 with `west`, not PlatformIO. On Windows the easiest route is the repo's VS Code **Dev Container** (Docker Desktop + the VS Code *Dev Containers* extension, then *Reopen in Container*). Inside it:

```bash
cd firmware/src
```

```bash
west build -p -b arduino_nano_33_ble -- -DHT_HUB=y
```

For a Rev2 hub board add `-DBOARD_REV2=y`. The output is `build/zephyr/*_HUB-*.bin`.

Also:
- After cloning, fetch the sensor libraries: `git submodule update --init`. GitHub zip downloads leave them out.
- Without `-DHT_HUB=y` the build is byte-identical to stock v2.40.
