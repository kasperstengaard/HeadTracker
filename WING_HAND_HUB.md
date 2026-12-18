# Wing Hand hub (HeadTracker v2.2x): setup, flashing and bench test

Two gloves, one hub, one radio:

```
LEFT glove  "glove 1"  DB:2F:4C:02:57:DF  (stock HeadTracker v2.21) --BLE--\
                                                                            >-- HUB (Nano 33 BLE Rev1) --PPM D10--> X10S trainer jack
RIGHT glove "glove 2"  E6:28:CC:13:35:BE  (stock HeadTracker v2.21) --BLE--/
```

- **This branch (`wing-hand-hub-v2.2`)** is built on `00ff78e`, the exact firmware your gloves run (GUI v2.2 shows it bottom right). The GUI only connects to firmware of its own major version, so the hub has to be v2.2x too.
  - Branch `wing-hand-hub` has the same hub on HeadTracker v2.40, if you ever move everything to GUI v2.4.
- **Gloves:** stock firmware, no changes. Either glove can still fly the single-glove setup straight to the X10S.
- **Hub:** this firmware built as PlatformIO environment `Wing_Hand_Hub-Nano33_BLE`. Everything you can change is in `firmware/src/src/include/hub_config.h`.

## What the hub does

| Hub output | Source | When that glove is lost |
|---|---|---|
| CH1 (TR1) elevator | RIGHT glove ch1 (hand pitch) | 1500 (centre) |
| CH2 (TR2) throttle | LEFT glove ch1 (hand pitch) | 1000 (motor off) |
| CH4 (TR4) rudder | RIGHT glove ch4 (hand roll) | 1500 (centre) |
| all other channels | none | 1500 |

- **Lost glove:** a glove counts as lost after **150 ms** without a valid packet (`HUB_GLOVE_TIMEOUT_MS`).
- **Throttle re-arm:** after the left glove connects or reconnects, throttle stays at 1000 until the left hand is flat (≤ 1550). Then it follows the hand.
- **Throttle direction:** `HUB_THROTTLE_INVERT` in `hub_config.h` (0 or 1).
- **Stall guard:** if the hub's channel calculation ever stops for 250 ms, PPM output is switched off until the hub reboots. The radio then sees "trainer lost", the same as unplugging the hub.
- **RGB LED (blue):** off = no glove, blinking = one glove, solid = both. At power-up it shows the usual red calibration pattern for a few seconds first. Keep the hub still while it boots.
- **Status log:** every 2 s the hub writes `Hub: LEFT OK/--, RIGHT OK/--` to the GUI log.

## 1. Glove setup (GUI v2.2, both gloves identical)

Your gloves have the board mounted turned 90°, so the GUI's "Roll" is your hand's pitch. **Copy glove 2's settings to glove 1.** Glove 1 currently has all channels Off.

| IMU output | Channel | Reverse |
|---|---|---|
| Tilt | **4** | as glove 2 (off) |
| Roll | **1** | as glove 2 (off) |
| Pan | 2 | as glove 2 (on) |

- **Bluetooth tab:** Mode = *FrSky - Wireless Transmitter (Head)* on both gloves. Then *Save Settings* and *Reboot*.
- **Mounting:** mount glove 1's board **the same way round** as glove 2's. Otherwise pitch and roll swap, or move the wrong way.
- **If a glove ever needs reflashing:** *Firmware → Upload Firmware* → *Github - Stable* → *Arduino Nano 33 Sense Revision 2 - v2.21* (Sense Rev2 boards only).

**LEFT/RIGHT:** I assumed glove 2 (today's flying glove) is RIGHT and glove 1 is LEFT. To swap, exchange the two addresses in `hub_config.h` and rebuild.

## 2. Hub firmware

Pick the file for the **hub board's** revision. Yours is Rev1 (MPM3610 regulator, label ABX00030):
- Rev1 → `BLE_HUB_v2_21_00ff78e.bin`
- Rev2 (ABX00071) → `BLE_SR2_HUB_v2_21_00ff78e.bin`

If you flash the wrong one, the LED goes **solid red** and nothing is output. That's harmless: flash the other file.

### Flashing (Windows, HeadTracker GUI v2.2)

1. Plug the hub into USB.
2. GUI → *Firmware → Upload Firmware*.
3. *Firmware Source* = **Local File** → *Choose Firmware File* → pick the hub `.bin`.
4. *Program*. The GUI puts the board into its bootloader and uploads.
5. Connect with the GUI. On the **PPM** tab:
   - Check the PPM **output pin is D10** (the default).
   - Set **channels = 5** and **frame length = 15000 µs**. This shortens the PPM frame from 22.5 ms for lower lag.
   - *Save Settings*.
   - Leave the hub's own Tilt/Roll/Pan channels as they are: the hub firmware ignores them.

**If the GUI can't find the board:** double-tap the reset button. The orange LED pulses, which means bootloader mode. Then press *Program* again.

### Back to stock firmware

Any board, any time: *Firmware → Upload Firmware* → *Github - Stable* → pick the stock file for that board → *Program*. If needed, double-tap reset first. Your settings stay on the board, but check them afterwards.

## 3. Wiring the hub

- **D10 → 1 kΩ resistor → trainer jack tip. GND → jack sleeve.** Leave the ring unconnected.
  - **Check the X10S jack pinout with a multimeter before plugging in.**
- **Power:** a USB power bank on the hub's USB port, or a 2S LiPo to VIN (4.5–21 V). **Not** a 1S LiPo on VIN (too low).
- **If the Channel Monitor shows garbage:** turn on *Invert PPM Output* on the hub's PPM tab.

## 4. Radio (X10S), hub mode

- **Trainer mode: Master/Jack.** This also stops the X10S's own Bluetooth from grabbing a glove.
- **Elevator:** mix source TR1. Unchanged.
- **Rudder:** mix source TR4. Unchanged.
- **Throttle:** change the mix source **TR1 → TR2**. Keep weight 110, offset −100, Replace, SF.
  - With that mix, centre (0 %) **and** −100 % are both motor off. That covers two cases:
    - a lost glove (the hub sends −100 %);
    - a dead or unplugged hub (the radio falls back to centre when the trainer signal disappears; **bench test 3c checks this**).

**Back to single-glove flying:** trainer mode Master/Bluetooth, pair with glove 2 as before, throttle mix source back to TR1, hub off.

## 5. Bench test, PROP OFF, X10S Channel Monitor

**Before you start:** prop removed, plane restrained, SF on.

0. **Hub alone, no gloves on:**
   - The blue LED is off.
   - TR1 and TR4 are at 0 %, TR2 at −100 %.
   - The hub's GUI log shows `Hub: LEFT --, RIGHT --` every 2 s.
1. **Each glove alone** (the other glove off):
   - RIGHT (glove 2) only:
     - Pitching the hand moves only TR1.
     - Rolling the hand moves only TR4.
     - TR2 stays at −100 %.
     - The LED blinks.
     - Check that elevator and rudder move the right way.
   - LEFT (glove 1) only:
     - Pitching the hand moves only TR2.
     - TR1 and TR4 stay at 0 %.
     - Flat hand = motor off; tilting the "on" way raises throttle. If it's the wrong way, set `HUB_THROTTLE_INVERT 1`.
     - Tilting the "off" way must keep the motor off.
2. **Both gloves together:** move each axis on its own.
   - Left pitch moves only TR2.
   - Right roll moves only TR4.
   - Right pitch moves only TR1.
   - The LED is solid blue.
3. **Failsafe** (with some throttle held on the left hand):
   - a. Switch the LEFT glove off. TR2 drops to −100 % at once and the motor stops. Switch it back on with the hand tilted: the motor stays off until you flatten your hand.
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
- each glove's address lands in the right slot, and an unknown tracker is never connected.

To run them (Linux or macOS): `./run_tests.sh`.

These tests found a real problem before any hardware was involved. The stock HeadTracker packet decoder drops about 1 in 8 packets, depending on the hand angle: harmless in stock Receive mode, but a throttle cut for the hub. The hub uses its own decoder and drops none.

## 8. Building it yourself (optional)

HeadTracker v2.2x builds with **PlatformIO** (VS Code + the PlatformIO extension).
1. Open the folder `firmware/src`.
2. In the PlatformIO sidebar, build the environment **`Wing_Hand_Hub-Nano33_BLE`**, or `Wing_Hand_Hub-Nano33_BLE_Rev_2` for a Rev2 hub board.
3. The output is `.pio/build/<environment>/BLE_HUB_v2_21_<rev>.bin`.

Notes:
- The hub environments use platform `nordicnrf52@9.5.0`. The stock environments ask for 9.4, which PlatformIO no longer offers. 9.5.0 has the same Zephyr (2.7.1) and compiler; it only updated an Arduino library this firmware doesn't use.
- Python 3.12 or newer also needs `pip install setuptools` in PlatformIO's Python. Zephyr 2.7's scripts need the old `distutils` module.
- After cloning, fetch the sensor libraries: `git submodule update --init`. GitHub zip downloads leave them out.
- The stock glove builds of this branch are byte-identical to stock `00ff78e` (checked for Nano 33 BLE and Sense Rev2).
