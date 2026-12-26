# SimpleOTAClient

> Thin Arduino-ESP32 client library for the [SimpleOTA](https://simpleota.com) firmware update platform.

![Platform: ESP32](https://img.shields.io/badge/platform-ESP32-blue)
![Framework: Arduino](https://img.shields.io/badge/framework-Arduino-teal)
![Version: 1.3.0](https://img.shields.io/badge/version-1.3.0-green)
![License](https://img.shields.io/badge/license-MIT-lightgrey)

Integrates your ESP32 project with SimpleOTA in a few lines: check for an update, stream and flash it with on-the-fly SHA-256 verification, and let the library handle all the protocol bookkeeping. The application owns Wi-Fi and decides when to check; this library does the rest.

Local OTA (ArduinoOTA, espota, ElegantOTA) is for a board on your desk. SimpleOTA is managed fleet OTA for ESP32 when those devices are in the field, without pulling you into a full IoT platform.

You upload a .bin from PlatformIO, ESP-IDF, Arduino, or CI, and devices check in on their own. Eligible ones get a short-lived pre-signed URL and pull firmware straight from object storage. Rollouts can start at 5% with deterministic bucketing, so the same unit stays in the same cohort. Builds can be Ed25519-signed and verified on the device during download, before the new partition is marked bootable. After reboot there's a trial window: crash or no successful check-in, and the device rolls back.

Signing here protects the delivery path. It is not Secure Boot. They stack if you already use Secure Boot.

[Quickstart (project, client, first update)](https://wiki.simpleota.com/getting-started/?utm_source=arduino_lib&utm_medium=readme&utm_campaign=signup_v1)

Starting a new project? [simpleOTA-starter-arduino](https://github.com/wassie-dev/simpleOTA-starter-arduino) is a template repo with a working sketch and a GitHub Actions release workflow already set up.

[Site](https://simpleota.com/?utm_source=arduino_lib&utm_medium=readme&utm_campaign=signup_v1)

---

## Table of contents

- [Features](#features)
- [Requirements](#requirements)
- [Installation](#installation)
- [Quick start](#quick-start)
  - [Managed mode](#managed-mode)
  - [Polling mode](#polling-mode)
- [Tokens](#tokens)
  - [Moving devices to a registration token](#moving-devices-to-a-registration-token)
- [Build numbers](#build-numbers)
- [API reference](#api-reference)
- [Build options](#build-options)
- [Update lifecycle](#update-lifecycle)
- [Security](#security)
  - [Signed firmware](#signed-firmware)
- [Rollback](#rollback)
  - [Testing rollback](#testing-rollback)
- [Anti-rollback](#anti-rollback)
- [Logging](#logging)
- [Partition table](#partition-table)
- [Footprint](#footprint)
- [Limitations](#limitations)
- [Troubleshooting](#troubleshooting)
- [Arduino and ESP-IDF](#arduino-and-esp-idf)
- [Upgrading from 0.x](#upgrading-from-0x)
- [License](#license)

---

## Features

- **The same API as the ESP-IDF component:** `simpleota.h`, built from the same sources, so code that uses SimpleOTA moves between Arduino and ESP-IDF unchanged.
- **One image for every device:** the firmware carries one registration token. Each device registers with it, gets a token of its own and keeps that in NVS. Needs library 1.3.0 or newer. See [Tokens](#tokens).
- **Managed or polling:** `simpleota_start()` runs the checks from the library's own task; or call `simpleota_check()` then `simpleota_apply()` yourself.
- **Streaming download with on-the-fly SHA-256:** firmware is verified before the partition is committed; no second pass, no large RAM buffer.
- **NVS build-number persistence:** the library reads and writes the SimpleOTA-assigned build number automatically.
- **Status event reporting:** reports the full update lifecycle back to the SimpleOTA backend.
- **On-device firmware signature verification:** signed artifacts are verified against your pinned Ed25519 public key, streamed during download, before the image is ever marked bootable. Strict signing also checks a second signature over the project id, the build number and the image's SHA-256 before the download starts. See [Signed firmware](#signed-firmware).
- **Trial install with rollback:** every new image runs as a trial, and goes back to the previous image if it crashes, hangs, or is not confirmed within the confirm timeout. See [Rollback](#rollback).
- **Anti-rollback:** an offer older than the running build is refused. See [Anti-rollback](#anti-rollback).
- **No external dependencies:** uses `esp_http_client`, OTA and NVS from the ESP-IDF inside Arduino-ESP32. The library is [SimpleOTAClient-core](https://github.com/wassie-dev/simpleOTAClient-core), copied into `src/sota_core`, with a vendored copy of [Monocypher](https://monocypher.org) 3.1.3 for Ed25519; nothing to install.
- **Compatible with Arduino-ESP32 2.x and 3.x**.
- **Secure by default:** TLS is always verified, against the certificate bundle built into Arduino-ESP32 2.0.4 and later (on 2.0.0 to 2.0.3, against the bundled ISRG Root X1, ISRG Root X2 and GTS Root R4 certificates); no configuration needed for production.

---

## Requirements

| Requirement | Version |
| --- | --- |
| Arduino-ESP32 core | 2.x or 3.x |
| Target hardware | Any ESP32 variant |
| Partition table | Must have two OTA app partitions (see [Partition table](#partition-table)) |
| Network | The sketch brings up IP connectivity; the library waits for it with `is_connected`, or checks once you call it |

---

## Installation

**Arduino IDE (Library Manager)**

Search for `SimpleOTAClient` in *Sketch → Include Library → Manage Libraries*.

**Manual**

Clone or download this repository and copy the folder into your Arduino
`libraries/` directory:

```
~/Documents/Arduino/libraries/SimpleOTAClient/
```

**PlatformIO**

Add to `platformio.ini`:

```ini
lib_deps =
    https://github.com/wassie-dev/simpleOTAClient-Arduino.git
```

---

## Quick start

> **Registration tokens need library 1.3.0 or newer.** The Library Manager may still install 1.2.0, and with 1.2.0 or older the server rejects a registration token. `SIMPLEOTA_API_VERSION_MINOR` in the installed `simpleota.h` must be 3 or higher. If it is lower or missing, update the library, or follow the [README of 1.2.0](https://github.com/wassie-dev/simpleOTAClient-Arduino/blob/v1.2.0/README.md#quick-start), which uses a project or device token.

### Managed mode

The library's own task checks on an interval, installs updates, and confirms each new image on its first successful check-in, or when its registration waits for your approval (see [Managed mode](#managed-mode-1)). The sketch's `loop()` is untouched.

```cpp
#include <WiFi.h>
#include <simpleota.h>

static bool wifiUp(void*) { return WiFi.status() == WL_CONNECTED; }

void setup() {
    Serial.begin(115200);
    WiFi.begin("your-ssid", "your-password");

    simpleota_config_t cfg = {};
    cfg.token = "soto_reg_xxxx";         // the project's registration token
    cfg.version_label = "1.0.0";         // shown on the dashboard
    cfg.is_connected = wifiUp;           // the task waits for an IP
    if (simpleota_init(&cfg) != ESP_OK || simpleota_start() != ESP_OK) {
        Serial.println("SimpleOTA did not start; see the log above");
    }
}

void loop() {
    // Your application; updates happen in the background.
}
```

Call `simpleota_init()` early in `setup()`: on the first boot of an update it starts the confirm timeout and the trial watchdog. Fill the config field by field from `{}`, as above, so it builds on every C++ version the cores use.

### Polling mode

The sketch runs the checks from its own loop, and confirms a new image itself once it has checked in:

```cpp
void loop() {
    if (WiFi.status() != WL_CONNECTED) connectWiFi();
    bool update = false;
    bool checkedIn = simpleota_check(&update) == ESP_OK;
    if (simpleota_is_trial_boot()) {     // the first boot of an update
        if (checkedIn) simpleota_confirm();
        delay(10UL * 1000UL);            // an hour would miss the confirm timeout
        return;
    }
    if (update) simpleota_apply();       // restarts on success
    delay(3600UL * 1000UL);
}
```

`examples/BasicOTA` is the complete sketch. In polling mode, an update that is never confirmed rolls back after the confirm timeout.

---

## Tokens

With library 1.3.0 or newer ([how to check](#quick-start)), put your project's **registration token** (`soto_reg_...`) in `cfg.token`. Create one on the project page in the dashboard. It is the same for every device, so one image serves the whole fleet, and it can only register a device.

On its first check a device registers, and the server answers with a **device token** of its own. The device stores that in NVS and uses it for every check-in and status report from then on. Never put a device token in new firmware.

| Situation | What happens to the stored device token |
| --- | --- |
| An OTA update, whatever token the new image carries, or none | Kept. An image with a different registration token registers again, outside a trial, and the server decides whether the device keeps its token or gets a new one |
| A rollback | Kept |
| A USB flash of an image with the same token, or with none | Kept |
| A USB flash of an image with a different token | Dropped, so a device moved to another project never uses its old token there |
| NVS erased, or the whole flash | Lost. With a registration token in the image, the device asks to register again, and waits for your permission on the dashboard if the project already has it. With a project or device token in the image, it goes back to that one |
| The server rejects the token (401), and the image carries a registration token | Kept. The device asks to register again when it checks in. How often is described below |
| The server rejects the token (401), and the image carries a project or device token, or none | Kept and still used. The device does not register, so its check-ins fail until the server accepts that token again. See the [guide](https://wiki.simpleota.com/guides/moving-to-registration-tokens/) for how to recover it |

A device that is not registered yet cannot check in: `simpleota_check()` returns `ESP_FAIL`, and the managed task tries again by itself. When the server answers without giving a token, the device waits at least a minute before a later check asks again, with no time limit. That minute does **not** apply when the server does not respond, or answers 408, 429 or 5xx: then every check asks again. The managed task spaces its checks out by itself. A polling sketch must space out its own calls to `simpleota_check()`.

Devices register under their `device_id`, the Wi-Fi MAC address by default. If you set your own, it must differ on every unit: read it from storage, as `examples/AdvancedOTA` does, and do not compile it in.

Compiled-in **project and device tokens** (`soto_proj_...`, `soto_dev_...`) from earlier releases keep working for check-ins. A compiled-in device token is also stored once the server confirms that it belongs to the device. While a device has a stored token, it uses that one instead of a compiled-in project or device token.

### Moving devices to a registration token

Devices in the field move with one ordinary OTA update:

1. Create the registration token on the dashboard.
2. Put it in `cfg.token` in place of the project or device token, and build with library 1.3.0 or newer. Library 1.2.0 and earlier cannot register: they send the registration token with check-ins, and the server rejects it.
3. Make sure the sketch confirms a new image only **after** a successful check-in. In managed mode the library confirms at the right time, unless you set `manual_confirm`. A polling sketch that calls `simpleota_confirm()` before `simpleota_check()`, as the 1.2.0 examples do, must change its loop as in [Polling mode](#polling-mode). With `manual_confirm`, make a check-in part of your health check, as in `examples/RollbackOTA`.
4. Upload the build, and deploy it to one device or a small percentage first.

Do not skip step 3. A sketch that confirms first keeps an image that cannot register. If the old token was only in the old image, no update can reach the device until it does register, and with a wrong or revoked registration token that takes a USB flash.

**A device that the project already has waits for you.** Releases up to 1.2.0 never stored a device token, and the new image no longer contains the old one. So a device that moves from one of them cannot show the server that it is that device, whether it used a project token or a device token. The same goes for a device on 1.3.0 or newer that still uses a project token. The server answers `approval_required`, and the device is marked **Waiting to register** in the **Devices** list. Check the request (see [Troubleshooting](#troubleshooting)), then select the device in the list and click **Allow registration**, or do that on the device's page. How long you have depends on how the sketch confirms:

- In managed mode without `manual_confirm`, the device keeps the new image while it waits, so you can allow it whenever the request appears. It gets no updates until it has registered. After you allow it, it can take up to about `check_interval_s` until it asks again.
- In polling mode, or with a check-in in your own health check, the device rolls back unless you allow it early enough for it to ask again and check in before the confirm timeout. It asks about once a minute. After a rollback it checks in with its old token again. A permission that came too late stays open, so the device can use it the next time it gets the new image.

Two kinds of device do not wait. One whose ID the project does not have yet registers as a new device while **Accept new boards** is on. One that already has a stored token, because it ran 1.3.0 or newer with a registration token or its own device token, checks in with the stored one. After the trial it registers by showing that token, and keeps it.

A device's old token works until the device checks in with its new one after the trial, so an update that rolls back does not lock it out. With step 3 done, an image that cannot register for another reason, such as a revoked registration token, rolls back in every mode, unless the device has a stored token to check in with. The [guide](https://wiki.simpleota.com/guides/moving-to-registration-tokens/) covers devices that share a token and devices whose token was revoked.

---

## Build numbers

SimpleOTA assigns its own **strictly monotonic build number** each time you upload a firmware artifact. The server uses this number (not your `APP_VERSION` string, not `__DATE__`) to decide whether a device needs an update.

**How the library manages it for you:**

| Situation | What happens |
| --- | --- |
| Factory-fresh device (empty NVS) | Library sends `current_build_number: 0` |
| After an update is installed | Library writes the build number from the check response into NVS (`simpleota` / `sota_build`, uint32) |
| With `disable_auto_reboot`, while the update waits for `simpleota_reboot_for_update()` | `sota_build` already holds the flashed build and checks send it, so the server does not offer that build again before the reboot |
| Every subsequent check | Library reads `sota_build` from NVS and sends it |
| Firmware installed another way (USB, ArduinoOTA, or the `Update` class) | The library sees the image changed without an update of its own and sends the build in [`image_build`](#when-to-set-image_build), or 0. With 0 the server offers the device its current release |

`simpleota_current_build()` returns this build once `simpleota_init()` has run, and 0 before.

**Do not write to the `simpleota`/`sota_build` NVS key from your own code.** Overwriting it with any value other than one the server gave you will break the server's comparison: the device will either never receive another update, or be offered a build it already has.

---

## API reference

The **[API reference](https://wassie-dev.github.io/simpleOTAClient-core/latest/)** documents every function, result, event and configuration field. It is generated from [`src/simpleota.h`](src/simpleota.h), which has the same comments. In short:

- Fill a [`simpleota_config_t`](https://wassie-dev.github.io/simpleOTAClient-core/latest/structsimpleota__config__t.html) from `{}` and call `simpleota_init()` early in `setup()`. Strings are copied. On Arduino, `chip_family` defaults to the chip the sketch is built for, and TLS is verified against the [default trust](#default-mode-secure) unless you set `cert_pem`.
- Managed mode: `simpleota_start()`, `simpleota_stop()`, `simpleota_check_now()`.
- Polling mode: `simpleota_check()`, then `simpleota_apply()`, from one task of yours, such as `loop()`.
- Trials: `simpleota_confirm()`, `simpleota_is_trial_boot()`.
- With `disable_auto_reboot`: `simpleota_reboot_for_update()`.
- Managed mode can put an offered update off: `can_update` (since API 1.1). See [Putting an update off](#putting-an-update-off).
- A registration token in `cfg.token` (since API 1.3). See [Tokens](#tokens).
- Strict signing: `SIMPLEOTA_SECURITY_STRICT` and `project_id` (since API 1.2). See [Strict signing](#strict-signing).
- Also `simpleota_set_server_url()`, `simpleota_current_build()`, `simpleota_last_offered_version()` and `simpleota_deinit()`.

`event_cb` runs on the task doing the work: keep it short, and call only `simpleota_reboot_for_update()` from it. The `reason` tokens that events and the dashboard show are listed under [Update lifecycle](#update-lifecycle) and [Rollback](#rollback).

---

## Build options

Build-time knobs, as `-D` flags (PlatformIO `build_flags`; in the Arduino IDE a `build_opt.h` next to the sketch). They have the same names and defaults as the ESP-IDF component's menuconfig options:

| Flag | Default | Description |
| --- | --- | --- |
| `CONFIG_SIMPLEOTA_HTTP_TIMEOUT_MS` | `15000` | Milliseconds before a request, or a download that receives nothing, is abandoned |
| `CONFIG_SIMPLEOTA_HTTP_TX_BUFFER` | `2048` | Must fit the request line of the long pre-signed download URLs |
| `CONFIG_SIMPLEOTA_DOWNLOAD_CHUNK` | `4096` | The download buffer in bytes, on the heap during an update |
| `CONFIG_SIMPLEOTA_TASK_STACK_SIZE` | `12288` | The managed task's stack, also used by the short-lived tasks that run `simpleota_check()` and `simpleota_apply()`, a rollback, and the reboot |
| `CONFIG_SIMPLEOTA_TASK_PRIORITY` | `5` | The managed task's priority |
| `SIMPLEOTA_DISABLE_TRIAL_WATCHDOG` | unset | Leave the chip watchdog out. Crashes and resets still roll back |
| `SIMPLEOTA_DISABLE_BOOTLOADER_ROLLBACK` | unset | Do not define `verifyRollbackLater()`; the library rolls back by itself, which misses an image that crashes before `simpleota_init()` on every boot |
| `SIMPLEOTA_DISABLE_SIGNED_UPDATES` | unset | Leave the Ed25519 verifier out, for a device that never takes a signed update. `simpleota_init()` then refuses signing keys, `SIMPLEOTA_SECURITY_SIGNED` and `SIMPLEOTA_SECURITY_STRICT`, and a signed offer is handled as on a device with no key pinned. Every source file of the library needs the flag |

The library's sources are C, so a flag must reach the C compiler: `build_flags` and `build_opt.h` both do.

**Retry policy:** registrations, check-ins and status posts retry once after a 2-second delay when no response arrives (not during a trial, which sends each once). A request that got an HTTP response is not sent again in place, except after a rejected device token: when the server answers a check-in with 401 for the stored token and the image carries a registration token, the device registers in the same check, unless it is still waiting out the minute described under [Tokens](#tokens). If it gets a new token, it checks in once more with it. So one check can send two registrations, for example when the image's registration token changed: the device registers before it checks in, gets a 503, checks in with its stored token, gets a 401, and registers again. The firmware download does not retry in place; a failure is reported and a later check tries again.

In managed mode, a check-in or registration that got no answer (or a 5xx, 408 or 429) and a download that broke are tried again after 30 seconds, 2 minutes and 10 minutes, then at `check_interval_s`. A check-in or registration answered with 429 or 503 and a `Retry-After` in seconds waits at least that long, a day at most, plus up to a tenth so a fleet does not come back at once; a trial keeps its quick checks. When an image with a changed registration token cannot register but the stored device token still works, the check-in succeeds, so the device tries to register again at the next regular check. A download the server refuses, one longer than the offer's `size`, a bad checksum or signature, and a flash failure wait for the next regular check. Every wait of a minute or more is spread by up to about a tenth either way, so devices that power up together do not check in together from then on. In polling mode the sketch schedules its own calls.

---

## Update lifecycle

Status events reported to the dashboard, in order:

```
download_started -> downloaded -> flashed -> validated -> reboot
    -> (next successful check-in) confirmed | rolled_back
```

Failures report `failed` with a reason token that the dashboard shows inline on the device row, and that `SIMPLEOTA_EVENT_UPDATE_FAILED` carries:

| Reason | Stage |
| --- | --- |
| `downgrade_refused` | The offered build is not above the running one (reported once per boot) |
| `insecure_url` | The download URL is not `https://` |
| `signature_invalid` | A signed offer failed Ed25519 verification, or a required signature is missing; with `project_id`, also a strict signature that is missing in strict signing or does not verify |
| `https_begin_failed` | The download connection could not be opened |
| `http_status_<N>` | The download returned HTTP N, or a fourth redirect |
| `redirect_not_https` | A download redirect led to a plain HTTP URL |
| `redirect_malformed` | A download redirect had no usable `Location` |
| `update_begin_failed` | The update slot could not be opened: no second OTA slot, or the image is larger than the slot |
| `image_mismatch` | The download's first bytes are not a firmware image for this chip; nothing was written |
| `update_write_failed` | A flash write failed during the download |
| `stream_error` | The connection broke during the download |
| `download_stalled` | The download stopped sending; reported one to two `CONFIG_SIMPLEOTA_HTTP_TIMEOUT_MS` after its last byte |
| `short_read` | The download was not the offer's `size` (without one, its Content-Length) |
| `checksum_mismatch` | The SHA-256 of the download did not match the offer |
| `update_end_failed` | The image failed ESP-IDF's image check, the boot slot could not be switched, or NVS failed on a device that has, or may have, a stored token |
| `state_save_failed` | The trial record could not be saved to NVS before the slot switch |

Once a boot has worked out what happened to a trial, its `confirmed` or `rolled_back` report goes to an outbox in NVS (two slots, oldest dropped first) and never holds up an update. Reports are kept until they are delivered, across reboots. Any HTTP response counts as delivered, whatever it says, except a 401 for the stored device token: that report stays queued and is sent again at later checks, until the server accepts the device's token. A report also waits while the device has no token to send it with. Without a response the report is sent again, first after 10 s (three times), then at the normal check interval.

### Putting an update off

In managed mode, `cfg.can_update` is asked when an update is offered, after `SIMPLEOTA_EVENT_UPDATE_AVAILABLE` and before the download. Return `false` to put the update off, for example on low battery or during work that must not be interrupted: nothing is downloaded, and the next check asks again. Call `simpleota_check_now()` to bring that check forward once the device is ready. It runs on the managed task and gets `cfg.user_ctx`: keep it quick, and don't call the client from it. Left `NULL`, every offer is taken. Polling mode does not call it; there the sketch decides by calling `simpleota_apply()` or not.

```cpp
static bool otaAllowed(void*) {
    return batteryMillivolts() > 3600 && !jobRunning();
}
// ...
cfg.can_update = otaAllowed;
```

---

## Security

> **Read this section before deploying to a production fleet.**

The integrity guarantee of this library rests on the SHA-256 `checksum` field from the `/check/` response. That field travels over the same TLS channel as the firmware `url`. **If that TLS channel is not verified, an on-path attacker can supply any `(url, checksum)` pair (including for a malicious firmware image), and the device will flash it without complaint.**

### Default mode: secure

Without `cert_pem`, the library verifies TLS against the ESP-IDF certificate bundle that Arduino-ESP32 2.0.4 and later link, the same default as the ESP-IDF component. Its public roots cover both the SimpleOTA API and the firmware download endpoint, and keep working if a host's certificate moves to another public CA in the bundle. Arduino-ESP32 2.0.0 to 2.0.3 do not link the bundle; there the library verifies against the bundled ISRG Root X1, ISRG Root X2 and GTS Root R4 certificates instead. No additional configuration is needed for production.

On Arduino-ESP32 3.0.4 and later, `setCACertBundle(bundle, size)` installs its bundle for the whole application, so it becomes this library's trust too: if you call it with a bundle that lacks the roots SimpleOTA's hosts chain to, set `cert_pem`. On any 3.x, `setCACertBundle(NULL)` detaches the bundle for the whole application, so do not call it while an update check may be running. On 2.x, `WiFiClientSecure` keeps its own bundle and does not affect this library.

### TLS is always verified

There is no way to turn verification off, and `base_url` must be `https://`.

To test against a local server, issue it a certificate from your own CA (for example with `mkcert`) for the hostname or IP the device connects to. For an IP, put it in the subjectAltName. Then set that CA as `cfg.cert_pem`.

### Other hardening built into the library

- Anti-rollback: an offer whose build number is not above the running build is refused (`downgrade_refused`), because an old image's signature still verifies and old builds can carry fixed bugs. To go back, release the old code under a new, higher build number. The running build is the one stored with the image SimpleOTA installed; an image flashed some other way, such as over serial, reports the build in `image_build`, or build 0, so a device reused for another project takes that project's builds.
- Download URLs that don't begin with `https://` are rejected before any connection is made.
- Tokens containing CR/LF or control characters are rejected to prevent HTTP header injection.
- No request is repeated in a loop. A registration, check-in or status post that got no HTTP response is sent once more after 2 seconds, and a rejected device token leads to at most one more registration and one more check-in in the same check (see the retry policy under [Build options](#build-options)). In managed mode, later retries back off and are spread across the fleet, which prevents fleet-scale retry storms. A polling sketch must space out its own checks.

### What the library cannot do for you

- **Tokens can be read from flash.** The registration token is a plain string in the firmware image, and the device token is in NVS, so anyone who can read the flash can read both. Never put a project token with API access in firmware. For a production fleet, consider [Flash Encryption](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/security/flash-encryption.html) (which, like Secure Boot, needs a build under ESP-IDF).
  - The **device token** acts as that one device only.
  - With the **registration token** someone can register new devices in your project, up to your plan's limit, and get the builds you deploy to those.
  - If they also know the ID of one of your devices, they can ask to register as that device. The default ID is the Wi-Fi MAC address, which is not a secret. They then wait until you click **Allow registration**, whatever token the device uses. While your permission is open, the first board to ask with that ID gets the token, so check a request before you allow it. The same goes for a newly registered device until its first check-in.
  - If the registration token leaks, revoke it on the dashboard. Devices that already registered keep working. Turning off **Accept new boards** only stops new devices.
- **Certificate expiry depends on the clock.** A device that has not set its time (for example over SNTP) cannot tell an expired certificate from a current one, and whether mbedTLS checks the dates at all is fixed when the Arduino core is built. Certificate revocation is never checked. The chain, the hostname and the trusted roots are always verified. The certificate bundle keeps each root's name and key only, so a root's own expiry and constraints are not checked.

### Signed firmware

The library verifies **Ed25519 firmware signatures on the device**, upgrading the integrity guarantee from "trust the TLS channel" to "trust only images approved by the holder of the project's private signing key". Even a fully compromised delivery path (server, storage, TLS) cannot make the device flash an unapproved image.

Setup ([full guide](https://wiki.simpleota.com/guides/signed-firmware/)):

```cpp
static const simpleota_signing_key_t kSigningKeys[] = {
    { "prod-2026",                       // the dashboard's key id, or nullptr
      "-----BEGIN PUBLIC KEY-----\n"
      "MCowBQYDK2VwAyEA...your project public key...\n"
      "-----END PUBLIC KEY-----\n" },
};

cfg.security_mode = SIMPLEOTA_SECURITY_SIGNED;
cfg.signing_keys = kSigningKeys;
cfg.num_signing_keys = 1;
```

`simpleota_init()` returns `ESP_ERR_INVALID_ARG` when a key does not parse. See `examples/SignedOTA`.

**Set both.** Keys only bind together with `SIMPLEOTA_SECURITY_SIGNED` or `SIMPLEOTA_SECURITY_STRICT`. With keys pinned and any other mode, an update the server marks unsigned is still installed on its checksum alone, and `simpleota_init()` logs a warning saying so.

The signature (delivered in the `/check/` response for signed artifacts) is verified incrementally over the exact downloaded bytes, in the same streaming pass as the SHA-256 checksum, **before** the new image is marked bootable. No extra RAM buffer, no second pass over flash.

A device is **enforcing** once it both reports signed mode
(`SIMPLEOTA_SECURITY_SIGNED` or `SIMPLEOTA_SECURITY_STRICT`) and has a key pinned. For an
enforcing device the decision is made from device state, not from what the
offer claims, so a compromised server or MITM cannot downgrade it by
stripping the signature fields:

| Offer | Enforcing? | Result |
| --- | --- | --- |
| Signed, valid signature | yes | Verified and flashed. |
| Signed, tampered signature | yes | Rejected before the image is bootable. `simpleota_apply()` returns `SIMPLEOTA_SIGNATURE_FAIL`; a `failed` event with reason `signature_invalid` is reported (shown on the dashboard device row). Device keeps its current firmware. |
| Signature missing, or offer arrives **without** signed fields | yes | Rejected before the download even starts (same `SIMPLEOTA_SIGNATURE_FAIL` / `signature_invalid`). This is the anti-downgrade guarantee. |
| Signed | no key pinned | Applied with checksum verification only, plus a logged warning on each such apply. Keeps fleet migration safe (below). |
| Not signed | not enforcing | Identical to previous releases. |

Strict signing adds its own check before these; see [Strict signing](#strict-signing).

#### How the server matches modes

The server treats `security_mode` as a compatibility dimension: an artifact is only offered to a device when the two values are **exactly equal, or either side is blank**. A device that leaves `security_mode` unset reports nothing and matches every artifact. The rule is symmetric:

| Device reports | `basic` artifact | `signed` artifact |
| --- | --- | --- |
| *(nothing)* | offered | offered |
| `basic` | offered | **not offered** |
| `signed` | **not offered** | offered |

A blocked device does not error: it receives a normal `no_compatible_build` response and silently stays on its current build.

#### Migrating a fleet from `basic` to `signed`

Keys are compiled into the firmware, and the device's reported mode is changed by the firmware it runs, never by the mode of the artifact that delivered it. So:

1. Ship one final **`basic`** upload whose code adds the key to `signing_keys` and sets `security_mode` to `SIMPLEOTA_SECURITY_SIGNED`. A `basic` artifact reaches devices reporting `basic` *and* devices that never reported a mode, so the whole fleet gets it regardless of history.
2. Devices running it report `security_mode: "signed"` and verify every subsequent update on-device.
3. From then on, **upload only signed artifacts**: per the matrix above, a `signed` device is never offered a `basic` artifact, so there is no quiet fallback to unsigned releases.

Do not upload the migration build itself as `signed`: devices explicitly reporting `basic` will never be offered it, and devices that would accept it cannot verify it yet anyway.

> **Watch for stragglers.** After migrating, check the project device list for devices still reporting `basic` (stuck on an old build): they missed the migration artifact and will receive nothing once you publish only signed uploads.

**Key rotation:** create the new key server-side, ship a firmware update pinning **both** keys in `signing_keys`, start signing with the new key, then revoke the old key server-side and drop it from the next firmware.

#### Strict signing

The image signature covers the firmware bytes only, and the server assigns the build number. So a server that was taken over could offer an old signed image under a higher build number, or another project's image when two projects share a key. Strict signing closes that: the SimpleOTA CLI makes a second signature with the same key once it knows the build number, over the project id, the key id, the build number and the image's SHA-256. The device writes the same text from its own `project_id` and the offer, and checks that signature before it downloads anything.

The two signed modes, with their labels:

| Label | `security_mode` | Reports | An update needs |
| --- | --- | --- | --- |
| Signed | `SIMPLEOTA_SECURITY_SIGNED` | `"security_mode":"signed"` | An image signature that verifies against a pinned key |
| Strict signing | `SIMPLEOTA_SECURITY_STRICT` | `"security_mode":"signed"` and `"require_manifest":true` | That, and a strict signature that verifies |

Basic (`SIMPLEOTA_SECURITY_BASIC`) checks the SHA-256 only. On the wire strict signing is signed mode plus `require_manifest`, so it matches `signed` artifacts as in the table below, and the server offers it only builds that carry a strict signature.

```cpp
cfg.security_mode = SIMPLEOTA_SECURITY_STRICT;
cfg.signing_keys = kSigningKeys;
cfg.num_signing_keys = 1;
cfg.project_id = "your-project-uuid";   // init fails until this is your project's UUID
```

- `project_id` is the project's UUID, lowercase with hyphens, as the CLI's key snippet prints it, not the project's slug. It is not a secret. `simpleota_init()` returns `ESP_ERR_INVALID_ARG` for a non-empty value in any other form, and for strict signing without a `project_id` or without a key.
- In strict signing, an offer with no strict signature, or one that does not verify (made for another project, another build number, another image or another key id), is refused before the download: `simpleota_apply()` returns `SIMPLEOTA_SIGNATURE_FAIL` and the server gets `failed` with `signature_invalid`. The image signature is still checked during the download, as in signed mode.
- **Rehearsing:** with `project_id` and a key pinned, a device in any mode checks a strict signature when the offer carries one, and refuses a wrong one. A fleet on signed mode can prove its strict signatures this way before it moves to strict signing. This is not the protection: outside strict signing a server can leave the strict signature out, and the update is taken on its image signature as before. Without `project_id`, strict signatures are not looked at.
- Only builds the CLI has made strict-ready carry a strict signature. Move a fleet to strict signing once its builds do, with one last signed build whose code sets `SIMPLEOTA_SECURITY_STRICT` and `project_id`.

The strict signature is checked with a second verifier, on the heap for a moment (about 700 bytes) and freed before the download starts. See `examples/StrictOTA`.

#### Scope: this is not Secure Boot

Verification runs inside the application, so the trust anchor is the firmware the device is already running. That protects the **OTA delivery path** (compromised account, leaked upload token, tampered storage, MITM); it does **not** protect the device itself. An attacker with physical access can still reflash arbitrary firmware over UART/USB via the ESP32's ROM download mode, and firmware that is already compromised will not verify itself. The hardware answer to those threats is [ESP32 Secure Boot](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/security/secure-boot-v2.html) (plus Flash Encryption), which is complementary: SimpleOTA signing protects the supply chain to the device, Secure Boot protects the device itself. Note that stock Arduino-ESP32 cores ship precompiled bootloaders built **without** Secure Boot, so enabling it requires building under ESP-IDF; on the Arduino path, OTA-level signing is the strongest firmware-integrity protection available.

Ed25519 verification uses a vendored, unmodified copy of [Monocypher](https://monocypher.org) 3.1.3 (dual-licensed CC0-1.0 / BSD-2-Clause; see `src/sota_core/LICENSE-vendor.md`).

---

## Rollback

Every new image runs as a trial. Before the library switches the boot slot to it, it saves a trial record: the outgoing image's partition and identity (build number, hash, version label). A power cut at any point therefore leaves either the old image running or the new image on trial, never the new image unsupervised. The trial ends when the image is confirmed. If it is not confirmed within `confirm_timeout_s` (default 300 s), the library returns to the previous image and reboots into it.

The stock Arduino-ESP32 bootloader can switch back to the previous firmware by itself, but the core normally accepts every new image before `setup()` runs. The library tells the core to leave a SimpleOTA trial on probation (it defines `verifyRollbackLater()`), and only a SimpleOTA trial: an image written by ArduinoOTA or another updater is accepted as usual. So a crash or a reset at any point before the confirm, including in a global constructor or early in `setup()`, makes the bootloader return to the previous firmware on the next boot. The `rolled_back` report then carries the reset that ended the trial: `panic`, `int_wdt`, `task_wdt`, `watchdog`, `brownout`, `power_on`, `deep_sleep` or `reset`. Deep sleep also ends a trial: an image that wakes from deep sleep before it is confirmed goes back to the previous firmware, with the reason `deep_sleep`, so confirm before sleeping. `simpleota_confirm()` tells the bootloader the image is good first; if that fails, it returns `ESP_FAIL` and the trial carries on.

A sketch cannot define its own `verifyRollbackLater()` alongside the library. Build with `-DSIMPLEOTA_DISABLE_BOOTLOADER_ROLLBACK` to leave the core's behaviour alone. The library then rolls back itself, as the bootloader would: on the confirm timeout, and on any reset before the confirm (a crash, a watchdog, a brownout, a power loss, `ESP.restart()` or deep sleep), so confirm before restarting on purpose. It misses an image that crashes before `simpleota_init()` on every boot. See [Limitations](#limitations).

A hang that also stops the FreeRTOS confirm timer is caught by the chip's own watchdog (the RTC or LP watchdog, which runs on the slow clock). It starts in `verifyRollbackLater()` before `setup()` for the default confirm time of 300 s, restarts with `confirm_timeout_s` in `simpleota_init()`, and stops on the confirm. It waits for the confirm time plus a margin: the larger of 10 percent and the time one request can take at `CONFIG_SIMPLEOTA_HTTP_TIMEOUT_MS` (70 s at the default), and never less than 60 s. When it fires, the chip resets, the previous firmware comes back, and the report says `watchdog`. So call `simpleota_init()` early and confirm within the confirm time. At the usual internal slow clock the watchdog can wait at most about 8 hours (about 13 hours on the S2); a longer confirm time logs a warning and the watchdog fires at its limit. On core 3.x it stops before deep sleep, so the wake reports `deep_sleep`; on core 2.x a sleep longer than the rest of the confirm time ends in a watchdog reset instead. Either way the trial rolls back, so confirm before sleeping. Build with `-DSIMPLEOTA_DISABLE_TRIAL_WATCHDOG` to leave it out.

While a trial is running, no further update is downloaded: the other slot holds the previous image the trial may still return to.

### Polling mode

You must call `simpleota_confirm()` yourself, *after* the sketch has proven it can do real work. Check in first: a successful check proves connectivity, TLS and the device's token, so an image that can no longer reach SimpleOTA rolls back instead of staying on a device that cannot be updated. A device that waits for your approval to register has not checked in, so it rolls back too unless you allow it early enough for it to ask again and check in before the confirm timeout. It asks about once a minute.

While `simpleota_is_trial_boot()` is true, check again every few seconds, as in the [quick start](#polling-mode) and `examples/BasicOTA`. A sketch that waits an hour after one failed check misses the confirm timeout, and a healthy update rolls back. The `confirmed` report goes out with the first check after the confirm, so keep that one quick too.

If you never call it, every update rolls back.

### Managed mode

The managed task confirms the trial on its first successful check-in, which proves boot, connectivity, TLS, token auth and server reachability. No sketch code is needed.

A registration answered with `approval_required` confirms the trial too, because the image reached the server with a valid registration token. The device stays on the new image and keeps asking to register. Until you click **Allow registration** it cannot check in, so it gets no updates, and its `confirmed` report is sent once it has a token. After you allow it, it can take up to about `check_interval_s` until it asks again. No other answer without a token confirms a trial.

To confirm after your own health check instead:

```cpp
cfg.manual_confirm = true;
cfg.confirm_timeout_s = 120;   // give the sketch 120 s to confirm
// ...
if (simpleota_is_trial_boot() && applicationHealthy()) {
    simpleota_confirm();
}
```

Include a successful check-in in your health check: without one, an image that cannot register or check in is kept, and no update can reach it. With `manual_confirm`, `approval_required` does not confirm the trial. See `examples/RollbackOTA` for the full pattern.

### Cellular and other high-latency transports

The default 300 s timeout assumes Wi-Fi. For cellular or other transports where attaching, registering, and reaching the API can routinely take several minutes, raise `confirm_timeout_s` accordingly.

### Server interaction

After a rollback the previous image's identity (build number, hash, version label) is restored in NVS, and a `rolled_back` report with the failed deployment's `deployment_id` and `build_number` is queued. Its reason is `confirm_timeout` when the confirm timer ran out, otherwise the reset that ended the trial (see above). On a successful trial, a `confirmed` report is queued. Both go through the outbox described in [Update lifecycle](#update-lifecycle).

### Testing rollback

Before relying on rollback in the field, try each way a trial can fail on one device of every board you ship. Deploy a known-good build first, then try each of these from it and watch the serial log and the dashboard:

| Test | Expected result |
| --- | --- |
| Confirms as usual | Stays on the new build; `confirmed` |
| Never confirms (managed mode with `manual_confirm`) | Back on the known-good build after the confirm time; `rolled_back` with `confirm_timeout` |
| Calls `abort()` early in `setup()` | Back on the known-good build after one reset; `rolled_back` with `panic` |
| Hangs in `setup()` (`for (;;) {}`) | Back on the known-good build; `rolled_back` with `confirm_timeout`, or with the watchdog reset that caught the hang |
| Calls `disableCore0WDT()`, then starts a task at the highest priority on each core that spins forever, so the confirm timer cannot run either | Back on the known-good build after the confirm time plus the watchdog margin; `rolled_back` with `watchdog` |
| Loses power before the confirm | Back on the known-good build; `rolled_back` with `power_on` |
| Loses power during the download | Stays on the known-good build and downloads the update again on a later check |

Keep the confirm time short while testing, for example `cfg.confirm_timeout_s = 60`, and turn on [logging](#logging) to see each boot classified. Run the table once on a device that still has 0.6.0, so the first update into this release, and a rollback to 0.6.0, are covered too. If your devices use deep sleep, also deep-sleep a test build before it confirms: it should wake on the known-good build, with `rolled_back` and `deep_sleep`.

---

## Anti-rollback

An offer whose build number is not above the running build is refused (`downgrade_refused`, `SIMPLEOTA_DOWNGRADE`), because an old image's signature still verifies and old builds can carry fixed bugs. To go back, release the old code under a new, higher build number.

The running build is the one stored with the image SimpleOTA installed. An image flashed some other way, such as over USB, reports build 0, so the server offers it the current release and a device reused for another project takes that project's builds.

### When to set `image_build`

Most projects never need it. Leave it at 0 while you develop and test, and whenever devices only get firmware from SimpleOTA.

It is for one situation: you flash a **release** image over USB, such as at the factory or when re-flashing a unit in the field, and the same file is also a SimpleOTA upload. Without it the device reports build 0, so on its first check-in the server sends it the current release again, or an older one if that is what its deployment targets. With it, the device reports the build it actually runs and is left alone.

To use it:

1. Look up the project's last build number on the dashboard, say 41. SimpleOTA numbers each upload one above the last, so the next upload will be 42.
2. Set `cfg.image_build = 42` and build.
3. Upload that exact `.bin` to SimpleOTA, and check that it got build 42.
4. Flash the same `.bin` over USB.

If the number is wrong, the device reports a build it does not run. Set too high, it is not offered any build up to that number, so set it back to 0 in the next upload whenever you are not sure.

---

## Logging

The library logs through ESP-IDF's log, with the tag `simpleota`, on the same serial port as `Serial`. Warnings and errors, such as a rejected token, always show. For every step, after `simpleota_init()`:

```cpp
esp_log_level_set("simpleota", ESP_LOG_DEBUG);   // or ESP_LOG_INFO for one line per check
```

`#include <esp_log.h>` for it. Each check logs `check: no update (up_to_date)`, `check: offer build=N ...` or `check: failed (HTTP N)` at info level.

---

## Partition table

A scheme works for SimpleOTA when its CSV defines both `ota_0` and `ota_1` (see `tools/partitions/` in [Arduino-ESP32 3.3.12](https://github.com/espressif/arduino-esp32/tree/3.3.12/tools/partitions)). Choose the Partition Scheme entry in the Tools menu, or set `board_build.partitions`. On 4 MB boards, common choices include *Default 4MB with spiffs (1.2MB APP/1.5MB SPIFFS)* (`default.csv`, 1280 KB per slot), *Default 4MB with ffat (1.2MB APP/1.5MB FATFS)* (`default_ffat.csv`, 1280 KB), and *Minimal SPIFFS (1.9MB APP with OTA/128KB SPIFFS)* (`min_spiffs.csv`, 1920 KB; some boards label this *Minimal SPIFFS (Large APPS with OTA)*). *Huge APP*, *Minimal (1.3MB APP/700KB SPIFFS)* and the plain *No OTA* entries have one app slot, so `simpleota_apply()` reports `update_begin_failed`.

### Changing the scheme

A normal Arduino IDE or arduino-cli USB sketch upload uses esptool to write the bootloader, `partitions.bin` at `0x8000`, `boot_app0.bin` at `0xe000`, and the app, so the selected partition scheme is applied. Network OTA, including a SimpleOTA update, writes only the app image, so the scheme cannot be changed over the air. If you are moving off a single-slot scheme, enable *Erase All Flash Before Sketch Upload* for that USB flash (PlatformIO: `pio run -t erase` first) so NVS and stored build numbers reset cleanly. That also erases the device's token, so it must register again (see [Tokens](#tokens)). Boards already on a two-slot layout do not need a full erase just to upload a new sketch.

For mixed schemes in one fleet, set [`partition_profile`](https://wassie-dev.github.io/simpleOTAClient-core/latest/structsimpleota__config__t.html) to matching artifact profiles. A blank `partition_profile` on the artifact or on the device matches any value for that field only; `chip_family`, `board_id`, `framework` and `hardware_revision` still filter offers.

---

## Footprint

The default TLS trust links Arduino-ESP32's certificate bundle. BasicOTA for the ESP32 is 63,792 bytes larger than with 1.0.0 on Arduino-ESP32 2.0.17, and 68,820 bytes larger on 3.3.0, about the size of the bundle. 1.2.0 adds about 1.5 KB to BasicOTA over 1.0.1 (1,500 bytes on the ESP32, 1,626 on the ESP32-C6, Arduino-ESP32 3.3.0). 1.3.0 adds another 4,380 bytes (ESP32, Arduino-ESP32 3.3.12). Building with `-DSIMPLEOTA_DISABLE_SIGNED_UPDATES` leaves the Ed25519 verifier out: BasicOTA for the ESP32 is 14,552 bytes smaller. The library uses `esp_http_client`, not `HTTPClient`, so a sketch that also uses `HTTPClient` links both HTTP stacks, about 23 KB more than it would with one. mbedTLS is shared.

---

## Limitations

| Limitation | Detail |
| --- | --- |
| Hangs before `verifyRollbackLater()` | A hang in a global constructor happens before the chip watchdog starts, so nothing resets it. A crash there still rolls back. |
| One client per device | The trial record and the boot slot belong to the device. A second `simpleota_init()` returns `ESP_ERR_INVALID_STATE`. |
| No automatic `reboot` event with `disable_auto_reboot` | The library only reports `reboot` on the reboot it controls. Call `simpleota_reboot_for_update()`, which reports it and then restarts, instead of `ESP.restart()`; see AdvancedOTA. |
| The sketch owns connectivity | The library works over any network interface and does not manage Wi-Fi, Ethernet, PPP, or reconnects. Give it `is_connected`, or check only once there is an IP. |
| Default CA | The certificate bundle is the one in the Arduino-ESP32 core you build with, so its roots are only as current as that core. On 2.0.0 to 2.0.3 the default is ISRG Root X1 and X2 and GTS Root R4 only. If the platform moves to a host under a root your default does not hold, set `cert_pem`, or update the core or the library. |

---

## Troubleshooting

| Symptom | Likely cause |
| --- | --- |
| `simpleota_check()` returns `ESP_FAIL` | No response, an error status, or the device is not registered yet: no network, a bad token, or the server is down. Raise the [log level](#logging) and look for the `check:` line. |
| The log says `not registered (approval_required)`, and checks fail with HTTP 401 or 200 | The registration token works, so do not replace it. The project already has a device with this ID, and this one did not show that device's current token, so it waits for you. That is expected when its NVS was erased, when it was flashed over USB with another token, when you revoked its token, or when it [moved over the air](#moving-devices-to-a-registration-token) from 1.2.0 or older, or from 1.3.0 or newer with a project token. Click **Allow registration** in the **Devices** list or on the device's page only if you erased or reflashed this device, or checked on the device itself that it runs a build with a registration token. Otherwise the request may come from another board that uses its ID, so leave the request. That board cannot register until you allow it. |
| The log says `not registered (...)` with another status | The registration token works, so do not replace it. `registration_closed`: the device is new, and **Accept new boards** is off. `over_limit`: the device is new, and your plan has no room for it. `device_inactive`: the device is deactivated on the dashboard. `device_id_required`: `cfg.device_id` is blank or longer than 64 characters. The device asks again by itself at a later check. |
| The log says `registration failed (HTTP 401)` | The server does not know the registration token, or it was revoked. Check `cfg.token`, or create a new registration token. |
| The log says `registration failed` with another number | This says nothing about the registration token. `-1`: usually no response, so check the network and TLS trust. `404`: the server at `cfg.base_url` has no registration endpoint. `408`, `429` or `5xx`: the server is busy or down, and the device tries again. |
| Checks fail with HTTP 401, and the log has none of the lines above | The library is 1.2.0 or older and `cfg.token` is a registration token ([how to check](#quick-start)), or the server rejected a project or device token, compiled in or stored. After a refused registration the device waits at least a minute before it asks again, and checks in between log only the 401, so watch the log for longer than that before you decide. |
| `simpleota_check()` returns `ESP_OK` but never offers an update | No active deployment targets this device, or the build it reports is already the latest. The `check:` line shows the server's status. |
| `update_begin_failed` | Partition table has no second OTA slot, or the OTA slot is too small for the firmware being applied. |
| `SIMPLEOTA_CHECKSUM_FAIL` | The firmware object was replaced or corrupted on the server between the check and the download. |
| Device is offered the same build repeatedly | The `simpleota`/`sota_build` NVS key was cleared or overwritten. See [Build numbers](#build-numbers). |
| A sketch flashed over USB is replaced by the server's release | Expected: the device reports build 0 for an image SimpleOTA did not install. Only if you flash release images over USB, see [When to set `image_build`](#when-to-set-image_build). |
| `simpleota_apply()` returns `SIMPLEOTA_DOWNGRADE` | The server offered a build that is not above the one the device runs. To go back, upload the old code again as a new build. |
| Download stalls or times out | Weak Wi-Fi signal, or `CONFIG_SIMPLEOTA_HTTP_TIMEOUT_MS` is too short for the link. Increase the timeout or improve signal quality. |
| `simpleota_init()` returns `ESP_ERR_INVALID_ARG` | A missing token on a device that has none stored, a token with control characters, a `base_url` that is not `https://`, a signing key that does not parse or whose key id is over 64 characters, `SIMPLEOTA_SECURITY_SIGNED` or `SIMPLEOTA_SECURITY_STRICT` without a signing key, `SIMPLEOTA_SECURITY_STRICT` without a `project_id`, a `project_id` that is not a lowercase hyphenated UUID, or a signing key or signed mode in a build with `SIMPLEOTA_DISABLE_SIGNED_UPDATES`. The log says which. |
| Strict signing refuses every update with `signature_invalid` | The build has no strict signature (the CLI makes one), or `project_id` is not this project's UUID. The log says whether the offer had no strict signature or it did not verify. |

---

## Arduino and ESP-IDF

The [ESP-IDF component](https://github.com/wassie-dev/simpleOTAClient-ESP-IDF) is this same client: the same `simpleota.h`, built from the same sources, so code that uses SimpleOTA works unchanged in an ESP-IDF app. Because Arduino-ESP32 has no Kconfig, the build-time knobs are `-D` flags here and menuconfig options there, with the same names and defaults. Without `cert_pem`, both verify TLS against ESP-IDF's certificate bundle, except on Arduino-ESP32 2.0.0 to 2.0.3, which do not link it: there this library uses ISRG Root X1 and X2 and GTS Root R4.

---

## Upgrading from 0.x

Devices update from 0.6.0 and earlier over the air, also in the middle of a trial: the NVS layout is unchanged, and a trial that fails returns to the old release. 1.0.0 adds one NVS key, `sota_image`, which older releases ignore.

The sketch changes: 1.0.0 replaces the `SimpleOTAClient` class with the C API that the ESP-IDF component has. `#include <simpleota.h>` instead of `<SimpleOTAClient.h>`, fill a `simpleota_config_t`, and call `simpleota_init()` early in `setup()`.

| 0.x | 1.0.0 |
| --- | --- |
| `SimpleOTAClient ota(token, chipFamily, deviceId, boardId, hardwareRevision)` | `cfg.token`, `cfg.chip_family`, `cfg.device_id`, `cfg.board_id`, `cfg.hardware_revision`, then `simpleota_init(&cfg)` |
| `ota.begin(interval, onResult)` / `begin(interval, isConnected, initialDelayMs)` | `cfg.check_interval_s`, `cfg.is_connected`, `cfg.initial_delay_ms`, then `simpleota_start()`; outcomes through `cfg.event_cb` |
| `ota.end()`, `ota.checkNow()` | `simpleota_stop()`, `simpleota_check_now()` |
| `ota.check()` returning `bool` | `simpleota_check(&update)`, returning `ESP_OK` when the server answered, with `update` set when it offers one |
| `ota.apply()` returning `OTAResult` | `simpleota_apply()` returning `simpleota_result_t` (`OTA_SUCCESS` is `SIMPLEOTA_OK`, `OTA_*` is `SIMPLEOTA_*`) |
| `ota.onEvent(cb)` | `cfg.event_cb`, with `simpleota_event_t` (`SIMPLEOTA_EVENT_*`) |
| `ota.confirm()` / `confirmRunning()` | `simpleota_confirm()`, `ESP_OK` or `ESP_FAIL` |
| `ota.isTrialBoot()` / `isTrialInstall()` | `simpleota_is_trial_boot()` |
| `ota.setManagedAutoConfirm(false)` | `cfg.manual_confirm = true` |
| `ota.setConfirmTimeout(s)`, `SIMPLEOTA_CONFIRM_TIMEOUT_S` | `cfg.confirm_timeout_s` |
| `ota.setAutoReboot(false)`, `ota.rebootForUpdate()` | `cfg.disable_auto_reboot = true`, `simpleota_reboot_for_update()` |
| `ota.setServerUrl(url)` | `cfg.base_url`, or `simpleota_set_server_url(url)` |
| `ota.setCACert(pem)` | `cfg.cert_pem` |
| `ota.setSigningPublicKey(pem)`, `addSigningPublicKey(id, pem)` | `cfg.signing_keys`, `cfg.num_signing_keys` |
| `setPartitionProfile`, `setNvsSchemaVersion`, `setLabels`, `setSecurityMode`, `setChannel`, `setVersionLabel`, `setImageBuild` | `cfg.partition_profile`, `cfg.nvs_schema_version`, `cfg.labels_json`, `cfg.security_mode`, `cfg.channel`, `cfg.version_label`, `cfg.image_build` |
| `SECURITY_MODE_BASIC`, `SECURITY_MODE_SIGNED`, `CHIP_*` constants | `SIMPLEOTA_SECURITY_BASIC`, `SIMPLEOTA_SECURITY_SIGNED`; `chip_family` defaults to the chip the sketch is built for |
| `SECURITY_MODE_TOKEN` | Gone: the platform never used it, and a device reporting it matched neither basic nor signed builds |
| `currentBuild()`, `lastOfferedVersion()` | `simpleota_current_build()`, `simpleota_last_offered_version()` |
| `SimpleOTAClient::setDebug(true)`, `SIMPLEOTA_DEBUG` | `esp_log_level_set("simpleota", ESP_LOG_DEBUG)` |
| `SIMPLEOTA_HTTP_TIMEOUT_MS` / `SIMPLEOTA_TIMEOUT_MS` | `-DCONFIG_SIMPLEOTA_HTTP_TIMEOUT_MS` |
| `report()`, `setRollbackEnabled()` | Gone: the library posts every status event itself, and every update runs as a trial |

What behaves differently:

- TLS is always verified. For a local server, set `cfg.cert_pem` to your own CA.
- `SIMPLEOTA_SECURITY_SIGNED` needs a signing key: without one, `simpleota_init()` fails, because the device would be offered signed builds it cannot verify.
- An offer whose build is not above the running one is refused (`SIMPLEOTA_DOWNGRADE`). See [Anti-rollback](#anti-rollback).
- A sketch flashed over USB reports build 0, so the server offers it the current release. If you flash release images over USB, see [When to set `image_build`](#when-to-set-image_build).
- `simpleota_check()` and `simpleota_apply()` don't run while the managed task runs.
- Going back to 0.6.0 or earlier over USB works, but those releases do not know `sota_image`, so they keep reporting the build 1.0.0 stored, the last one SimpleOTA installed, and are offered nothing until a higher build ships. Erase NVS when you flash one, or release the build you want as a new, higher one.

The [CHANGELOG](CHANGELOG.md) lists every change.

---

## License

MIT License. See [LICENSE](LICENSE) for the full text.
