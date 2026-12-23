# Controller firmware (`esp32/controller/`)

Two firmwares live here:

- **v1**: `src/main.cpp` (envs `door`, `elevator`) and `src/enroller_main.cpp`. This is what
  runs in the building. **Don't change it.** `firmware-release.yml` builds and uploads it
  from `main`.
- **v2 (M0, in progress)**: `lib/access_core/`. The controller logic, written without
  Arduino calls so the same code runs on the ESP32 and on a PC. The hardware sits behind
  small interfaces (`hal.h`): clock, filesystem, HTTP, relay, updater, log.

v2 talks to the backend through the same endpoints and headers as v1
(`/device/{id}/sync`, `/device/{id}/version`), so it needs no backend change.

## Testing without hardware

| Layer | What runs | Command |
|---|---|---|
| 1. Unit | `access_core` with fakes (a clock moved by hand, a filesystem that loses power mid-write, scripted HTTP) | `cd esp32/controller && pio test -e native` |
| 2. Host | the same code as a Linux program (`src/host/`) against the real backend over HTTP | `pio run -e host`, then `cd backend && .venv/bin/python -m pytest tests/test_firmware_host.py` |
| ESP32 compile | `access_core` built with the ESP32 toolchain, plus the v1 envs | `pio run -e core-esp32` |

Layer 2 needs libcurl (`libcurl4-openssl-dev` on Ubuntu; Arch has it already). Its tests
start the backend on a free local port with the throwaway `access_test` database. CI runs
all of it (`.github/workflows/firmware.yml`). Nothing there uploads firmware or uses
secrets.

You can drive the host program yourself against the local backend (`docs/backend.md`):

```sh
.pio/build/host/program --backend http://127.0.0.1:8000 --device-id HOST0001 \
  --secret <that device's secret> --pin-salt local --data /tmp/door-flash
# then type: pin 123456 | tag 3735928559 | advance 60 | net off | status | events | crash
```

The device needs a row in the local `devices` table, with `device_type` `door-v2`.

### What the tests prove (v1 behaviour → v2)

- **Reboot during an internet outage.** v1 keeps keys in RAM only, so nobody gets in after a
  reboot. v2 loads keys from flash before touching the network. The host test reboots, and
  also kills the process, with the backend unreachable.
- **Power cut while saving keys.** Unit tests cut the power after every byte of a save. Loading
  afterwards always gives the complete old keys or the complete new ones. A damaged file
  opens for nobody until the next sync.
- **Revocation.** v1 takes up to 2 h (the code comment says 2 minutes, but the value is
  2 hours). v2 takes about 1 minute: a cheap version check every minute, and a full sync only
  when the version changes or every 6 h.
- **NTP.** v1 asks once, at boot; if WiFi was down then, HTTPS fails until the next reboot.
  v2 retries with backoff until NTP answers.
- **Keypad.** Lockout after 5 wrong codes: 30 s, doubling to 15 min. v1 had none. v2 also
  never logs PINs or their hashes; v1 prints both to the serial port.
- **Relay.** v1 freezes everything during `delay(unlockMs)`. v2 doesn't block, and no HTTP call
  starts while the door is open or someone is typing.
- **Firmware updates.** The sha256 is checked before installing (as in v1). A failed update
  isn't retried for an hour (v1 re-downloads it on every sync). A v1 release is never
  offered to a v2 device, because of its separate `device_type`. Boot-loop detection
  works as in v1.
- **Event log.** Grants, denials, lockouts, syncs and cache problems go to a ring buffer saved
  to flash (up to a minute of events can be lost on a power cut). Uploading it needs a new
  endpoint (`POST /v2/device/{id}/events`), which is the next step.

### What only real hardware can check (bench session)

- Wiegand timing from the T-AC03, including 4- vs 8-bit key mode.
- Relay/strike behaviour, and brown-outs when the relay switches.
- LittleFS: whether `rename` replaces an existing file (`atomic_file.cpp` copes either way),
  real power cuts during writes, and flash wear.
- WiFi through the 4G router: reconnects, TLS with the real certificate, timeouts.
- Memory: heap after hours of syncing, and a sync of all 153 flats.
- Flash encryption and Secure Boot v2 (irreversible eFuses: rehearse on a spare board).

## v2 rollout plan (nothing here happens without your go-ahead)

1. **Bench (France).** Write the ESP32 adapters (LittleFS, HTTPClient, Wiegand, GPIO,
   Update), replacing `src/esp32_check/`. Flash one board **by USB** and point it at the local
   or a staging backend, never production. Work through the hardware checklist above.
2. **Backend before any elevator runs v2.** The sync endpoint only applies the
   "elevator PINs off" setting to `device_type == "elevator"`. An `elevator-v2` device
   would still get every PIN. Treat `elevator-v2` as an elevator in a new, tested change
   first. That doesn't change v1 devices, but it is a change to an existing endpoint, so
   it needs your review.
3. **Canary door (Georgia).** Install v2 by USB on one door, with a `door-v2` device row.
   v1 releases can't reach it and v2 releases can't reach the v1 devices, because OTA is
   matched by `device_type`. Run it for 1–2 weeks next to the v1 doors.
4. **Rollback.** Flash v1 back by USB and set the row back to `door`. Later, once v2 OTA
   is proven on the canary, re-activating the last good v2 release works too.
5. **The rest.** One device at a time, by USB on a site visit, or by OTA only after
   step 3 has shown OTA works on v2.
