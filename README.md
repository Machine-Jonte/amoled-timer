# amoled-timer

A stopwatch and countdown timer for the **Waveshare ESP32-S3-Touch-AMOLED-1.75**
(466×466 round AMOLED, CO5300 display, CST9217 touch, AXP2101 power chip).
Built on ESP-IDF 5.5 and LVGL 9, starting from Waveshare's board support package.

![The screens: stopwatch running and paused, setting a timer, timer running and paused, time is up](docs/screens.png)

*Rendered from `main/ui.c` on a computer with `tools/sim/build.sh` (LVGL, no board).*

> Made for the **1.75** board. The **1.75C** variant (no IO expander or RTC; PWR on GPIO3) is detected at boot from the I2C bus and handled too. The boot log lists every I2C device found.

## Controls

| Input | What it does |
|---|---|
| **PWR**, one press | Start / pause the clock on screen. If the alarm is ringing, it stops the alarm. |
| **PWR**, two quick presses | Switch between **stopwatch** (the default) and **timer**. |
| **PWR**, hold 1.2 s | Reset the clock on screen (stopwatch to 00:00, timer back to its set time). |
| **PWR**, hold 6 s | **Power off.** The AXP2101 power chip does this. Hold PWR for about a second to turn it on again. |
| **BOOT**, one press | Screen off / on. The clocks keep running. If the alarm is ringing, it stops the alarm. |
| Touch: wheels | Timer only, when it is not running: turn the H : M : S wheels to set the time. |
| Touch: **Reset** | Shown while the clock is paused. |
| Touch: anywhere | While the alarm rings: stops it. |

Some notes on how it behaves:

- **One press acts straight away**, on press-down, so start and stop are exact.
  This means a double press first starts (or pauses) the clock for a moment.
  The second press then undoes that and switches mode, so nothing is left
  running by mistake.
- **Both clocks keep running in the background.** A timer that is counting down
  still rings while the stopwatch is on screen, and the stopwatch keeps counting
  while you set a timer. When the timer ends, the screen jumps to the timer.
- **Reset** is a deliberate act: either hold PWR for 1.2 s, or pause and tap
  *Reset*. You cannot reset a running clock by accident with one press.
- **The power-off** is handled by the power chip, not the firmware. The firmware
  sets it to a 6 s hold when it starts (`TIMER_PWR_OFF_SECONDS`, 4–10 s).
  Presses up to the 1.2 s reset are far below that. Holding PWR to reset and
  then keeping it held turns the board off.
- **The alarm** flashes the whole screen red and beeps through the on-board
  speaker (the board has no buzzer and no vibration motor). It stops when you
  press PWR, press BOOT or touch the screen. If nobody stops it, it gives up
  after a minute. If the screen was off, the alarm turns it back on.
- **With the screen off**, only BOOT or PWR turns it back on, and so does
  the timer running out. A touch does nothing: the touch chip sleeps with the
  screen and is reset when it comes back on. A PWR press that wakes the screen
  does nothing else, so you never start or stop a clock you cannot see. The
  boot log says each time why the screen went off or on (`display off: BOOT`,
  `display on: PWR`, then `touch awake`).
- **To save power with the screen off**, the panel is put into deep standby with its
  brightness at 0 and the touch chip into deep sleep. The CPU drops from 240 MHz to 40–80 MHz and light-sleeps
  between 50 ms button checks. The clocks run from the chip's timer, which
  keeps time through light sleep.
- **The timer's set time** is remembered across power-offs. It is saved when
  you start the timer.
- **Against burn-in**, everything on screen moves by a few pixels each minute.
  The background is pure black.
- **The battery level** is shown at the bottom when a battery is connected.

## Flashing

### In the browser (easiest)

Open **https://machine-jonte.github.io/amoled-timer/** in Chrome or Edge on a
computer. Connect the board with a USB-C *data* cable, press **Connect &
install**, and pick the board's port. Each push to `main` publishes the latest
build there.

If no port shows up or the connection fails, put the board in **download mode**:

1. Hold **BOOT**.
2. Tap **RESET**.
3. Let go of **BOOT**.

Then try again. After flashing, tap **RESET** once to start the new firmware.

### With esptool

Download `amoled-timer-merged.bin`. It is on the flasher site
(`https://machine-jonte.github.io/amoled-timer/amoled-timer-merged.bin`) and
in the artifacts of each CI run. Then:

```sh
pip install esptool
esptool.py --chip esp32s3 -p PORT -b 460800 write_flash 0x0 amoled-timer-merged.bin
```

`PORT` is `/dev/cu.usbmodem…` on macOS, `/dev/ttyACM0` on Linux, or `COMx` on
Windows. If esptool cannot connect, use download mode as above (hold BOOT, tap
RESET, let go of BOOT).

### From source

You need ESP-IDF **v5.5.5** or later. The Waveshare board package needs at least that version.

```sh
. ~/esp/esp-idf/export.sh
idf.py set-target esp32s3
idf.py build
idf.py -p PORT flash monitor
idf.py merge-bin -o amoled-timer-merged.bin   # the single image, in build/
```

The settings are under `idf.py menuconfig` → *AMOLED timer*:

- brightness (default 80 %);
- alarm volume (default 80 %);
- power-off hold time (default 6 s);
- light sleep while the screen is off (default on).

### Tests

The stopwatch, timer and button-gesture logic is plain C and is tested on the host:

```sh
mkdir -p test/build
cc -std=c11 -Wall -Wextra -Imain test/test_logic.c main/timekeeper.c main/gesture.c -o test/build/test_logic
test/build/test_logic
```

## CI and the web flasher

`ci/build.yml` is the GitHub Actions workflow. It belongs at `.github/workflows/build.yml`.

On every push and pull request it:

- runs the tests;
- builds with `espressif/esp-idf-ci-action` (IDF v5.5.5);
- merges the image;
- uploads the firmware as an artifact.

On `main` it also publishes `web/` with the image to GitHub Pages. For that,
Pages must use **GitHub Actions** as its source (Settings → Pages). The page
uses [ESP Web Tools](https://esphome.github.io/esp-web-tools/).

## Code

| File | Holds |
|---|---|
| `main/app.c` | The controller: buttons → timekeeper, alarm, screen power, the saved timer time |
| `main/timekeeper.c` | Stopwatch and timer state (pure C, tested) |
| `main/gesture.c` | One / two quick / long presses of PWR (pure C, tested) |
| `main/board.c` | Buttons (PWR through the TCA9554, BOOT on GPIO0), AXP2101, display and touch, power management |
| `main/ui.c` | The LVGL screen |
| `main/beeper.c` | The alarm beeps through the ES8311 codec and speaker |
| `main/fonts/` | Roboto Light / Regular as LVGL fonts (SIL Open Font License, `OFL-Roboto.txt`) |
