# pebble-index-button-fw

Button-only custom firmware for the Pebble Index 01 smart ring (Renesas DA14535).
A press makes the ring broadcast a tiny signed Bluetooth LE advert. No microphone, no LED, no connection needed.

> **WARNING: USE ENTIRELY AT YOUR OWN RISK.**
> This software is provided "AS IS", without warranty of any kind (see the MIT license). Flashing custom firmware
> can **permanently brick your ring** (a sealed device with no spare and no practical hardware recovery) and may void
> any warranty. The authors accept **no liability** for any damage, loss or consequence of using it.
> This project is **not affiliated with or endorsed by Pebble, Core Devices or Renesas.**
> The security is minimal: **there is no BLE security beyond the 32-bit advert MAC described below.** In
> particular, for **30 seconds after every ring boot the ring is connectable with NO authentication**, and anyone in
> radio range during that window can write to its control point and force it back to the failsafe loader (it then
> needs reflashing). Adverts are not encrypted, so press timing is visible to anyone listening.

## What it does

- Idle: extended sleep, radio off. The button is the only wake source.
- Press edge: a **non-connectable** advert burst at a 20 ms interval, carrying a press flag, a 16-bit sequence
  number, a per-boot random nonce and a 32-bit SipHash-2-4 MAC. The release edge updates the payload in place.
  The burst ends 3000 ms after the last edge (a held button re-announces for at most 3 s). If the stack refuses a
  20 ms non-connectable advert, it falls back to a connectable one.
- No microphone, no LED, no audio. The GATT database holds one recovery control point.
- Recovery (the way back to the stock firmware): a watchdog NMI, a boot-attempt counter in the
  failsafe loader, an 8 s button hold (silicon reset), and the 30 s connectable window after every boot in which
  writing `0x00` to the control point enters failsafe. From failsafe the official Pebble app reflashes stock.

## How it differs

| | Stock firmware | Upstream community CFW | This firmware |
|---|---|---|---|
| Idle radio | slow adverts (gaps ~1.3 s p50 as seen by a phone) | silent | silent |
| What a press produces | nothing a scanner can use quickly | click count in adverts, announced when the click ends | an advert burst on the press edge itself |
| Mic / LED / clip transfer | n/a | yes | removed |
| Advert | service UUID, company 0x0EEA | name "Pebble Index CFW" | company 0xFFFF, no UUID, no name, MAC-protected |

The upstream CFW (https://github.com/elvisoliveira/pebble-index-cfw, with a fork by GOROman) is the base: its build
system, board pinout and recovery ideas are reused (MIT). This project removes the audio and LED code and turns it into
a push-to-talk-style button: the ring only says "pressed" or "released" and a phone app does the rest.

## Advert format

Manufacturer-specific data, company ID **0xFFFF** (reserved for testing, so filter on the payload and the MAC, not the
ID alone). No service UUID, no local name. On air the advert is the ROM's 3-byte Flags AD followed by:

```
0B FF FF FF  vf ss SS bb m0 m1 m2 m3
len=11, type=0xFF, company 0xFFFF (little endian), then 8 payload bytes
```

| Byte | Meaning |
|---|---|
| `vf` | `version << 4 \| flags`. Version is 1. flags bit0 = 1 pressed, 0 released. bit1 = 1 recovery-window advert (connectable, sent only in the 30 s after boot). |
| `ss SS` | 16-bit sequence number, little endian. Increments on every debounced edge (press and release alike). |
| `bb` | boot nonce, differs on every boot (previous nonce plus a random step, kept in retained RAM). A change means the ring rebooted. |
| `m0..m3` | MAC: low 32 bits of SipHash-2-4(key, `bb ss SS vf`), little endian. Key is 16 bytes, the build-time ring key in the order of its 32 hex characters. |

Receiver rules: check the version nibble, recompute the MAC with the ring key, drop it on mismatch, then drop anything
whose (boot, seq) is not newer than the last accepted one (compare sequence numbers as 16-bit serial numbers, reset
tracking when the boot nonce changes). A burst repeats the same payload many times; dedupe by sequence number.

Test vector: key `000102030405060708090a0b0c0d0e0f`, boot `A7`, seq 1, flags byte `11` gives MAC bytes `f0 52 88 34`, so
the manufacturer AD is `0B FF FF FF 11 01 00 A7 F0 52 88 34`. (`harness/m0_run.py` checks the firmware code against an
independent Python SipHash.)

Android scan filter idea: `ScanFilter.Builder().setManufacturerData(0xFFFF, ByteArray(0), ByteArray(0))`, low-latency
scan mode, no duplicate filtering.

## Results

- **Measured** (author's ring and phone, one unit each, so treat as indicative): **7 to 15 ms** from a press advert
  reaching the phone to the phone app reacting to it.
- **Modeled, ring side** (host simulation of the real button logic with datasheet timing, `harness/sim.c`): first advert
  about **14 ms p50, 19 ms p95** after the button edge. The model is not an emulation of the radio.
- **Modeled battery life, NOT measured:** about **1.9 years** at 10 presses per day and **1.8 years** at 50 per day
  (56 mAh cell, 80 percent usable, 2.7 uA sleep floor from the datasheet, assumed wake and radio costs, excludes
  self-discharge). `harness/power_model.py` lists every assumption; run it to see them. Nobody has measured it.
- The decision logic (`src/button_core.c`) passes a host simulation (`harness/`, `make test`) and a Cortex-M0+
  emulator run of the compiled object (`harness/m0`, needs `pip install unicorn capstone`).

Caveat: the image the author flashed was built with hand-edited SDK config files. This public tree regenerates those from
your SDK copy (see below) and produces a near-identical image (the `button_core` object is identical; total size differs
by 8 bytes). That exact public build has not been run on a ring. Do not assume it behaves identically.

## Build

You need `arm-none-eabi-gcc` (13.x tested), `cmake`, `python3`, and your **own** copy of the Renesas **DA145xx SDK
6.0.22.1401** (free download from Renesas with an account). This repo contains **no Renesas or Dialog code**: no config
templates, no linker scripts. `tools/fetch-sdk-files.py` builds those from your SDK into `sdk-derived/` (gitignored)
and applies this project's settings from `overlay/`.

```
tools/gen-key.sh                                   # once: random 128-bit ring key in keys/ring.key (gitignored)
./build.sh /path/to/DA145xx_SDK/6.0.22.1401        # -> build/DA14531_App.bin (about 19.7 KB)
```

The key is a build-time parameter: `./build.sh <sdk> -DRING_KEY=<32 hex chars>` or `-DRING_KEY_FILE=<file>`. There is no
default key; the build refuses to run without one. **The key is inside the binary you build.** Never publish a build or
the key. Your phone app needs the same key.

The ring's public Bluetooth address comes from the SDK default. Give each ring its own by setting
`CFG_NVDS_TAG_BD_ADDRESS` in `overlay/da1458x_config_advanced.overlay.h` if you run more than one.

## Flash

Use the upstream flasher app, https://github.com/elvisoliveira/pebble-index-flasher (Android 12+), and build it with
your image so it never downloads a third-party firmware:

```
./gradlew assembleDebug -PcfwLocal=/path/to/pebble-index-button-fw/build/DA14531_App.bin
```

The flasher wraps the image in the 64-byte header the ring expects. Read `docs/FLASH-CHECKLIST.md` first. Short version:

1. Rehearse the way back to stock **before** flashing anything (checklist, section 2).
2. Put the phone offline (airplane mode with Bluetooth on). **The flasher declares the INTERNET permission** in its
   manifest, and the official Pebble app can auto-reflash stock onto a custom image when it has internet and
   Bluetooth. Deny the flasher network access, keep the phone offline, and consider revoking the official app's
   Bluetooth permission while you work.
3. Put the ring in failsafe, flash, then **press the ring once within the 30 s window**. The boot-attempt log is
   cleared only after the first press; skipping that makes the failsafe take the ring back after a few boots.

## Restore stock

There is no click-count gesture: it was removed because fast clicking triggered it by accident.

Any of: an 8 s hold (reboots the ring), then the flasher's "Enter failsafe" inside the
30 s window; or just let the boot counter trip after 4 boots with no press. Then, with the phone online, the official
Pebble app open and the ring near, the official app reflashes stock by itself. Details:
https://github.com/elvisoliveira/pebble-index-flasher/wiki/Recovering-a-stock-ring

## Layout

- `src/button_core.c`, `include/button_core.h`: SDK-free logic (state machine, SipHash, recovery window).
- `src/user_app.c`: maps that logic onto the SDK, debounces the button, owns the flash.
- `harness/`: host simulation, Cortex-M0+ emulator run, power and latency model.
- `overlay/`, `tools/`: SDK settings and the script that applies them to your SDK copy.
- `docs/`: flash checklist and baseline build notes.

## License and credits

MIT, see `LICENSE`. Based on the MIT-licensed community firmware by Elvis Oliveira
(https://github.com/elvisoliveira/pebble-index-cfw) and GOROman's fork; the upstream license carries the line
"Copyright 2021 Mikolaj Stawiski", which is kept. Renesas, Dialog, Pebble and Core Devices are trademarks of their
owners and are used only to describe compatibility.

## Changelog

- fix: removed 5-click failsafe, it triggered by accident; random boot nonce (never repeats the previous boot). Long hold is now 8 s. Burst 3000 ms.
