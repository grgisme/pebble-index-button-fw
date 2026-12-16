# Flash checklist

Read all of it before touching a ring. Flashing can brick the ring. You do this at your own risk (see the README).
The ring is sealed: there is no practical hardware recovery, so the first flash is also the only test unless you own a
spare or a DA14535 dev kit.

## 1. Before you touch the ring (no risk)

1. Build twice and compare hashes to confirm the build is stable on your machine.
2. Run the checks: `cd harness && make test` (host simulation) and `m0/build.sh && python m0_run.py`
   (the SDK-built object under the Unicorn emulator; `pip install unicorn capstone`).
3. Know your key: `keys/ring.key`. The phone app that reads the ring needs the same value. A rebuild with a new key
   means the ring and the app must change together.

## 2. Rehearse the way back first (stock ring, nothing changed yet)

The route back goes through failsafe and the official Pebble app. It is documented by the flasher author. Prove it
on your ring before overwriting anything:

1. Install the official Pebble (Core Devices) app and confirm it sees the ring.
2. Install the flasher app. It should show the ring as OFFICIAL.
3. Flasher "Enter failsafe". The ring resets and the flasher shows FAILSAFE.
4. Phone online, official app open and running, ring near. The official app should notice a failsafe ring and
   reflash stock by itself. Wait. The ring should come back as OFFICIAL.
5. Only if step 4 worked, continue. If not, stop and read the flasher wiki's recovery pages.

## 3. Flash

Phone: Android 12+, Bluetooth on, network OFF (airplane mode with Bluetooth on). The official app embeds the same
library and will auto-update a custom image back to stock if it has internet and Bluetooth. The flasher's manifest also
declares the INTERNET permission. Revoking the official app's Bluetooth permission while you work is a second guard.

1. Ring in FAILSAFE. The failsafe loader at flash 0x00000 is never touched by this project.
2. Flasher "Flash CFW" (built with `-PcfwLocal` pointing at your `build/DA14531_App.bin`). Failed updates interleaved
   with retries in its log are normal; one success is the result.
3. The ring reboots into this firmware. For 30 s it advertises connectable as "Pebble Index CFW" (company 0xFFFF).
4. **Press the ring button once inside that 30 s window.** The boot-attempt log is cleared only after the first press
   following each boot. Skipping it is safe (after 4 boots the failsafe refuses the image and takes over) but then the
   ring does not work.
5. Press the ring and watch for the adverts with any BLE scanner or your own app (format in the README).

## 4. Restore to stock

From any state where the ring still wakes:

- A, 5 clicks: five presses, each within 1.5 s of the previous. The ring invalidates its image and resets to failsafe.
- B, control point: reboot the ring (a 5 s button hold triggers a silicon reset), then inside the 30 s window use the
  flasher's "Enter failsafe" (it writes 0x00 to the control point).
- C, boot counter or watchdog: a hung image or one that never clears the boot log is taken over by the failsafe by
  itself after up to 4 boots.

Then, in failsafe: phone online, official Pebble app open and running, ring near. The official app reflashes stock.
The failsafe advertises intermittently (press the button to refresh). If nothing recovers it, the failsafe image is
intact and the problem is the phone side (internet, official app state), not the ring.

## 5. Risks, honestly

1. **Limited hardware testing.** The host simulation and emulator cover the decision logic only. Parts that only a
   ring can prove: 20 ms non-connectable adverts (the SDK source allows them; the firmware falls back to connectable if
   refused), the 3 ms debounce, the boot nonce source (`co_rand_byte`), kernel timers in extended sleep (the 30 s window
   and 300 ms burst end), and cutting the flash rail after a deep power-down command.
2. **Real brick path (needs SWD, meaning opening a sealed ring):** an image that boots, clears the boot log on the first
   press, then never wakes again (wake-up counter dead) while also failing the other safety nets. The design has several
   nets (deferred boot-log clear, the 30 s window after every reboot, 5 s hold silicon reset, watchdog NMI) but only a
   ring can prove them. Probability is low, the cost is a destroyed ring.
3. **Security.** During the 30 s window anyone in range can write 0x00 and force the ring into failsafe (no BLE security,
   as in the upstream CFW, but only for 30 s after a reboot instead of always). Outside the window the ring is
   non-connectable. Adverts carry a 32-bit MAC with a per-ring key; a captured advert can be replayed if the receiver
   does not track the sequence number; a replay of a current-boot advert while the ring is silent is accepted once.
   Static address, fixed layout and clear-text press timing are trackable.
4. **Battery (modeled, not measured).** Each reboot costs about 6 mC for the 30 s window (about 0.3 percent of a 56 mAh
   cell). A 5 s hold in a pocket reboots the ring.
5. **The official app can overwrite the image** if it has internet and Bluetooth. Keep the network off while flashing and
   consider leaving the official app uninstalled afterwards.
6. **Boot nonce collisions** (1 in 256 per reboot): after a reboot into the same nonce, a receiver that tracks sequence
   numbers ignores presses until the sequence passes the old one. Self-corrects; press again.
7. **Held buttons longer than 3 s** stop advertising until release.
8. **Third-party code in the flasher APK** (the stock flasher plus the official Pebble library it embeds). Build it
   yourself with `-PcfwLocal` so it never downloads a firmware image.
