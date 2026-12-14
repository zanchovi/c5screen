# c5screen follow-ups

Left open after the 2026-12-11 build (all reviewed and judged safe to defer).

## Needs the printer
- Touch orientation after the 90° rotation (may need `lv_evdev_set_swap_axes` / calibration).
- Whether `FBIOBLANK` turns the panel and backlight off.
- RSS (target under 15 MB) and thumbnail decode speed.
- Dryer `mode != 0` meaning "keep dry"; AFC `TOOL_UNLOAD` command name.
- Real Klipper `status`/`gcode` notification shapes; `heater_generic chamber_heater`, `led chamber_led` names.

## Code
- If `info` or the first `objects/list` call fails, `gcode/subscribe_output` is never sent, so prompts and `!!` errors are missing until a reconnect.
- `thumbs_set_from_metadata` early returns don't cancel an older queued job for the same image (not reachable from current callers).
- Top bar: "Klipper not connected" wraps to two lines.
- `url_path_encode` truncates silently; `join()`/`find_touch` don't detect `snprintf` truncation.
- Log rotation ignores `rename` failure; config values aren't range-checked; long values truncate silently.
- Klipper/Moonraker read loops have no per-call byte budget; `kl_create` truncates long socket paths.
- HTTP GET speaks HTTP/1.1 without chunked decoding (PNG magic check rejects such bodies).
- Files: 200-row cap is silent; directory sort isn't stable; a failed metadata call still opens the detail card.
- Tools: Unload shows but does nothing without AFC lanes; extrude leaves the printer in `M83`.
- Dryer auto-stop keypad has min > max when start is 1.
- Screen-sleep choice isn't saved when `CONFIG_FILE` is unset (startup script should pass the config path).
- Makefile has no header dependencies and `C5SCREEN_VERSION` isn't a make dependency for host builds.
- Fake printer: bad JSON kills a connection handler; duplicate subscribes double pushes.

## Seen on the printer (2026-12-12, read-only run)
- Real `AFC_lane` objects are named `AFC_lane extruder0..3`, and `map` is a JSON array (`["T0"]`), not a string. The app reads `map` as a string, gets "", and falls back to `extruder0` → T0, which happens to be right. Parse the array (or `current_map`) properly.
- This printer's Kalico has no `creator5_dryer` object, so the Dryer tab is (correctly) hidden.
- RSS right after start: 2.0 MB.
- Touch mapping is correct after the 90° rotation: keypad taps landed on the right keys (no swap/mirror needed).
- Screen sleep is broken on this panel: FBIOBLANK powerdown also set /sys/class/backlight/backlight_gpio0/brightness to 0, touch events stopped reaching the app (so nothing could wake it), and FB_BLANK_UNBLANK at restart did not restore the backlight. Fix: sleep via the backlight sysfs only, always write brightness=max at startup; first check that goodix still reports touches with only the backlight off.
- The keypad has a thin dead gap between the "0" row and the Cancel/OK row.

## From the upstream split (2026-12-12)
- The dryer fan is shared by both chambers (`M18 C<0|1>` has no chamber). `C5_DRYER_FAN` accepts CHAMBER but ignores it: show one fan toggle, not one per chamber.
- `C5_DRYER_AUTO` is host-side (M13 on/off around START/STOP; M15's arguments are unconfirmed) and is lost on a Klipper restart. The app should accept `auto_start` = 0 after a restart without treating it as an error.
- `creator5_maintenance` needs `[save_variables]`; the "missing module" text could mention it.
- No Moonraker update_manager entry: its `web` type wants a zip. Ship `c5screen-mips.zip` too if we want one.
- The app doesn't call `localtime` yet, so the startup script's TZ handling has no effect.
- The installer's Touchscreen page now has a third screen button: check it fits on the 800x480 screen.
- 2026-12-12 follow-up: after the FBIOBLANK powerdown the panel stayed dark for ~14 h even though the backlight sysfs read 1, the framebuffer held a full frame, and touch still reached the app. Neither `echo 0 > /sys/class/graphics/fb0/blank`, a blank 4→0 cycle, a backlight 0→1 cycle, nor restarting the app brought it back; only a reboot did. Never call FBIOBLANK on this panel: sleep must be backlight-only (still to confirm that touch keeps working with just the backlight off).

## Live run on the printer (2026-12-12)
Worked: drawing, touch, light, fans, Z jog, extrude, unload, reconnects to Moonraker. Backlight-only sleep shipped (a199ae8).
- Extrude and Unload send at once: a double press queued two unloads, and taps while the printer was busy (heating) queued 5 extrudes. Confirm first, ignore presses while one is pending, and show "busy" while Klipper is blocked.
- Extrude is sent while the nozzle is cold (Klipper refuses it): disable it below min_extrude_temp.
- Unload heats wherever the head is, so it drools on the bed: move to the bucket first (`C5_MOVE_TO_PURGE_BUCKET`), and leave with `C5_LEAVE_PURGE_BUCKET` + the approach point before any tool change.
- Z jog: real travel bottoms out around 266-267 mm though position_max is 270, so jogs past it skipped steps. Clamp jogs short of axis_maximum; the config limit needs fixing upstream too.
- Home Z on a toolchanger is refused while a tool is attached ("Dock the attached tool before Z homing; use G28"): send G28, or hide Home Z.
- Klipper errors appear twice in the log (the reply error and the `!!` line): show one banner.
- After a Klipper restart the app logged `info failed` / `objects/list failed, retrying` and never logged a reconnect; check the retry path finishes.

## Thumbnails and history (2026-12-13)
- Print thumbnail and History both come from Moonraker (`server.files.metadata`, `server.history.list`, then HTTP GET of the PNG), so they work the same in SoC and tunneled mode; nothing is written to disk (2 MB RAM cache, GrumpyScreen's `thumbs_folder` equivalent).
- The Home thumbnail now asks again every 3 s (10 times) when Moonraker has no thumbnail yet, and retries a failed PNG fetch.
- History needs `[history]` in Moonraker; the thumbs and the Print button use the job's own metadata/filename.
- Still open: `moonraker_host` must be a numeric IPv4 (both the websocket and `http_get` use `inet_pton`), so `.local` names don't work; a static MIPS libc can't resolve mDNS anyway.
- Not run on the printer or in the SDL host build (no SDL here): compiled and unit-tested only.
