# Upstream and third-party notices

## Project ancestry

This project derives from [nishad2m8/WS-1.85C](https://github.com/nishad2m8/WS-1.85C), imported at commit [`d150b05`](https://github.com/nishad2m8/WS-1.85C/commit/d150b05). The upstream Git history is retained by publishing this repository as a fork.

The original Music & Internet Radio Player, Waveshare board definitions/drivers and generated UI form the basis of this firmware. Changes maintained by kilohertz021 include the custom five-screen interface, FM-DX and OpenWebRX clients, server selection, weather integration, two Wi-Fi profiles, OTA updates, display idle/wake logic and shared external-audio paths.

The imported upstream commit does not declare a repository-wide licence. No new blanket licence is asserted for the upstream material in this fork. Existing file-level copyright and licence notices are preserved.

## Vendored libraries

| Component | Source | Licence/notice |
| --- | --- | --- |
| LVGL 8.3.10 | [lvgl/lvgl](https://github.com/lvgl/lvgl) | MIT; [`lib/lvgl/LICENCE.txt`](lib/lvgl/LICENCE.txt) |
| C++ port of OpenWebRX browser IMA ADPCM decoder/framing | [OpenWebRX+ AudioEngine.js](https://github.com/luarvique/openwebrx/blob/master/htdocs/lib/AudioEngine.js) | AGPL-3.0; [`LICENSES/AGPL-3.0-only.txt`](LICENSES/AGPL-3.0-only.txt), notice in `src/OwrxAdpcm.h` |
| ESP32-audioI2S 2.0.0, modified | [schreibfaul1/ESP32-audioI2S](https://github.com/schreibfaul1/ESP32-audioI2S) | GPL-3.0; [`lib/ESP32-audioI2S-master/LICENSE`](lib/ESP32-audioI2S-master/LICENSE), plus notices in its decoder sources |
| Waveshare board/audio/display/touch drivers and UI assets | Imported through WS-1.85C | Original source notices retained in `lib/`, `boards/` and `src/` |

Large unused library examples, demos, original font binaries and media were omitted from the publication copy. Runtime sources, local configuration, licence texts and source notices were retained. The local ESP32-audioI2S changes implement external MP3/PCM feeds, bounded PCM buffering and a low-sample-rate filter correction. The modified audio library's GPL licence and the decoder port's AGPL licence remain applicable to those components.

## Protocols and services

- [OpenWebRX+](https://github.com/luarvique/openwebrx): receiver protocol and IMA ADPCM framing reference. A captured short stream and its browser-decoder result are used by the codec regression check.
- [FM-DX Webserver](https://github.com/NoobishSVK/fm-dx-webserver) and [public receiver directory](https://servers.fmdx.org/).
- [Open-Meteo](https://open-meteo.com/): weather data.
- [rx-tx.info](https://rx-tx.info/map-sdr-points): initial Serbian receiver discovery.

Protocol interoperability does not transfer ownership of these projects or their service names. Receiver listings are configuration data; each receiver is run by its own operator.
