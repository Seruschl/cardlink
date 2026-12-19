# CardLink

**See, control and exchange files with your M5Stack Cardputer Zero – from Android, a PC (Linux, Windows) or an M5Stack Tab5.**

CardLink mirrors the Cardputer Zero's screen live, forwards your keyboard (including *holding* keys, e.g. "hold Esc to exit"), and lets you move files back and forth. A small Python service runs on the Cardputer; several clients talk to it over your local network.

*Deutsche Fassung: [weiter unten](#deutsch).*

---

## Why this exists

I wanted to control my Cardputer Zero remotely – look at its tiny 320×170 screen on a bigger display, type on a real keyboard, and push files over without pulling the SD card. CardLink started as an Android app for my tablet and grew a PC version for Linux and Windows (with an installer) and firmware for the M5Stack Tab5 with its keyboard.

The whole project was built together with **[Claude](https://claude.ai)** (Anthropic's AI assistant, using Claude Code): I described what I wanted and tested every step on my own devices, Claude wrote and debugged the code – from the DRM screen capture on the Cardputer to the Tab5 firmware.

---

## Features

| | Android app | PC (Linux / Windows) | M5Stack Tab5 |
|---|:---:|:---:|:---:|
| Live screen (~15 fps, pixel-perfect scaling) | ✅ | ✅ | ✅ (4× landscape / 2× portrait) |
| Shows apps that draw via KMS/DRM (e.g. SDL games) | ✅ | ✅ | ✅ |
| Keyboard, keys can be **held** | ✅ hardware + on-screen | ✅ | ✅ Tab5 Keyboard + on-screen |
| Type whole texts | ✅ | ✅ | – |
| File browser: upload, download, rename, delete | ✅ | ✅ (drag & drop) | – |
| "Share to Cardputer" from any app | ✅ | – | – |
| Screenshot | ✅ | ✅ | – |
| German / English | ✅ | ✅ | ✅ |

Symbols are sent with the Cardputer's own key codes (read from its keymap), so `! @ # - + = ; : …` arrive exactly as if typed on the device.

---

## How it works

```
┌──────────────── Cardputer Zero (Linux) ────────────────┐
│                                                        │
│  cardlink-drm  (root, sandboxed, optional)             │
│    reads the image currently shown via DRM/KMS         │
│        │ unix socket /run/cardlink/drm.sock            │
│        ▼                                               │
│  cardlink.py  (user service, port 8822)                │
│    • screen stream (only changed rows, zlib)           │
│    • key injection into the built-in keyboard          │
│    • file access in your home directory                │
│    • serves the PC interface at /                      │
└──────────────▲───────────────▲──────────────▲──────────┘
               │ HTTP + token  │              │
        Android app   PC (Linux/Windows)  Tab5 firmware
```

* **Screen:** the helper `cardlink-drm` reads the buffer that is actually on the panel, so apps using KMS/DRM directly are visible too. Without the helper CardLink falls back to the panel framebuffer (launcher and framebuffer apps only).
* **Keys** are written straight into the Cardputer's keyboard input device. Press and release are sent separately, so holding a key works. A held key is released automatically after 30 s if a client disappears.
* **Security:** every request needs a token (generated on first start, stored in `~/.config/cardlink/token`). Traffic is plain HTTP – use it in your home network or over a VPN such as Tailscale, not on the open internet.

---

## 1. Install the service on the Cardputer Zero

Requirements: the Cardputer Zero's Linux image with Python 3 (standard library only), your user in the groups `video` and `input` (the default user already is).

Either download `CardLink-Server-<version>.tar.gz` from the [releases](../../releases) or use the `server` folder of this repository:

```sh
# on your PC – release archive …
scp CardLink-Server-<version>.tar.gz cardputer:
ssh cardputer 'tar xzf CardLink-Server-*.tar.gz && mv cardlink-server-* cardlink-server'
# … or from a clone of this repository
scp -r server cardputer:cardlink-server
# on the Cardputer
cd ~/cardlink-server
sh install.sh
```

`install.sh` copies the service to `~/.local/lib/cardlink`, starts it as a systemd user service and prints the **address** and the **token** you need in the clients.

**Optional, recommended:** to see apps that draw via KMS/DRM (many SDL2 games), install the small root helper:

```sh
sudo sh install-drm.sh
```

It runs sandboxed by systemd (only the DRM devices, no network, only `CAP_SYS_ADMIN`), and immediately gives up the DRM master role so other apps can still take over the display. Remove it with `sudo systemctl disable --now cardlink-drm && sudo rm /etc/systemd/system/cardlink-drm.service && sudo rm -r /usr/local/lib/cardlink`.

Useful commands on the Cardputer:

```sh
cat ~/.config/cardlink/token                      # show the token
systemctl --user status cardlink                   # status
rm ~/.config/cardlink/token && systemctl --user restart cardlink   # new token
```

Files shared from Android land in `~/Tablet`.

---

## 2. Clients

### Android (10 or newer)

Install the APK from the [releases](../../releases) or build it yourself (see below). On first start enter the address, port (`8822`) and token.

* **Screen tab:** tap the image to open the on-screen keyboard, or use a hardware keyboard. The key bar holds keys as long as your finger stays on them; Shift/Ctrl/Alt latch for the next key.
* **Files tab:** browse, download to `Download/Cardputer`, upload, long-press to rename/delete.
* **Share menu:** "Send to Cardputer" in any app.
* **Settings:** connection, smooth scaling, language (automatic / Deutsch / English).

### PC (Linux / Windows)

<p align="center">
  <img src="docs/images/pc-linux-screen.png" alt="CardLink on Linux showing the Cardputer lock screen" width="49%">
  <img src="docs/images/pc-linux-launcher.png" alt="CardLink on Linux showing the Cardputer launcher" width="49%">
</p>

*CardLink on Linux (German interface): live screen, key bar, text input and screenshot button.*

The PC version is an app window with screen, key bar and file manager. It is served by the Cardputer itself, so there is nothing to build – you only install a launcher:

* **Windows:** run **`CardLink-Setup.exe`** from the [releases](../../releases) (no admin rights needed; asks for address(es) and token; uninstall via *Settings → Apps*). Several addresses can be entered separated by spaces; the shortcut opens a small start page that opens the first Cardputer that answers. Start menu → *CardLink – change address* edits the list. Windows SmartScreen may warn because the installer is not code-signed: *More info → Run anyway*. Alternatively double-click `pc/windows/Install-CardLink.cmd`.
* **Linux:** `sh pc/linux/install-cardlink.sh` – adds "CardLink" to the application menu. Several addresses can be stored (e.g. `sh pc/linux/install-cardlink.sh "192.168.1.50 192.168.1.51" TOKEN` for different SD cards or systems); the launcher opens the first one that answers. Right-click the menu entry → *Change address…* to add, change or remove one (`-address` removes it). Settings live in `~/.config/cardlink-pc/config`.

The launcher opens CardLink in its own window using Edge or Chrome (Linux: Chrome, Chromium, Brave or Edge), so one of them must be installed.

* Click into the image and type – special keys can be held.
* Drag files onto the *Files* tab to upload.
* "DE/EN" in the top right switches the language; the gear icon changes the token.

### M5Stack Tab5

<p align="center">
  <img src="docs/images/tab5-landscape-keyboard.jpg" alt="Tab5 with Tab5 Keyboard in landscape, showing the Cardputer screen" height="330">
  <img src="docs/images/tab5-portrait.jpg" alt="Tab5 in portrait with the on-screen keyboard" height="330">
  <img src="docs/images/tab5-portrait-launcher.jpg" alt="Tab5 in portrait showing the Cardputer launcher" height="330">
</p>

*Left: with the Tab5 Keyboard (landscape). Middle and right: without keyboard (portrait, on-screen keyboard).*

Firmware for the [M5Stack Tab5](https://docs.m5stack.com/en/core/Tab5) (ESP32-P4), optionally with the [Tab5 Keyboard](https://docs.m5stack.com/en/tab5/Tab5_Keyboard).

* **With the Tab5 Keyboard:** landscape, the Cardputer screen fills the display (4×). Everything is controlled from the keyboard:
  * keys can be held; **Aa / Ctrl / Alt / Sym** act while held, or latch for the next key when tapped
  * **Sym + 1…0** = F1–F10, **Sym + arrows** = PgUp / PgDn / Home / End, **Sym + BS** = Del
  * **Sym + Esc** opens the menu (Wi-Fi, connection, rotate 180°, language)
  * keyboard LEDs: green connected, yellow connecting, red error, blue no Wi-Fi
* **Without keyboard:** portrait with an on-screen keyboard; tap *Menu* in the top right.
* Plugging the keyboard in or out switches the layout automatically.
* **Battery:** the status bar shows the charge level of the Tab5 (estimated from the voltage), with a lightning bolt while charging; yellow from 30 %, red from 15 %.
* **Power button:** a short press turns screen, keyboard LEDs and Wi-Fi off; the next press turns them back on. (The button actually power-cycles the board – the firmware remembers its state in the RTC.) A double press switches the Tab5 off completely.

On first start pick your Wi-Fi network, then enter password, address and token.

> ⚠️ Flashing replaces the Tab5's factory firmware. Make a backup first:
> `esptool.py --chip esp32p4 -p /dev/ttyACM0 read_flash 0 0x1000000 tab5-factory.bin`
> (restore with `write_flash 0 tab5-factory.bin`, or use M5Burner).

Flash a release image with
`esptool.py --chip esp32p4 -p /dev/ttyACM0 write_flash 0 CardLink-Tab5-<version>.bin`, or build it yourself (below). Note the chip revision (see below).

---

## 3. Building from source

### Android app

Requirements: JDK 17, Android SDK (API 35).

```sh
cd android
echo "sdk.dir=$HOME/Android/Sdk" > local.properties   # path to your SDK
./gradlew assembleRelease
# -> app/build/outputs/apk/release/app-release.apk
```

Without further setup the APK is signed with your local debug key, which is fine for sideloading. For your own release key create `android/keystore.properties` (never commit it):

```properties
storeFile=/path/to/release.jks
storePassword=...
keyAlias=cardlink
keyPassword=...
```

Updates must always be signed with the same key as the installed app.

### Tab5 firmware

Requirements: [ESP-IDF 5.5](https://docs.espressif.com/projects/esp-idf/en/stable/esp32p4/get-started/) with the `esp32p4` target. Components (M5Unified, M5GFX, esp_hosted, esp_wifi_remote) are downloaded automatically; `dependencies.lock` pins the tested versions.

```sh
cd tab5
. $IDF_PATH/export.sh
idf.py set-target esp32p4      # only once
./flash.sh                      # build, flash and open the serial monitor
```

**Chip revision:** the default configuration is for ESP32-P4 **revision v1.x** (that is what my Tab5 has – newer units may ship with v3.x). Check yours with `esptool.py --chip esp32p4 chip_id`. For a **v3.x** chip remove the two lines `CONFIG_ESP32P4_SELECTS_REV_LESS_V3` / `CONFIG_ESP32P4_REV_MIN_100` from `sdkconfig.defaults`, delete `sdkconfig` and rebuild. A firmware built for the wrong revision does not start.

Wi-Fi runs over the on-board ESP32-C6 via ESP-Hosted (SDIO, Tab5 pin preset `ESP32P4_TAB5_C6_BOARD`). The Tab5 Keyboard is read over I²C (address `0x6D`, SDA G0, SCL G1).

### Windows installer

Requirements: [NSIS 3](https://nsis.sourceforge.io) (`makensis`, available for Linux and Windows).

```sh
cd pc/windows
makensis -DVERSION=1.6.0 cardlink-installer.nsi    # -> CardLink-Setup.exe
```

---

## HTTP API

All requests need the header `X-Token: <token>` (or `?t=<token>`). Error messages follow `Accept-Language` / `?lang=` (German or English).

| Method | Path | |
|---|---|---|
| GET | `/` | PC interface (HTML, no token needed) |
| GET | `/api/info` | name, version, resolution, home, inbox, capture source |
| GET | `/api/stream?fps=15` | packets: 12-byte header `>HHHHI` (y, rows, width, height, length) + zlib(RGB565 rows); rows = 0 is a keep-alive (every 2 s) |
| POST | `/api/key` | `{"code": 28, "mods": [42]}` tap · `{"char": "!", "mods": []}` · `{"code": 1, "value": 1}` / `"value": 0` press / release |
| POST | `/api/text` | `{"text": "..."}` – characters the Cardputer cannot type (e.g. umlauts) are skipped |
| GET | `/api/ls?path=` · `/api/get?path=` | list a folder · download a file |
| PUT | `/api/put?path=[&overwrite=1]` | upload (written via `.cardlink-part`, then renamed) |
| POST | `/api/mkdir` · `/api/rm` · `/api/mv` | `{"path"}` · `{"path"}` · `{"from", "to"}` |

Key codes are Linux input event codes (`linux/input-event-codes.h`).

---

## Resource usage

Measured on a Cardputer Zero (4 cores, 446 MB RAM, Debian) with server 1.5.1 while two clients were streaming:

| | `cardlink` service | `cardlink-drm` helper |
|---|---|---|
| Memory (RSS) | ~14–18 MB | ~9–13 MB |
| CPU while streaming | ~2 % of one core | ~3–5 % of one core |
| CPU with no client connected | ~0 | ~0 |

* About **30 MB of RAM** in total – the main cost of keeping CardLink running all the time.
* While somebody watches, roughly 1–2 % of the whole CPU. With no viewer the capture thread stops completely; the server only waits for connections.
* Network: only changed row bands are sent, zlib-compressed – almost nothing for a still screen, more for games or scrolling. The frame rate can be lowered with `fps`.

## Tested with

Only what is listed here has actually been tested – other setups may work, but have not been tried:

* **Cardputer Zero** with the stock Linux image (service, DRM helper, special characters via the device keymap), with Kali Linux (panel framebuffer detected automatically) and with Gh0st OS
* **Android tablet** (real device) and the Android 15 emulator
* **PC:** Linux with the menu entry (Google Chrome), including several addresses; Windows with the graphical installer `CardLink-Setup.exe` 1.5 and the PowerShell launcher (`Install-CardLink.cmd`). The multi-address start page of installer 1.6 was tested in Chrome, not yet on a Windows PC.
* **M5Stack Tab5** with ESP32-P4 chip revision v1.0, GT911 touch, with and without the Tab5 Keyboard

Not tested yet: macOS, Tab5 units with chip revision v3.x.

## Project layout

```
server/     cardlink.py (service), cardlink-web.html (PC interface), cardlink-drm.py (DRM helper), install scripts
android/    Android app (Kotlin, no external libraries)
tab5/       Tab5 firmware (ESP-IDF, C++)
pc/linux/   desktop entry installer
pc/windows/ Windows installer (NSIS) and PowerShell alternative
```

## Limitations

* No audio.
* No encryption (HTTP) – keep it in your LAN or VPN.
* Umlauts and other non-ASCII characters cannot be typed (the Cardputer keyboard has no such keys).
* The Tab5 firmware has no file transfer yet.

## Credits

* [M5Unified](https://github.com/m5stack/M5Unified) / [M5GFX](https://github.com/m5stack/M5GFX) (MIT) – display, touch and power on the Tab5
* [ESP-IDF](https://github.com/espressif/esp-idf) and [ESP-Hosted](https://github.com/espressif/esp-hosted-mcu) (Apache-2.0) – Wi-Fi via the ESP32-C6
* The Tab5 Keyboard register protocol follows M5Stack's [Tab5 Keyboard demo](https://github.com/m5stack/M5Tab5-Keyboard-UserDemo)
* Written with [Claude](https://claude.ai) by Anthropic

## License

CardLink is free software under the **GNU General Public License v3.0** – see [LICENSE](LICENSE).

---

<a name="deutsch"></a>
## Deutsch

**Den M5Stack Cardputer Zero sehen, bedienen und Dateien austauschen – von Android, vom PC (Linux, Windows) oder von einem M5Stack Tab5.**

CardLink zeigt den Bildschirm des Cardputer Zero live, leitet die Tastatur weiter (Tasten lassen sich auch *halten*, z. B. „Esc halten“ zum Verlassen einer App) und überträgt Dateien in beide Richtungen. Auf dem Cardputer läuft ein kleiner Python-Dienst, mit dem sich mehrere Clients über das lokale Netz verbinden.

### Warum es das gibt

Ich wollte meinen Cardputer Zero aus der Ferne steuern: den winzigen 320×170-Bildschirm groß sehen, auf einer richtigen Tastatur tippen und Dateien rüberschieben, ohne die SD-Karte herauszunehmen. CardLink begann als Android-App für mein Tablet. Dazu kamen eine PC-Version für Linux und Windows (mit Installer) und eine Firmware für den M5Stack Tab5 mit seiner Tastatur.

Das ganze Projekt ist zusammen mit **[Claude](https://claude.ai)** entstanden (KI-Assistent von Anthropic, über Claude Code). Ich habe beschrieben, was ich möchte, und jeden Schritt auf meinen eigenen Geräten getestet. Claude hat den Code geschrieben und Fehler gesucht, von der DRM-Bildschirmaufnahme auf dem Cardputer bis zur Tab5-Firmware.

### Funktionen

| | Android-App | PC (Linux / Windows) | M5Stack Tab5 |
|---|:---:|:---:|:---:|
| Live-Bild (~15 fps, pixelgenaue Skalierung) | ✅ | ✅ | ✅ (4× quer / 2× hoch) |
| Zeigt auch Apps mit KMS/DRM (z. B. SDL-Spiele) | ✅ | ✅ | ✅ |
| Tastatur, Tasten lassen sich **halten** | ✅ Hardware + Bildschirm | ✅ | ✅ Tab5 Keyboard + Bildschirm |
| Ganze Texte tippen | ✅ | ✅ | – |
| Dateimanager: hochladen, herunterladen, umbenennen, löschen | ✅ | ✅ (Drag & Drop) | – |
| „An Cardputer senden“ aus jeder App | ✅ | – | – |
| Bildschirmfoto | ✅ | ✅ | – |
| Deutsch / Englisch | ✅ | ✅ | ✅ |

Sonderzeichen werden mit den Tastencodes des Cardputers selbst gesendet (aus seiner Tastaturbelegung gelesen). `! @ # - + = ; : …` kommen deshalb genau so an, als wären sie am Gerät getippt.

### So funktioniert es

```
┌──────────────── Cardputer Zero (Linux) ────────────────┐
│                                                        │
│  cardlink-drm  (root, abgeschottet, optional)          │
│    liest das angezeigte Bild über DRM/KMS              │
│        │ Unix-Socket /run/cardlink/drm.sock            │
│        ▼                                               │
│  cardlink.py  (Benutzerdienst, Port 8822)              │
│    • Bildstrom (nur geänderte Zeilen, zlib)            │
│    • Tasten in die eingebaute Tastatur einspeisen      │
│    • Dateizugriff im Home-Verzeichnis                  │
│    • liefert die PC-Oberfläche unter /                 │
└──────────────▲───────────────▲──────────────▲──────────┘
               │ HTTP + Token  │              │
        Android-App   PC (Linux/Windows)  Tab5-Firmware
```

* **Bild:** Der Helfer `cardlink-drm` liest den Puffer, der tatsächlich auf dem Display ist. Dadurch sind auch Apps sichtbar, die direkt KMS/DRM benutzen. Ohne den Helfer nimmt CardLink den Framebuffer des Displays (nur Launcher und Framebuffer-Apps).
* **Tasten** werden direkt in das Tastatur-Eingabegerät des Cardputers geschrieben. Drücken und Loslassen werden getrennt gesendet, deshalb funktioniert das Halten. Verschwindet ein Client, wird eine gehaltene Taste nach 30 s automatisch losgelassen.
* **Sicherheit:** Jede Anfrage braucht ein Token (beim ersten Start erzeugt, gespeichert in `~/.config/cardlink/token`). Die Verbindung ist unverschlüsseltes HTTP. Nur im Heimnetz oder über ein VPN wie Tailscale verwenden, nicht im offenen Internet.

### 1. Dienst auf dem Cardputer Zero installieren

Voraussetzungen: das Linux-Image des Cardputer Zero mit Python 3 (nur Standardbibliothek), dein Benutzer in den Gruppen `video` und `input` (beim Standardbenutzer ist das schon so).

Entweder `CardLink-Server-<Version>.tar.gz` aus den [Releases](../../releases) laden oder den Ordner `server` aus diesem Repository nehmen:

```sh
# am PC – Release-Archiv …
scp CardLink-Server-<Version>.tar.gz cardputer:
ssh cardputer 'tar xzf CardLink-Server-*.tar.gz && mv cardlink-server-* cardlink-server'
# … oder aus einem Klon dieses Repositorys
scp -r server cardputer:cardlink-server
# auf dem Cardputer
cd ~/cardlink-server
sh install.sh
```

`install.sh` kopiert den Dienst nach `~/.local/lib/cardlink`, startet ihn als systemd-Benutzerdienst und zeigt die **Adresse** und das **Token** an, die du in den Clients brauchst.

**Optional, empfohlen:** Damit auch Apps mit KMS/DRM (viele SDL2-Spiele) im Bild erscheinen, den kleinen Root-Helfer installieren:

```sh
sudo sh install-drm.sh
```

Er läuft von systemd abgeschottet (nur die DRM-Geräte, kein Netzwerk, nur `CAP_SYS_ADMIN`) und gibt die DRM-Master-Rolle sofort wieder ab, damit andere Apps das Display weiterhin übernehmen können. Entfernen mit `sudo systemctl disable --now cardlink-drm && sudo rm /etc/systemd/system/cardlink-drm.service && sudo rm -r /usr/local/lib/cardlink`.

Nützliche Befehle auf dem Cardputer:

```sh
cat ~/.config/cardlink/token                      # Token anzeigen
systemctl --user status cardlink                   # Status
rm ~/.config/cardlink/token && systemctl --user restart cardlink   # neues Token
```

Von Android geteilte Dateien landen in `~/Tablet`.

### 2. Clients

#### Android (10 oder neuer)

Die APK aus den [Releases](../../releases) installieren oder selbst bauen (siehe unten). Beim ersten Start Adresse, Port (`8822`) und Token eintragen.

* **Reiter Bildschirm:** Auf das Bild tippen öffnet die Bildschirmtastatur, oder eine Hardware-Tastatur benutzen. Die Tastenleiste hält eine Taste, solange der Finger darauf liegt. Shift/Strg/Alt rasten für die nächste Taste ein.
* **Reiter Dateien:** durchsuchen, herunterladen nach `Download/Cardputer`, hochladen, lange drücken zum Umbenennen/Löschen.
* **Teilen-Menü:** „An Cardputer senden“ in jeder App.
* **Einstellungen:** Verbindung, weiche Skalierung, Sprache (automatisch / Deutsch / English).

#### PC (Linux / Windows)

<p align="center">
  <img src="docs/images/pc-linux-screen.png" alt="CardLink unter Linux mit dem Sperrbildschirm des Cardputers" width="49%">
  <img src="docs/images/pc-linux-launcher.png" alt="CardLink unter Linux mit dem Cardputer-Launcher" width="49%">
</p>

*CardLink unter Linux: Live-Bild, Tastenleiste, Texteingabe und Screenshot-Knopf.*

Die PC-Version ist ein App-Fenster mit Bild, Tastenleiste und Dateimanager. Sie wird vom Cardputer selbst ausgeliefert, es gibt also nichts zu bauen. Man installiert nur einen Starter:

* **Windows:** **`CardLink-Setup.exe`** aus den [Releases](../../releases) ausführen (keine Adminrechte nötig; fragt nach Adresse(n) und Token; deinstallieren über *Einstellungen → Apps*). Mehrere Adressen lassen sich mit Leerzeichen getrennt eintragen. Die Verknüpfung öffnet eine kleine Startseite, die den ersten Cardputer öffnet, der antwortet. Startmenü → *CardLink – Adresse ändern* bearbeitet die Liste. Windows SmartScreen kann warnen, weil der Installer nicht signiert ist: *Weitere Informationen → Trotzdem ausführen*. Alternativ `pc/windows/Install-CardLink.cmd` doppelklicken.
* **Linux:** `sh pc/linux/install-cardlink.sh` fügt „CardLink“ ins Anwendungsmenü ein. Mehrere Adressen lassen sich speichern (z. B. `sh pc/linux/install-cardlink.sh "192.168.1.50 192.168.1.51" TOKEN` für verschiedene SD-Karten oder Systeme). Der Starter öffnet die erste, die antwortet. Rechtsklick auf den Menüeintrag → *Adresse ändern…* fügt eine hinzu, ändert oder entfernt sie (`-Adresse` entfernt). Die Einstellungen liegen in `~/.config/cardlink-pc/config`.

Der Starter öffnet CardLink in einem eigenen Fenster mit Edge oder Chrome (Linux: Chrome, Chromium, Brave oder Edge), einer davon muss installiert sein.

* Ins Bild klicken und tippen – Sondertasten lassen sich halten.
* Dateien zum Hochladen auf den Reiter *Dateien* ziehen.
* „DE/EN“ oben rechts wechselt die Sprache, das Zahnrad ändert das Token.

#### M5Stack Tab5

<p align="center">
  <img src="docs/images/tab5-landscape-keyboard.jpg" alt="Tab5 mit Tab5 Keyboard im Querformat, zeigt den Cardputer-Bildschirm" height="330">
  <img src="docs/images/tab5-portrait.jpg" alt="Tab5 im Hochformat mit Bildschirmtastatur" height="330">
  <img src="docs/images/tab5-portrait-launcher.jpg" alt="Tab5 im Hochformat mit dem Cardputer-Launcher" height="330">
</p>

*Links: mit Tab5 Keyboard (Querformat). Mitte und rechts: ohne Tastatur (Hochformat, Bildschirmtastatur).*

Firmware für den [M5Stack Tab5](https://docs.m5stack.com/en/core/Tab5) (ESP32-P4), optional mit dem [Tab5 Keyboard](https://docs.m5stack.com/en/tab5/Tab5_Keyboard).

* **Mit Tab5 Keyboard:** Querformat, das Cardputer-Bild füllt das Display (4×). Alles wird über die Tastatur bedient:
  * Tasten lassen sich halten; **Aa / Ctrl / Alt / Sym** wirken, solange sie gehalten werden, oder rasten nach kurzem Tippen für die nächste Taste ein
  * **Sym + 1…0** = F1–F10, **Sym + Pfeile** = Bild auf / Bild ab / Pos1 / Ende, **Sym + BS** = Entf
  * **Sym + Esc** öffnet das Menü (WLAN, Verbindung, um 180° drehen, Sprache)
  * LEDs der Tastatur: grün verbunden, gelb verbindet, rot Fehler, blau kein WLAN
* **Ohne Tastatur:** Hochformat mit Bildschirmtastatur; oben rechts auf *Menü* tippen.
* Ein- oder Ausstecken der Tastatur schaltet das Layout automatisch um.
* **Akku:** Die Statusleiste zeigt den Ladestand des Tab5 (aus der Spannung geschätzt), beim Laden mit Blitz; ab 30 % gelb, ab 15 % rot.
* **An-Knopf:** Kurz drücken schaltet Bild, Tastatur-LEDs und WLAN aus, der nächste Druck wieder an. (Der Knopf startet die Platine tatsächlich neu – die Firmware merkt sich den Zustand im RTC.) Doppelt drücken schaltet den Tab5 ganz aus.

Beim ersten Start das WLAN wählen, dann Passwort, Adresse und Token eingeben.

> ⚠️ Flashen ersetzt die Werks-Firmware des Tab5. Vorher sichern:
> `esptool.py --chip esp32p4 -p /dev/ttyACM0 read_flash 0 0x1000000 tab5-factory.bin`
> (zurückspielen mit `write_flash 0 tab5-factory.bin` oder mit M5Burner).

Ein Release-Image flashen mit
`esptool.py --chip esp32p4 -p /dev/ttyACM0 write_flash 0 CardLink-Tab5-<Version>.bin` oder selbst bauen (unten). Auf die Chip-Revision achten (siehe unten).

### 3. Aus dem Quellcode bauen

#### Android-App

Voraussetzungen: JDK 17, Android SDK (API 35).

```sh
cd android
echo "sdk.dir=$HOME/Android/Sdk" > local.properties   # Pfad zu deinem SDK
./gradlew assembleRelease
# -> app/build/outputs/apk/release/app-release.apk
```

Ohne weitere Einrichtung wird die APK mit deinem lokalen Debug-Schlüssel signiert, das reicht zum Installieren von Hand. Für einen eigenen Release-Schlüssel `android/keystore.properties` anlegen (niemals committen):

```properties
storeFile=/pfad/zu/release.jks
storePassword=...
keyAlias=cardlink
keyPassword=...
```

Updates müssen immer mit demselben Schlüssel signiert sein wie die installierte App.

#### Tab5-Firmware

Voraussetzungen: [ESP-IDF 5.5](https://docs.espressif.com/projects/esp-idf/en/stable/esp32p4/get-started/) mit dem Ziel `esp32p4`. Die Komponenten (M5Unified, M5GFX, esp_hosted, esp_wifi_remote) werden automatisch geladen; `dependencies.lock` legt die getesteten Versionen fest.

```sh
cd tab5
. $IDF_PATH/export.sh
idf.py set-target esp32p4      # nur einmal
./flash.sh                      # bauen, flashen, seriellen Monitor öffnen
```

**Chip-Revision:** Die Standardkonfiguration ist für ESP32-P4 **Revision v1.x** (die hat mein Tab5 – neuere Geräte können v3.x haben). Prüfen mit `esptool.py --chip esp32p4 chip_id`. Für einen **v3.x**-Chip die beiden Zeilen `CONFIG_ESP32P4_SELECTS_REV_LESS_V3` / `CONFIG_ESP32P4_REV_MIN_100` aus `sdkconfig.defaults` entfernen, `sdkconfig` löschen und neu bauen. Eine für die falsche Revision gebaute Firmware startet nicht.

Das WLAN läuft über den eingebauten ESP32-C6 per ESP-Hosted (SDIO, Pin-Vorgabe `ESP32P4_TAB5_C6_BOARD`). Das Tab5 Keyboard wird über I²C gelesen (Adresse `0x6D`, SDA G0, SCL G1).

#### Windows-Installer

Voraussetzungen: [NSIS 3](https://nsis.sourceforge.io) (`makensis`, für Linux und Windows erhältlich).

```sh
cd pc/windows
makensis -DVERSION=1.6.0 cardlink-installer.nsi    # -> CardLink-Setup.exe
```

### HTTP-API

Alle Anfragen brauchen den Header `X-Token: <Token>` (oder `?t=<Token>`). Fehlermeldungen richten sich nach `Accept-Language` / `?lang=` (Deutsch oder Englisch).

| Methode | Pfad | |
|---|---|---|
| GET | `/` | PC-Oberfläche (HTML, ohne Token) |
| GET | `/api/info` | Name, Version, Auflösung, Home, Eingangsordner, Bildquelle |
| GET | `/api/stream?fps=15` | Pakete: 12-Byte-Kopf `>HHHHI` (y, Zeilen, Breite, Höhe, Länge) + zlib(RGB565-Zeilen); Zeilen = 0 ist ein Lebenszeichen (alle 2 s) |
| POST | `/api/key` | `{"code": 28, "mods": [42]}` tippen · `{"char": "!", "mods": []}` · `{"code": 1, "value": 1}` / `"value": 0` drücken / loslassen |
| POST | `/api/text` | `{"text": "..."}` – Zeichen, die der Cardputer nicht tippen kann (z. B. Umlaute), werden übersprungen |
| GET | `/api/ls?path=` · `/api/get?path=` | Ordner auflisten · Datei herunterladen |
| PUT | `/api/put?path=[&overwrite=1]` | hochladen (wird als `.cardlink-part` geschrieben, dann umbenannt) |
| POST | `/api/mkdir` · `/api/rm` · `/api/mv` | `{"path"}` · `{"path"}` · `{"from", "to"}` |

Tastencodes sind Linux-Input-Event-Codes (`linux/input-event-codes.h`).

### Ressourcenbedarf

Gemessen auf einem Cardputer Zero (4 Kerne, 446 MB RAM, Debian) mit Server 1.5.1, während zwei Clients das Bild empfingen:

| | Dienst `cardlink` | Helfer `cardlink-drm` |
|---|---|---|
| Arbeitsspeicher (RSS) | ~14–18 MB | ~9–13 MB |
| CPU beim Streamen | ~2 % eines Kerns | ~3–5 % eines Kerns |
| CPU ohne verbundenen Client | ~0 | ~0 |

* Zusammen etwa **30 MB Arbeitsspeicher** – das ist der eigentliche Preis, wenn CardLink dauerhaft läuft.
* Solange jemand zuschaut, rund 1–2 % der gesamten CPU. Ohne Zuschauer hält der Aufnahme-Thread komplett an, der Server wartet nur auf Verbindungen.
* Netz: Gesendet werden nur geänderte Zeilenbänder, zlib-komprimiert – bei ruhigem Bild fast nichts, bei Spielen oder Scrollen mehr. Die Bildrate lässt sich mit `fps` senken.

### Getestet mit

Getestet ist nur, was hier steht – andere Konstellationen können funktionieren, wurden aber nicht ausprobiert:

* **Cardputer Zero** mit dem Standard-Linux-Image (Dienst, DRM-Helfer, Sonderzeichen über die Tastaturbelegung des Geräts), mit Kali Linux (Display-Framebuffer wird automatisch erkannt) und mit Gh0st OS
* **Android-Tablet** (echtes Gerät) und der Android-15-Emulator
* **PC:** Linux mit dem Menüeintrag (Google Chrome), auch mit mehreren Adressen; Windows mit dem grafischen Installer `CardLink-Setup.exe` 1.5 und dem PowerShell-Starter (`Install-CardLink.cmd`). Die Startseite mit mehreren Adressen aus Installer 1.6 wurde in Chrome getestet, noch nicht auf einem Windows-PC.
* **M5Stack Tab5** mit ESP32-P4 Chip-Revision v1.0, GT911-Touch, mit und ohne Tab5 Keyboard

Noch nicht getestet: macOS, Tab5-Geräte mit Chip-Revision v3.x.

### Aufbau des Projekts

```
server/     cardlink.py (Dienst), cardlink-web.html (PC-Oberfläche), cardlink-drm.py (DRM-Helfer), Installationsskripte
android/    Android-App (Kotlin, ohne externe Bibliotheken)
tab5/       Tab5-Firmware (ESP-IDF, C++)
pc/linux/   Installer für den Menüeintrag
pc/windows/ Windows-Installer (NSIS) und PowerShell-Alternative
```

### Einschränkungen

* Kein Ton.
* Keine Verschlüsselung (HTTP) – nur im Heimnetz oder VPN verwenden.
* Umlaute und andere Nicht-ASCII-Zeichen lassen sich nicht tippen (die Cardputer-Tastatur hat diese Tasten nicht).
* Die Tab5-Firmware kann noch keine Dateien übertragen.

### Danksagung

* [M5Unified](https://github.com/m5stack/M5Unified) / [M5GFX](https://github.com/m5stack/M5GFX) (MIT) – Display, Touch und Stromversorgung auf dem Tab5
* [ESP-IDF](https://github.com/espressif/esp-idf) und [ESP-Hosted](https://github.com/espressif/esp-hosted-mcu) (Apache-2.0) – WLAN über den ESP32-C6
* Das Registerprotokoll des Tab5 Keyboard folgt M5Stacks [Tab5-Keyboard-Demo](https://github.com/m5stack/M5Tab5-Keyboard-UserDemo)
* Geschrieben mit [Claude](https://claude.ai) von Anthropic

### Lizenz

CardLink ist freie Software unter der **GNU General Public License v3.0** – siehe [LICENSE](LICENSE).
