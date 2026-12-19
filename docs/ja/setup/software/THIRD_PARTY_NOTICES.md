# Third-Party Notices

This repository contains project-specific code and build configuration, plus
third-party components that are vendored, downloaded at build time, or installed
as runtime dependencies. Third-party components remain under their own licenses.

## Components

| Component | License | How used | Upstream / source |
|---|---|---|---|
| Original ASV2026 project code | Apache-2.0 | This repository | `LICENSE` |
| NASA Core Flight System (cFS) | Apache-2.0 | Cloned at build time by `build/cfs/Dockerfile` | https://github.com/nasa/cFS |
| NASA CryptoLib | NASA Open Source Agreement 1.3 | Vendored in `build/cfs/CryptoLib/`; locally modified | https://github.com/nasa/CryptoLib |
| cFS mission apps (`rot_if`, `cam_if`, `cam_img`) | Apache-2.0 | Project-specific cFS applications | `build/cfs/*/LICENSE` |
| Yamcs | AGPL-3.0 | Maven dependency and runtime image | https://github.com/yamcs/yamcs |
| GNU Radio | GPL-3.0 | SDR runtime dependency | https://github.com/gnuradio/gnuradio |
| gr-satellites | GPL-3.0-or-later | Built into the SDR image | https://github.com/daniestevez/gr-satellites |
| SoapyPlutoSDR | LGPL-2.1 | Built into the SDR image | https://github.com/pothosware/SoapyPlutoSDR |
| hostapd | BSD-2-Clause | Built into the AP image | https://w1.fi/hostapd/ |
| dnsmasq | GPL-2.0 | Built into the AP image | https://thekelleys.org.uk/dnsmasq/doc.html |
| Arduino ESP32 core | LGPL-2.1 | Firmware build dependency | https://github.com/espressif/arduino-esp32 |
| ESP-IDF | Apache-2.0 | Firmware build dependency | https://github.com/espressif/esp-idf |
| Adafruit PWM Servo Driver Library | MIT | Firmware build dependency | https://github.com/adafruit/Adafruit-PWM-Servo-Driver-Library |
| Seeed Grove BMI088 Library | MIT | Firmware build dependency | https://github.com/Seeed-Studio/Grove_6Axis_Accelerometer_And_Gyroscope_BMI088 |
| `camera_pins.h` | LGPL-2.1 | Extracted from the arduino-esp32 CameraWebServer example | https://github.com/espressif/arduino-esp32/blob/master/libraries/ESP32/examples/Camera/CameraWebServer/camera_pins.h |

Base images and operating-system packages retain their own licenses. This list
is not exhaustive for packages pulled by the Dockerfiles.

## Pinned versions and modifications

- cFS: `d74cc5e`
- CryptoLib: upstream `cadbd689bd8c6a1e754781c7b077ec3a8b8984ad` plus local
  aad-leak fix `b2ac7aa`; see `build/cfs/CryptoLib_SOURCES.md` and
  `build/cfs/cryptolib_aad_leak_fix.patch`
- Yamcs: `5.12.6`
- gr-satellites: `v5.9.0`
- SoapyPlutoSDR: `fa4b7b00742b23bab9bdd4a12fb8bd3e50dff428`

The project-specific cFS applications, Yamcs configuration, Dockerfiles, scripts,
and documentation are maintained in this repository. Upstream Yamcs, GNU Radio,
gr-satellites, SoapyPlutoSDR, hostapd, and dnsmasq sources are not modified here.

## Source availability

The corresponding source for build-time and runtime dependencies is available at
the upstream URLs above. This repository includes the Dockerfiles and build
scripts needed to reproduce the project-specific images.

For components licensed under GPL, LGPL, AGPL, or the NASA Open Source Agreement,
the applicable license text is included in `LICENSES/`. Component-specific
copyright notices remain in their original source distributions.
