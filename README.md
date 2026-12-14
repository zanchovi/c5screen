# c5screen

A small touchscreen UI for the FlashForge Creator 5 running
[OpenCreator](https://github.com/FlashForge-C5-Modding-Group). C11 + LVGL 9.6, one static
binary, about 2 MB of memory on the printer. It is a third choice next to GrumpyScreen and
HelixScreen.

Tabs: Home (temperatures, print status with the thumbnail of the running print), Files (with a History view of past prints), Control (jog, home, temperatures, fans, light),
Tools (toolchanger and AFC lanes), Dryer, More. The dryer's auto-dehumidify and fan, maintenance
reminders (`creator5_maintenance`) and bed bake (`C5_BED_DRY`) appear only when the printer
provides them.

## Install

On a printer with OpenCreator, choose c5screen as the touchscreen in the OpenCreator Installer, or
switch to it later with `oc-switchscreen c5`. Releases ship `c5screen-mips.tar.gz`, which unpacks
to `c5screen/c5screen` and `c5screen/VERSION`.

## Configuration

First argument (or `CONFIG_FILE`): an ini file with a `[screen]` section:
`sleep_sec` (0 = never; sleep turns only the backlight off), `klipper_socket` (default
`/tmp/uds`), `moonraker_host` (numeric, default `127.0.0.1`), `moonraker_port` (default 7125),
`backend` (`auto`, `socket` or `moonraker`, default `auto`).

**Klipper link.** With `auto`, a local `moonraker_host` (127.x) uses the klippy socket, any other host
uses the Moonraker websocket only (same as GrumpyScreen): set `moonraker_host` to the SBC's IP and nothing else,
no `klipper_socket`, no socat. Force it with `backend = moonraker` or `backend = socket`.
The touch device is `$LVGL_EVDEV_DEV`, else the first `goodix-ts` input device.
Log: `/tmp/c5screen.log` (512 KB, one rotation).

## Build

- `make test`: unit tests on the host.
- `make host`, then `python3 -I tests/fake_printer.py &` and `./build/host/c5screen tests/host.cfg`:
  the UI in an SDL window against a fake printer.
- `TC_DIR=<Ingenic MIPS r6.0.0 toolchain> sh tools/build-mipsel.sh`: the static printer binary in
  `build/linux/c5screen` (Docker). `TOOLCHAIN=debian` uses Debian's cross compiler instead.
- `sh tools/package.sh`: the release asset.

Design: `docs/specs/2026-12-11-c5screen-design.md`. Known gaps: `docs/followups.md`.

## License

GPL-3.0, see `LICENSE`. Bundled: LVGL (MIT), cJSON (MIT).
