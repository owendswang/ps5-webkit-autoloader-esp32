# ESP32 PS4 Exploit Host

Offline PS4 exploit host for ESP32 boards. Web files are stored in LittleFS, minimized and served with gzip compression. No PSRAM is required.

The web interface is based on and credits to [ps4-psx8-pulse](https://github.com/owendswang/ps4-psx8-pulse), [rawgame4](https://rawgame4.github.io/), [raw13g](https://raw13g.github.io), [wobkot](https://github.com/ufm42/wobkot), [afunix](https://github.com/saudid0s/1404hen), [b33goldhen](https://github.com/B33goldhen/b33goldhen) and [exlpo](https://github.com/xiBryanZK/1405-VULN).

## Supported Firmware Version

- 14.05
- 14.04
- 9.00 - 14.02
- 12.00 - 14.02
- 13.02 - 13.52
- 11.50 - 13.00 except 11.52
- 6.00 - 11.02
- 9.00 - 9.60
- 7.00 - 8.52
- 6.72
- 5.05

## Usage

1. Flash it online at [ Web Flasher ](https://owendswang.github.io/ps5-webkit-autoloader-esp32). Or [download](/releases) and flash the appropriate firmware for your device model with [`Flash Download Tool`](https://docs.espressif.com/projects/esp-test-tools/en/latest/esp32/production_stage/tools/flash_download_tool.html) or [`Online ESP Tool`](https://espressif.github.io/esptool-js/).
2. Plug the ESP32 into the USB port of PS4 or any other nearby. It only needs power supply and shouldn't be too far for Wi-Fi connection.
2. Connect the PS4 to Wi-Fi:
   - SSID: `ESP32_PORTAL`
   - Password: `12345678`
3. Open the PS4 browser and visit `http://192.168.4.1/`. Or open User's Guide, but the success rate might be lower.
4. Select the PS4 firmware version and wait for offline caching to complete. Then the process would start automatically.

## Build

Install the required tools and Arduino cores:

```sh
./install-deps.sh
```

Build all ESP32 targets:

```sh
make
```

The default ESP32-S2/S3/C3 firmware leaves native USB disconnected, so the board only draws power from its USB connection. Build the separate debug variant to enable USB CDC/Serial-JTAG output:

```sh
make debug
```

Debug firmware is written to `build/debug/`.

Build only the ESP32-S2 debug firmware with USB CDC output:

```sh
make debug-s2
```

The merged image is written to `build/debug/s2/esp32-arduino.s2.merged.bin`.

Build an individual target:

```sh
make pico
make pico-8m
make s2
make s3
make c3
```

Generated firmware is written to `build/`.

## Manifest updates

ESP32 serves each AppCache manifest with a random 16-digit hexadecimal `# VERSION` comment generated once per boot and HTTP no-cache headers. The version stays the same until ESP32 restarts, so a browser's final manifest consistency check receives identical content. The resource list is preserved; LittleFS manifests remain uncompressed so the server can edit the response without writing flash. Rebuild and flash both the firmware and LittleFS image when applying this change (the merged images include both).

After ESP32 restarts, the new version triggers an update on the next online cache check. Repeated visits during the same boot do not force another update. Offline visits keep using the existing cache, and an already open page may keep using its old cache until navigation.

## License

Firmware and build code are MIT licensed. Web content, payloads and other third-party files retain their upstream licenses.
