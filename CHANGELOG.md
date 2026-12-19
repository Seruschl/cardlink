# Changelog

Release files: `CardLink-Server-<version>.tar.gz` (service for the Cardputer Zero), `CardLink-Android-<version>.apk`, `CardLink-Setup-<version>.exe` (Windows), `CardLink-Tab5-<version>-chiprev1.bin` (M5Stack Tab5, ESP32-P4 rev. v1.x). Checksums in `SHA256SUMS.txt`.

## 2026-12-19

**Tab5 1.6.0**
* The status bar shows the battery of the Tab5 itself (icon and percent, lightning bolt while charging). Yellow from 30 %, red from 15 % with the note *Battery low – please charge* (note in landscape only). The level is estimated from the voltage.

## 2026-12-05

**Server 1.5.2**
* Finds the LCD framebuffer automatically (it is `fb1` on Kali Linux, `fb0` on the stock image); `CARDLINK_FB` still overrides it.
* DRM helper is allowed all DRM devices (`DeviceAllow=char-drm`), so it also works when the panel is `card0`.
* Remembers when the last key came in over CardLink (`$XDG_RUNTIME_DIR/cardlink-remote-key`), so a launcher that toggles CardLink with an app can ignore an Enter sent through CardLink itself.

**PC 1.6.0**
* Linux: new launcher `cardlink-open` – stores several addresses (e.g. one per SD card or operating system), opens the first Cardputer that answers, and offers to change the address when none does. Menu entry action *Change address…*.
* Windows installer 1.6.0: several addresses separated by spaces; a small start page tries them and opens the first one that answers; Start menu entry *CardLink – change address*. The PowerShell installer does the same.

**Tab5 1.4.1**
* The name of the connected Cardputer is fetched again after every reconnect (before, it kept showing the previous device after swapping SD cards).

**Android 1.2.0** – unchanged.

## 2026-12-01 – first version

* Server 1.5.0, Android 1.2.0, Windows installer 1.5.0, Tab5 1.4.0.
* Live picture (also of KMS/DRM apps via the optional helper), keyboard with held keys, file transfer, browser interface, German and English.
