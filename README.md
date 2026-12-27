# NTP Clock

NTP Clock is a small Qt application that shows the time in a font large enough to film. It is meant for measuring video latency: put it on a screen, photograph that screen, and read the milliseconds.

Source: [github.com/shalomcrown/ntpclock](https://github.com/shalomcrown/ntpclock). License: [MIT](LICENSE.md).

The date is on the top line. Hours, minutes, and seconds fill the next line. Milliseconds are alone on the line under that, so those three digits can be as large as the window allows. The time of the last successful NTP sync is along the bottom, with the server that answered and how long ago it was.

The clock shows local time, corrected by the NTP offset. Two devices in the same time zone show the same clock. The screen stays on while the app is open.

The app can photograph the other screen and show that picture beside this clock. That comparison is how the delay is read.

It builds for Linux (DEB), Windows (NSIS installer, cross-compiled from Linux), and Android (arm64 APK and App Bundle).

See [INSTALL.md](INSTALL.md) for step-by-step installation instructions for each operating system.

## Using it

![The clock, with the timing block beside the milliseconds and the camera inset at the right](docs/images/clock.jpg)

The app opens full screen. The first launch asks before any time server is contacted. **Allow** starts NTP. **Don't allow** shows the computer's own clock, and the bottom line says the time is not from NTP. Tap the clock to be asked again.

**Guide**, at the top right of the clock, opens this readme in the app. The running version is on the first line of that page. **Back** or Esc returns to the clock.

On Android, internet access is granted when the app is installed. If that access is later turned off, the app explains why it is needed and opens the system settings screen.

NTP runs on a background thread, separate from the display. It runs at startup, every 5 minutes, and after the computer wakes from suspend or the app returns from sleep. Each sync asks these servers and keeps the reply with the shortest round trip:

| Server | What it is |
| --- | --- |
| time.cloudflare.com | Cloudflare time |
| time.google.com | Google time |
| time.windows.com | Windows time |
| pool.ntp.org | NTP pool aggregate |

The bottom line is amber until a sync has succeeded, and again if a later sync fails. The digits keep using the last good offset. Wait until the bottom line shows a time before using the clock to measure latency.

Esc leaves full screen. F11 toggles it. Ctrl+Q quits. Esc from the comparison, or from the camera question, returns to the clock instead.

![The same clock in portrait](docs/images/portrait.jpg)

### Photographing another screen

A camera inset sits in the bottom-right corner. The time and milliseconds move aside so the inset does not cover them. Point the inset at the other screen, then tap it or press Space.

![A comparison. The photograph is on the left, this clock at the shutter is on the right, and the difference is above both](docs/images/compare.jpg)

The first use asks for the camera. On Android that is the system permission screen. **Don't allow** leaves the clock up. The inset stays tappable, so the question can be asked again.

The comparison puts the photograph on the left and this clock on the right, both from the moment the picture was taken. **Back** or Esc returns to the live clock. The picture is kept only for that comparison. It is not saved and it is not sent anywhere. The [privacy policy](https://github.com/shalomcrown/ntpclock/blob/main/PRIVACY.md) is the same statement in full.

The right-hand clock is the time at the shutter. The digits in the photograph were already on the other screen, so this clock can read later. The difference is the other screen's delay plus the delay of this camera.

A block of squares sits with the milliseconds. It is a Gray code for the millisecond inside a four-second window, so a blurred photo is off by at most one millisecond. The comparison reads that block. When the painted hours, minutes, seconds, and milliseconds are clear, it reads those digits by shape as well and shows both clocks in full. If the block cannot be read, the pictures stay up and the line says so.

### Headless: a video source with no screen

`ntpclock --headless` draws the clock with no window and writes raw frames to standard output. It needs no display, no camera, and it never asks about the network. It syncs with NTP on its own.

    ntpclock --headless | gst-launch-1.0 fdsrc fd=0 ! rawvideoparse width=1280 height=720 format=bgrx framerate=30/1 ! videoconvert ! x264enc tune=zerolatency ! ...

| Option | Default | Meaning |
| --- | --- | --- |
| `--size WxH` | `1280x720` | Frame size, 160x90 up to 7680x4320 |
| `--fps N` | `30` | Frames per second, 1 to 120 |
| `--output PATH` | standard output | A file or FIFO instead |
| `--wait-sync SECONDS` | `5` | Wait this long for the first NTP answer before streaming. 0 does not wait |
| `--frames N` | `0` | Stop after N frames. 0 runs until stopped |

The format is BGRx, 4 bytes a pixel, no row padding. A frame is `width * height * 4` bytes. The time is in the pixels, so it survives every stage: the digits and the block of squares are drawn on each frame. A reader that falls behind makes ntpclock drop frames, not delay them, because a late frame shows a stale time. It says so on standard error when it stops.

Set `NTPCLOCK_SERVERS` to a list of host names or addresses (separated by commas, semicolons, or spaces) to ask those servers instead of the public ones. Use it where the public servers cannot be reached, for example a container that asks its host: `NTPCLOCK_SERVERS=172.30.20.111 ntpclock --headless`. It applies to the graphical app as well.

`ntpclock --describe` prints the format as JSON (the size, the frame bytes, and the GStreamer caps and `rawvideoparse` line for the settings given), so another program can find ntpclock and build its pipeline from that. Messages go to standard error. Standard output is frames only, so the program refuses to write them to a terminal.

It stops on SIGINT, SIGTERM, a closed output, or the frame count. Exit codes: 0 stopped normally, 2 bad settings, 3 no fonts, 4 the output could not be opened. The DEB depends on `fonts-dejavu-core` for the digits. Linux only.

## Build

The scripts expect to be run from the repository root on Linux. CMake 4.4 or newer is required. `install-prereqs.sh` installs it when the system copy is older.

Linux uses the distribution Qt (`qt6-base-dev` and `qt6-multimedia-dev`). Windows uses Qt 6.6.3 from [aqtinstall](https://github.com/miurahr/aqtinstall). Android uses Qt 6.11.3, NDK 27.2, and JDK 21, also from aqtinstall. Both kits are pinned in `scripts/prereqs.env`. The Windows kit and the Android kit need the Qt Multimedia module. An Android phone needs Android 9 or newer.

### Prerequisites

```bash
./install-prereqs.sh                  # Linux, Windows cross tools, and Android
./install-prereqs.sh --mode linux
./install-prereqs.sh --mode windows
./install-prereqs.sh --mode android
./install-prereqs.sh --dry-run
```

`--mode android` also installs a udev rule so adb can open a phone that is plugged in. Unplug and replug the phone after that.

### Packages

```bash
./build-linux.sh       # dist/ntpclock-<version>-Linux.deb
./build-windows.sh     # dist/ntpclock-<version>-win64.exe
./build-android.sh     # dist/ntpclock-<version>-arm64-v8a.apk and .aab
```

The Linux package installs a desktop entry and icon, so the app shows up in the Ubuntu launcher and sidebar. The Android launcher icon is the same artwork. `install-prereqs.sh --mode android` installs ImageMagick, which the Android build uses to turn that SVG into the launcher sizes.

### Run from a build tree

```bash
./scripts/run-tests.sh
./build/linux-debug/ntpclock
```

`./build-linux.sh` leaves a release binary at `build/linux-release/ntpclock`.

### Tests

```bash
./scripts/run-tests.sh
```

`./build-linux.sh` runs the same tests against the release build before it packs the DEB. The tests do not contact a time server. To check a live query:

```bash
NTPCLOCK_LIVE_NTP=1 ./build/linux-debug/ntpclock_tests --gtest_filter=NtpWorker.LiveSync
```

Outbound UDP port 123 has to be open. A firewall that blocks it leaves the bottom line on the error, and the digits stay on the computer's own clock.

### Android signing and install

The Android build signs the APK and the App Bundle with the same key. The password is an environment variable. It is not stored in the repo. The APK installs over USB. The App Bundle is the file Play Console accepts.

With nothing else set, signing uses the waterfall keystore: `~/.android/waterfall-release.keystore`, alias `waterfall`, and `WATERFALL_KEYSTORE_PASSWORD`. `WATERFALL_KEYSTORE`, `WATERFALL_KEY_ALIAS`, and `WATERFALL_KEY_PASSWORD` are used the same way as in the waterfall build. Set the `NTPCLOCK_*` variables only to sign with a different key.

```bash
export WATERFALL_KEYSTORE_PASSWORD='…'   # or NTPCLOCK_KEYSTORE_PASSWORD
export WATERFALL_KEY_PASSWORD='…'        # only if the key password differs
./build-android.sh
```

Create the key once, if you do not already have the waterfall one:

```bash
keytool -genkeypair -v \
  -keystore "$HOME/.android/waterfall-release.keystore" \
  -alias waterfall \
  -keyalg RSA -keysize 2048 -validity 10000
```

`keytool` will not create a keystore with an empty password.

To install onto a phone over USB, turn on USB debugging, accept the computer prompt, then:

```bash
./install-apk.sh
```

With no argument it installs the newest signed APK in `dist/`. You can also pass a path.

To publish that APK to Firebase App Distribution:

```bash
firebase login          # once per machine
./upload-firebase.sh    # newest signed APK in dist/
```

The default Firebase Android app is `1:309763775369:android:f3ca73101d839f988c9f58`. `--app` or `FIREBASE_APP_ID` selects a different one. The APK's package name has to be the package registered for that Firebase app.

With no `--groups` or `--testers`, the build is shared with the testers already on the project. `--groups` takes the group alias, not the display name. A missing alias makes Firebase return 404 after the upload, so the script checks the alias first. `--notes` or `--notes-file` sets the release notes. A CI login can use `FIREBASE_TOKEN` from `firebase login:ci`, or `GOOGLE_APPLICATION_CREDENTIALS` for a service account. The token is not stored in the repo.

`./install-prereqs.sh --mode android` installs the Firebase CLI.

### Google Play

The Android package targets Android 16 (API 36) and aligns native libraries to 16 KB pages. What Play Console still needs is in [docs/play-store.md](https://github.com/shalomcrown/ntpclock/blob/main/docs/play-store.md). A 512 pixel icon is at `docs/play-icon-512.png`.

## License

NTP Clock is licensed under the MIT License. See [LICENSE.md](LICENSE.md) for the full license text and third-party component licenses.
