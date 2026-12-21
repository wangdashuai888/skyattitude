# SkyAttitude

An aircraft-style attitude indicator for the **Waveshare ESP32-S3-Touch-AMOLED-1.75**, built from SkyGlass. This first prototype uses the onboard QMI8658 motion sensor and runs without an internet connection. It is a demonstration tilt indicator, not an aircraft flight instrument.

## Version 0.2.4: roll direction

The default roll direction is corrected so banking right raises the right
side of the artificial horizon, consistent with the fixed aircraft symbol.
**Reverse roll direction** in Display and mounting restores the previous roll
behavior independently of **Reverse pitch direction**. Both settings are saved.

## Version 0.2.3: on-device screen rotation

The final swipe screen is now **Settings**. Hold **Rotate 90°** for one second
and release to cycle through the four mounting angles. The screen, touch
coordinates and sensor axes rotate together. The orientation is saved and
can also be selected from the web interface. Level the instrument again
after changing the mount. The shutdown button remains on Settings.

## Version 0.2.2: battery and shutdown

Once Wi-Fi setup is complete, the footer shows the battery percentage and
charging state. The battery display stays blank on USB-only units.

Swipe left past the Cessna face to reach **Power**. Hold **Shut down** for one
second, then release. With USB connected and a battery installed, unplug USB
to finish shutting down. Hold **Cancel shutdown** or swipe away to cancel
while waiting. Reconnect USB to power the device back on.

## Version 0.2.1: pitch direction

The horizon now rises when the device tilts forward, so the aircraft symbol
points into the ground side of the display. To restore the previous direction,
select **Reverse pitch direction** under **Display and mounting**, then save.
The choice applies to the screen and web preview and is saved across restarts.

## Version 0.2.0: install updates from the device

When the web UI finds a newer release with a firmware checksum, choose
**Install update**. SkyAttitude downloads it over HTTPS, verifies the checksum,
and restarts into the verified image. The manual firmware upload is available
for first upgrading from an older firmware version or for troubleshooting.
Devices running the v0.1.10 test build can install v0.2.0 directly.

## Version 0.1.9: quieter web UI

The web UI and its regular status response omit sensor and touch diagnostics
and the developer OTA status. For troubleshooting, open
`http://skyattitude.local/api/status?diagnostics=1` to request those fields.

## Version 0.1.8: firmware update checks

Use the [USB browser installer](https://wangdashuai888.github.io/skyattitude/)
for first installation. For a board already running SkyAttitude, download
`SkyAttitude-ota.bin` from [Releases](https://github.com/wangdashuai888/skyattitude/releases)
and upload it at `http://skyattitude.local/update`.

After Wi-Fi connects and the clock synchronizes, the firmware checks the
SkyAttitude release feed over HTTPS in the background. The device web UI reports
newer versions and links to the download. Successful checks repeat every six
hours. Version 0.1.8 required a manual upload to install an update.

GitHub Actions tests and builds the ESP32-S3 target on main and pull requests.
To publish, push a tag matching `FW_VERSION` (for example, `v0.1.8`). The tag
build attaches both firmware formats and their checksums to a GitHub Release,
then deploys the installer and update feed together to GitHub Pages.

## Version 0.1.7: swipe to change faces

Swipe left on the instrument for the next face or right for the previous face.
The selection wraps through all eight faces and is saved on release. Hold one
finger in place for one second and release to level. Leveling tolerates more
brief hand tremor and still requires about two seconds without sustained
rotation or a change in the reference orientation.

## Version 0.1.6: touch during motion

The old hold recognizer cancelled every sampling gap over 120 ms, including
healthy reads delayed by a moving horizon redraw. Valid readings now preserve
hold progress across ordinary frame delays; the short timeout applies to actual
failed-read streaks. Only a confirmed down reading can arm a hold. Missing an
entire second of samples cannot turn a tap into a calibration request.

Following Capsule Radar's touch update, the display samples touch between frame
strips and queues the readings with their original times. Gesture callbacks run
after drawing finishes, on the same thread as the other I2C devices. Queue
overflow cancels an incomplete gesture instead of inventing a release. On a
calibration request, the IMU is refreshed before checking its freshness.

The opt-in status response (`/api/status?diagnostics=1`) exposes
`touchDiagnostics`: polling/read-error counts, longest polling gap and redraw,
queue overflows and last contact state.
These are cumulative since boot. Calibration itself still needs a stationary
device; moving the device should no longer prevent the hold/release request.

Upload `SkyAttitude-S3-v0.1.6.bin` at `http://skyattitude.local/update`.
All eight instrument styles and the v0.1.5 sensor recovery changes are retained.
Hardware confirmation is still required.

Upstream reference: [Capsule Radar touch sampling update](https://github.com/socquique/capsule-radar/commit/57488705adf942483bba3506e70ab3b5d682609d).
Inspected repository HEAD: `4a8cef83dd80bf745f3e3440d456f06dd0647cf0`.

## Version 0.1.5: sensor startup and recovery

The IMU is now soft-reset and its reset result/configuration checked on startup,
including after OTA. Sustained missing, frozen or rejected readings trigger a
new initialization after five seconds. XYZ data is read directly from 0x35,
bracketed by sensor timestamps. Saturation remains rejected, but identifies the
axis and raw value; between-sample polls no longer erase that error.

The opt-in status response exposes `sensorDiagnostics`: revision, status,
raw accelerometer/gyro axes, accepted/rejected sample counts, recoveries and age.
This is a recovery/diagnostic release for reported saturated readings; the
specific cause on the affected board and physical recovery are not yet verified.
The filter thresholds and calibration validity checks have not been relaxed.

Upload `firmware/SkyAttitude-S3-v0.1.5.bin` through `/update`. Keep the device
still for five seconds after reboot; then hold/release to level if needed.
For USB use the separate `SkyAttitude-S3-v0.1.5-USB-merged.bin` at 0x0 (DIO,
80 MHz, 16 MB). Do not upload the merged USB image via the web updater.

Validation: production-driver mock tests cover reset verification, stationary
calibration, saturation, error retention, recovery, torn reads and frozen samples;
portable attitude filter tests pass. Hardware confirmation remains required.
Register/reset behavior checked against the QST datasheet:
https://files.waveshare.com/upload/5/5f/QMI8658A_Datasheet_Rev_A.pdf

## Version 0.1.4

Select a face at **http://skyattitude.local > Instrument style > Save settings**.
Eight saved styles: Classic, Glass Cockpit, Vintage, Night, Tilt Indicator,
Boeing Inspired, Airbus Inspired and Cessna Inspired.

The three new themes have distinct palettes, reference aircraft symbols and
pitch-ladder details. They are visual interpretations, not manufacturer replicas
or endorsed products.

The former turn-coordinator slot is now a **Tilt Indicator**, preserving saved
style selection. Its improved rear-view aircraft silhouette follows calibrated
roll one-to-one, including static tilt. The bottom ball also follows calibrated
roll: centred at zero, reaching either end at +/-30 degrees. It is not driven by
gyro turn rate or lateral acceleration. Pitch and roll are shown numerically.
The side reference marks indicate 30-degree bank, not a standard-rate turn.

The style is saved across restarts. Demo uses the same pitch/roll display path
and resets off on reboot. Touch-and-hold still calibrates the level reference.
Unavailable or calibrating data hides the moving aircraft and ball.

## Previous calibration improvements (0.1.2)

Calibration now accepts any stationary orientation, including a flat screen facing up or down. A new request is accepted while the device is moving and waits for it to settle. Existing valid saved calibrations remain readable.

Touch and hold for one second, wait for **RELEASE TO LEVEL**, then lift your finger. Calibration starts on release, with visible feedback. Brief failed touch reads no longer interrupt the gesture; extended failures and multiple fingers cancel it. The web calibration button remains available as an alternative.

## Features

- Round blue-sky/brown-ground horizon, pitch ladder, bank scale, fixed aircraft and numerical pitch/roll.
- Gyroscope/accelerometer fusion, stationary gyro-bias and level calibration, and explicit unavailable/calibrating states.
- SkyGlass CO5300 display, CST9217 touch, mounting rotation and AXP2101 battery support.
- Nonblocking Wi-Fi setup, local web controls and live browser horizon.
- Saved instrument style, brightness and mounting orientation, plus a clearly marked demo mode that resets off on reboot.
- Browser firmware upload at `/update`, plus optional password-protected Arduino OTA. No connection to SkyGlass's release feed.

## Build and first run

Install PlatformIO, then run these commands from this directory:

```sh
pio run
pio run -t upload
pio device monitor -b 115200
```

The target is the S3 1.75-inch AMOLED board only. This firmware does not yet support the P4 display. Uploading replaces the application on the selected device; the source SkyGlass project is untouched.

1. Power the board and place it in the orientation you want to use as zero. Keep it still for roughly two seconds after the sensor starts. Flat, tilted, upright and inverted positions are supported.
2. On first use, after about 15 seconds, join **SkyAttitude-Setup** and open **192.168.4.1** if the setup page does not open automatically. Select your Wi-Fi network. The board reboots after credentials are saved.
3. Open **http://skyattitude.local**. If your computer does not resolve `.local` names, find the board's IP in your router's connected-device list. Instrument style, brightness, mounting rotation, demo mode and level calibration are available there; the web page also shows its IP.
4. Hold the screen for one second until it prompts you to release, then lift your finger and keep the device still for approximately two seconds. You can also use **Calibrate level** in the web page. Calibration uses the current orientation as zero. A successful calibration is saved for the selected mounting rotation; later boots can start in a different position. A mounting angle without a saved calibration needs its own initial calibration.

Pitch is positive nose-up; roll is positive right-wing-down. The horizon moves opposite the aircraft. Version 0.1.1 saves the level reference and gyro bias and restores them after power cycles. If initial calibration cannot finish, the status explains what is needed and the web calibration button allows a retry. Version 0.1.0 did not save calibration, so one successful stationary calibration is needed after upgrading. Brightness and mounting rotation use their own `skyattitude` settings namespace. ESP32 Wi-Fi credentials remain in the standard shared Wi-Fi storage, so a board previously running SkyGlass can reconnect to its saved network.

## Firmware updates

From version 0.1.1, open **http://skyattitude.local/update** (also linked on the homepage), select the **application** `.bin`, and upload. Keep power connected while the upload completes and the device restarts. The page displays progress and errors; failed or interrupted uploads do not select the incomplete image for boot. Use the S3 application binary, not a merged USB/factory image. The browser upload is intended for your trusted local network.

To upgrade the original 0.1.0 build, use USB once: that old build has no browser upload endpoint and its default Arduino OTA is disabled. The standard PlatformIO `pio run -t upload` command installs the current project over USB. Alternatively, a merged USB image must be written at address `0x0`; an application-only image belongs at `0x10000` with the existing matching SkyAttitude partition layout. Do not interchange these files.

Arduino OTA remains optional: build with a private string macro `SKYATTITUDE_OTA_PASSWORD` containing at least 12 characters, keep it out of committed files, and use the `espota` upload protocol with matching authentication. There is no automatic release download.

## Reuse and layout

| Files | Origin / purpose |
| --- | --- |
| `display.*`, `touch_cst9217.*`, `battery.*` | Copied from SkyGlass; radar-specific hooks removed from display initialization and touch handling |
| `boards/waveshare_s3_amoled_175.h`, `include/lv_conf.h` | SkyGlass pin map, panel tuning and LVGL configuration |
| `imu_qmi8658.*` | SkyGlass I2C driver extended for all six axes, timestamps and checked configuration |
| `attitude_filter.h` | Portable gravity-vector fusion and calibration |
| `attitude_view.*` | LVGL instrument face using SkyGlass's custom drawing approach |
| `attitude_web.*` | Adapted SkyGlass WiFiManager, WebServer, Preferences and OTA patterns, with attitude-specific controls |
| `main.cpp` | Sensor, display, battery and web integration |

The original MIT license is retained in `LICENSE`.

## Validation and limits

Portable filter tests cover tilt signs, gyro propagation, calibration, stale readings and timer rollover. Hardware checks are still required for sensor Z direction, physical pitch/roll signs, all four mounting orientations, refresh rate, touch, Wi-Fi reconnection and calibration stability.

```sh
python tools/test_filter.py
python tools/test_upload.py
python tools/test_touch.py
python tools/test_settings.py
node tools/test_web.cjs
python tools/render_preview.py
```

The filter tests use MSVC on Windows or a C++ compiler on Unix. The upload tests exercise the production callbacks with mocked flash writes and cover success plus twelve failure/recovery cases. The preview tool uses Windows MSVC and the LVGL sources installed by PlatformIO; it renders the actual instrument code into `build/preview/*.png`. Visual Studio Build Tools with the C++ workload is required on Windows. Version 0.1.4 compiles for ESP32-S3 and passes the filter (including turn/slip), touch, upload, style-persistence and browser-script tests (including tilt independent of gyro-rate fields). The actual LVGL renderer has been inspected for all eight styles and tilt left/right, demo and unavailable states. Power-cycle behaviour and browser uploads still need verification on the physical board.

The filter assumes sensor +Z points toward the display viewer. Calibration establishes a fixed local reference for the selected zero pose; a deterministic alternate axis avoids singularities when the display is flat. Readings older than 250 ms become unavailable. Network servicing can briefly pause sampling; the filter rejects long integration gaps. This six-axis prototype does not provide heading and cannot reliably separate sustained vehicle acceleration from gravity. It must not be used for flight guidance.
