# Waveshare Radio

A pocket internet radio and remote SDR receiver for the **Waveshare ESP32-S3-Touch-LCD-1.85C**, with a round 360 × 360 touchscreen.

Built and tested on **hardware V1: PCM5101 audio, 16 MB flash and 8 MB PSRAM**. Based on [nishad2m8/WS-1.85C](https://github.com/nishad2m8/WS-1.85C), with a custom interface and native FM-DX/OpenWebRX clients.

[Русская инструкция](README.ru.md) · [Upstream and third-party notices](THIRD_PARTY_NOTICES.md)

| Player | OpenWebRX SDR | Weather |
| :---: | :---: | :---: |
| <img src="docs/images/player.png" height="240" alt="Internet-radio player on the round Waveshare display"> | <img src="docs/images/sdr.png" height="240" alt="OpenWebRX receiver connected to YU7OR / YT7ZT in Kula"> | <img src="docs/images/weather.png" height="240" alt="Novi Sad weather with temperature, humidity and wind"> |

Photos of the tested V1 device.

## What it does

Swipe horizontally between five persistent screens:

| Screen | Features |
| --- | --- |
| Player | Internet radio, station roller, microSD MP3 playback, clock, battery, volume and brightness |
| FM-DX | Remote FM-DX Webserver audio, station information, signal/stereo status, public server catalogue |
| SDR | OpenWebRX+ audio, country → server selection, receiver profiles, AM/NFM/WFM/USB/LSB, tuning step |
| Weather | Novi Sad weather through Open-Meteo: temperature, humidity, wind speed and direction |
| Network | HOME/PHONE Wi-Fi profiles and local Wi-Fi firmware updates |

- Turn a finger around the **screen rim** to tune FM-DX or SDR. The frequency appears in the centre; the normal view returns one second after release.
- Changing screens keeps the current receiver playing. Starting another audio source transfers the shared audio output to it.
- The SDR remembers the last server and a separate last selected profile for each server.
- After 45 seconds without touch, the backlight fades out over two seconds. Audio continues; the first touch wakes the screen without operating hidden controls.
- Startup volume is **4/21 steps (19% on screen, approximately 20%)**. Playback starts paused.
- SDR rim sensitivity is set to 85% of the initial implementation. FM-DX retains its own tuning sensitivity.

## Included OpenWebRX servers

The initial country list contains **Serbia**. The catalogue is in [`src/OwrxServers.h`](src/OwrxServers.h); more countries can be added there.

| Receiver | Location | Address |
| --- | --- | --- |
| kilohertz | Novi Sad | <https://sdr.kilohertz021.org/> |
| YU7OR / YT7ZT | Kula | <http://webrx.ddns.net/> |
| YT1GS | Niš | <https://sdr.voxgalactica.com/> |
| YT2DT | Kruševac | <http://yu1ado.duckdns.org:443/> |
| SDR Košutnjak | Belgrade | <http://sdrkosutnjak.321.rs:8073/> |

All five were tested on the physical device for connection, tuning and audio reception. Availability and offered profiles are controlled by each server operator. The YT2DT address really uses **plain HTTP on port 443**.

The current client supports analogue receive modes. Digital decoders, a waterfall display and transmission/PTT are not implemented. This device receives audio from the remote receiver; it is not an RF transmitter.

## Build and install

1. Install **Visual Studio Code** and the **PlatformIO IDE** extension, or use PlatformIO Core.
2. Clone this repository and open its root folder — the one containing `platformio.ini`.
3. Copy [`src/secrets.example.h`](src/secrets.example.h) to `src/secrets.h` and enter your home and optional phone-hotspot credentials. Use 2.4 GHz Wi-Fi; preserve the exact spaces and case in the SSID. Leave the phone fields empty if unused.
4. Keep `default_envs = V1` in `platformio.ini` for the tested PCM5101 hardware.
5. Build and upload:

```sh
pio run -e V1
pio run -e V1 -t upload --upload-port COM6
```

Replace `COM6` with the device's actual serial port. Initial installation uses USB. The platform release is pinned in `platformio.ini`; the necessary local libraries are included.

An inherited `V2` build environment is present, but has **not been validated on hardware** by this project. V1 is the supported target of this publication.

`src/config.h` contains non-secret defaults such as timezone, volume and brightness. See [Your weather location](#your-weather-location) and [Your default FM-DX server](#your-default-fm-dx-server) below for the settings stored in other files. `src/secrets.h` is ignored by Git. With no secrets file, the project still compiles with empty Wi-Fi credentials.

## Update over Wi-Fi

1. Build a new firmware with your own `src/secrets.h`.
2. On the device open **NETWORK → UPDATE**.
3. Open the displayed address on a computer or phone on the same local network.
4. Enter the eight-character update code, choose `.pio/build/V1/firmware.bin`, then upload.
5. Keep the device powered until it restarts.

The update window closes after five minutes and gets a new code whenever opened. Playback stops during firmware upload. The application commits the new OTA image only after the complete advertised payload arrives and verifies.

Windows users can also run:

```powershell
.\Update-Waveshare.ps1 -Address 192.168.1.254 -Code ABCD1234
```

The address and code above are examples; use the values shown on your device. Closing UPDATE also closes its local maintenance HTTP server. Its `/status` and `/sdr` diagnostic endpoints require the same session code in the `X-Update-Code` header.

Personal firmware images and flash backups may contain embedded Wi-Fi credentials. This repository distributes source code and a credential template; build your own binary locally.

## Configuration and implementation

- [`src/RadioStations.h`](src/RadioStations.h): station names and stream URLs.
- [`src/config.h`](src/config.h): timezone, volume, brightness and general defaults.
- [`src/WeatherService.cpp`](src/WeatherService.cpp): weather coordinates in `WEATHER_URL`.
- [`src/ScreenNavigation.cpp`](src/ScreenNavigation.cpp): weather city caption and FM-DX display labels.
- [`src/FmDxService.h`](src/FmDxService.h): default FM-DX receiver name and URL.
- [`src/OwrxServers.h`](src/OwrxServers.h): country/server catalogue, TCP/TLS and ports.
- [`src/OwrxScreen.cpp`](src/OwrxScreen.cpp): SDR screen and rim sensitivity.
- [`src/OwrxService.cpp`](src/OwrxService.cpp): native OpenWebRX WebSocket control and audio.
- [`src/FmDxService.cpp`](src/FmDxService.cpp): FM-DX control, directory and MP3 audio.
- [`src/ScreenPower.cpp`](src/ScreenPower.cpp): backlight idle/wake behaviour.

The modified audio library shares one I2S output between MP3 and decoded PCM sources. Its PCM queue is bounded; a brief backlog does not force a WebSocket reconnect. The OpenWebRX client merges differential configuration updates, preserving bandwidth, frequency and modulation across profile changes.

Only the runtime portions of the vendored LVGL and audio libraries are included. Their large demos, examples and media are omitted; the original licence files and source notices are retained.

### Your weather location

The current location is set at build time; there is no city picker on the device.

1. In [`src/WeatherService.cpp`](src/WeatherService.cpp), find `WEATHER_URL` and replace the values of `latitude=45.25167` and `longitude=19.83694` with your city's decimal coordinates. Use a dot as the decimal separator; keep the remaining URL parameters, including `wind_speed_unit=ms`, unchanged.
2. In [`src/ScreenNavigation.cpp`](src/ScreenNavigation.cpp), inside `CreateWeatherScreen()`, replace the caption `"NOVI SAD"` with your city name. Uppercase ASCII text works with the included fonts.
3. If you need a different local timezone, change `TIMEZONE_POSIX` in [`src/config.h`](src/config.h). This controls the local clock and weather-update time; changing coordinates alone does not change the timezone.
4. Rebuild and upload the firmware. Weather refreshes automatically every 15 minutes while connected.

### Your default FM-DX server

In [`src/FmDxService.h`](src/FmDxService.h), change the `server` initializer in `FmDxSnapshot`:

```cpp
FmDxServer server = {"My receiver", "https://my-fmdx.example.org"};
```

Use the receiver's base URL, including its port or base path if needed. The client adds `/text` and `/audio` itself. The first entry in the FM-DX server list comes from this initializer.

For consistent labels and catalogue filtering, also update:

- [`src/ScreenNavigation.cpp`](src/ScreenNavigation.cpp): the strings `"kilohertz / YOUR SERVER"` in `RebuildFmList()` and `"kilohertz"` in `CreateFmDxScreen()` to your chosen display name.
- [`src/FmDxService.cpp`](src/FmDxService.cpp): in `ReadDirectory()`, change the hostname fragment in `if (!strstr(url->valuestring, "kilohertz"))` to your default receiver's hostname, for example `"my-fmdx.example.org"`. This keeps the receiver that is already first from being added again by the public catalogue.

Rebuild and upload after these changes. The FM-DX screen can also select public receivers at runtime; that selection currently lasts until the next restart. Use the initializer above to change the startup default permanently.

## Validation and limits

- Firmware compiled with the pinned V1 PlatformIO environment.
- OpenWebRX ADPCM output checked against its browser decoder on a captured stream: 5,152 matching samples.
- Differential 40 m → 80 m configuration updates covered by compile-time checks.
- Physical-device checks included 40 → 80 → 40 m tuning and 90 seconds of continuous reception without reconnects or dropped PCM bytes.
- The five included SDR servers were individually checked on the device, including return to the home server and restoration of its own profile.
- Touch wake was confirmed to consume the initial contact. Motion wake remains experimental: no QMI8658 responded on the tested unit.

There is no Bluetooth speaker/A2DP output in this firmware. Radio and SDR listening require Wi-Fi and an available remote server. Network latency means remote audio is delayed relative to a local transmission.

## Credits and licensing

Thanks to **nishad2m8**, Waveshare, LVGL, ESP32-audioI2S, OpenWebRX/OpenWebRX+, FM-DX Webserver, Open-Meteo and the public receiver operators.

This is a derivative of the upstream Waveshare project. The upstream repository has no repository-wide licence declaration at the imported commit, so this fork does not assign a new blanket licence to its contents. Individual source and dependency licence notices remain applicable; see [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).
