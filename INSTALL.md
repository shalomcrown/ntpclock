# Installing NTP Clock

Pre-built packages for Linux, Windows, and Android are published on the [GitHub Releases page](https://github.com/shalomcrown/ntpclock/releases/latest).

Each release includes:
- `ntpclock-<version>-Linux.deb` — Debian/Ubuntu package (x86_64)
- `ntpclock-<version>-win64.exe` — Windows installer (64-bit)
- `ntpclock-<version>-arm64-v8a.apk` — Android package (ARM64)
- `SHA256SUMS.txt` — SHA-256 checksums for verifying downloads

---

## Linux (Debian / Ubuntu)

1. Download `ntpclock-<version>-Linux.deb` from the [latest release](https://github.com/shalomcrown/ntpclock/releases/latest).
2. Install it with `apt` so any missing Qt 6 dependencies and fonts are pulled in automatically:
   ```bash
   sudo apt install ./ntpclock-<version>-Linux.deb
   ```
3. Launch **NTP Clock** from your application menu or run `ntpclock` in a terminal.

---

## Windows (64-bit)

1. Download `ntpclock-<version>-win64.exe` from the [latest release](https://github.com/shalomcrown/ntpclock/releases/latest).
2. Double-click the installer and follow the prompts.
   - If Windows SmartScreen shows a warning ("Windows protected your PC") because the installer is not code-signed with a commercial certificate, click **More info → Run anyway**.
3. Launch **NTP Clock** from the Start Menu or Desktop shortcut.

---

## Android (ARM64)

1. On your Android device, open the [latest release](https://github.com/shalomcrown/ntpclock/releases/latest) and download `ntpclock-<version>-arm64-v8a.apk`.
2. Tap the downloaded APK to install it.
   - If prompted, allow your browser or file manager to **Install unknown apps**.
3. When you first tap the camera inset to photograph another screen, grant **Camera** permission if you want to use latency comparison.
