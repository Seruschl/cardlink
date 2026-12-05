#!/usr/bin/env python3
"""CardLink – companion service for the M5Stack Cardputer Zero.

Provides over HTTP:
  * live image of the LCD (via the cardlink-drm helper or the panel framebuffer, RGB565) as a stream of changed row bands
  * key and text input (injected into the built-in keyboard)
  * file access (list, download, upload, folders, rename, delete)
  * browser interface at / (cardlink-web.html, served without token)

Python standard library only. Every request needs the token
(header ``X-Token`` or parameter ``t``) from ~/.config/cardlink/token.

Copyright (C) 2026 CardLink contributors – GPL-3.0-or-later
"""
import json
import os
import secrets
import shutil
import socket
import struct
import threading
import time
import urllib.parse
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

VERSION = "1.5.2"
PORT = int(os.environ.get("CARDLINK_PORT", "8822"))
def find_panel_fb():
    """Framebuffer of the built-in LCD: its number differs between images (fb0 on the
    stock image, fb1 on Kali), so look for the MIPI-DBI panel driver first."""
    try:
        for name in sorted(os.listdir("/sys/class/graphics")):
            try:
                with open(f"/sys/class/graphics/{name}/name") as f:
                    if "mipi-dbi" in f.read() and os.path.exists("/dev/" + name):
                        return "/dev/" + name
            except OSError:
                pass
    except OSError:
        pass
    for dev in ("/dev/fb_lcd", "/dev/fb0", "/dev/fb1"):
        if os.path.exists(dev):
            return dev
    return "/dev/fb0"


FB_DEV = os.environ.get("CARDLINK_FB") or find_panel_fb()
DRM_SOCK = os.environ.get("CARDLINK_DRM_SOCK", "/run/cardlink/drm.sock")
KBD_DEV = os.environ.get("CARDLINK_KBD", "/dev/input/by-path/platform-3f804000.i2c-event")
W, H, BPP = 320, 170, 2
STRIDE = W * BPP
FRAME_BYTES = STRIDE * H
HOME = os.path.expanduser("~")
CONF_DIR = os.path.join(HOME, ".config", "cardlink")
TOKEN_FILE = os.path.join(CONF_DIR, "token")
INBOX = os.path.join(HOME, "Tablet")
WEB_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "cardlink-web.html")

# --------------------------------------------------------------------------
# Token


def load_token():
    os.makedirs(CONF_DIR, exist_ok=True)
    if not os.path.exists(TOKEN_FILE):
        tok = secrets.token_urlsafe(9)
        with open(TOKEN_FILE, "w") as f:
            f.write(tok + "\n")
        os.chmod(TOKEN_FILE, 0o600)
    with open(TOKEN_FILE) as f:
        return f.read().strip()


TOKEN = load_token()

# --------------------------------------------------------------------------
# Framebuffer


def fb_geometry():
    """Read the resolution from sysfs (fallback 320x170)."""
    global W, H, STRIDE, FRAME_BYTES
    try:
        base = "/sys/class/graphics/" + os.path.basename(os.path.realpath(FB_DEV))
        with open(base + "/virtual_size") as f:
            w, h = (int(x) for x in f.read().strip().split(","))
        with open(base + "/stride") as f:
            stride = int(f.read().strip())
        W, H, STRIDE = w, h, stride
        FRAME_BYTES = STRIDE * H
    except OSError:
        pass


fb_geometry()


class FrameSource:
    """Reads the screen in its own thread while someone is watching."""

    def __init__(self):
        self.cond = threading.Condition()
        self.frame = b""
        self.seq = 0
        self.viewers = 0
        self.interval = 1 / 15
        self.thread = None
        self.source = "-"

    def _drm_connect(self):
        """Connection to the root helper cardlink-drm (also sees KMS apps)."""
        try:
            c = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            c.settimeout(2)
            c.connect(DRM_SOCK)
            return c
        except OSError:
            return None

    @staticmethod
    def _recv_exact(c, n):
        buf = bytearray()
        while len(buf) < n:
            chunk = c.recv(n - len(buf))
            if not chunk:
                raise ConnectionError("cardlink-drm hung up")
            buf += chunk
        return bytes(buf)

    def _grab_drm(self, c):
        c.sendall(b"F")
        w, h, n = struct.unpack(">HHI", self._recv_exact(c, 8))
        data = self._recv_exact(c, n) if n else b""
        if w == W and h == H and n == FRAME_BYTES and STRIDE == W * 2:
            return data
        return None  # no image or unexpected format -> fb0

    def _run(self):
        fd = os.open(FB_DEV, os.O_RDONLY)
        drm = self._drm_connect()
        next_try = time.monotonic() + 5
        self.source = "drm" if drm else "fb0"
        try:
            while True:
                with self.cond:
                    if self.viewers == 0:
                        self.thread = None
                        return
                t0 = time.monotonic()
                data = None
                if drm is None and t0 > next_try:
                    drm = self._drm_connect()
                    next_try = t0 + 5
                if drm is not None:
                    try:
                        data = self._grab_drm(drm)
                    except OSError:
                        drm.close()
                        drm = None
                if data is None:
                    data = os.pread(fd, FRAME_BYTES, 0)
                self.source = "drm" if drm else "fb0"
                if data != self.frame:
                    with self.cond:
                        self.frame = data
                        self.seq += 1
                        self.cond.notify_all()
                time.sleep(max(0.0, self.interval - (time.monotonic() - t0)))
        finally:
            os.close(fd)
            if drm is not None:
                drm.close()

    def attach(self):
        with self.cond:
            self.viewers += 1
            if self.thread is None:
                self.thread = threading.Thread(target=self._run, daemon=True)
                self.thread.start()

    def detach(self):
        with self.cond:
            self.viewers -= 1

    def wait(self, last_seq, timeout):
        with self.cond:
            if self.seq == last_seq:
                self.cond.wait(timeout)
            return self.seq, self.frame


FRAMES = FrameSource()


def changed_band(old, new):
    """First and last changed row (inclusive) or None."""
    if len(old) != len(new):
        return 0, H - 1
    top = None
    for y in range(H):
        a = y * STRIDE
        if old[a:a + STRIDE] != new[a:a + STRIDE]:
            top = y
            break
    if top is None:
        return None
    bottom = top
    for y in range(H - 1, top - 1, -1):
        a = y * STRIDE
        if old[a:a + STRIDE] != new[a:a + STRIDE]:
            bottom = y
            break
    return top, bottom


# --------------------------------------------------------------------------
# Keyboard

EV_SYN, EV_KEY = 0, 1
KEY_LEFTSHIFT, KEY_LEFTCTRL, KEY_LEFTALT = 42, 29, 56
EVENT_FMT = "llHHi"


def find_keyboard():
    if os.path.exists(KBD_DEV):
        return KBD_DEV
    try:
        with open("/proc/bus/input/devices") as f:
            blocks = f.read().split("\n\n")
        for b in blocks:
            if "tca8418" in b:
                for line in b.splitlines():
                    if line.startswith("H: Handlers="):
                        for h in line.split("=", 1)[1].split():
                            if h.startswith("event"):
                                return "/dev/input/" + h
    except OSError:
        pass
    return "/dev/input/event3"


def supported_keys(dev):
    try:
        name = os.path.basename(os.path.realpath(dev))
        with open(f"/sys/class/input/{name}/device/capabilities/key") as f:
            words = f.read().split()
        bits = 0
        for w in words:
            bits = (bits << 64) | int(w, 16)
        return {i for i in range(bits.bit_length()) if bits >> i & 1}
    except (OSError, ValueError):
        return set(range(1, 256))


KBD_PATH = find_keyboard()
KBD_KEYS = supported_keys(KBD_PATH)
_kbd_lock = threading.Lock()
_kbd_fd = None


def _emit(fd, typ, code, val):
    os.write(fd, struct.pack(EVENT_FMT, 0, 0, typ, code, val))


# Time of the last remote key, for launchers that toggle CardLink with an app
# (Gh0st): an Enter sent through CardLink must not switch CardLink itself off.
REMOTE_KEY_FILE = os.path.join(os.environ.get("XDG_RUNTIME_DIR") or "/tmp", "cardlink-remote-key")
_remote_key_mark = 0.0


def mark_remote_key():
    global _remote_key_mark
    now = time.monotonic()
    if now - _remote_key_mark < 0.3:
        return
    _remote_key_mark = now
    try:
        with open(REMOTE_KEY_FILE, "w") as f:
            f.write(str(time.time()))
    except OSError:
        pass


def key_events(seq):
    """seq: list of (code, value) or ('sleep', s)."""
    global _kbd_fd
    with _kbd_lock:
        if _kbd_fd is None:
            _kbd_fd = os.open(KBD_PATH, os.O_WRONLY)
        for code, val in seq:
            if code == "sleep":
                time.sleep(val)
                continue
            _emit(_kbd_fd, EV_KEY, code, val)
            _emit(_kbd_fd, EV_SYN, 0, 0)
    mark_remote_key()


# Held keys (value 1 without value 0) – safety net against stuck keys
# if a client loses the connection while holding a key.
HELD = {}
HOLD_LIMIT = 30.0


def key_state(code, value):
    with _kbd_lock:
        if value:
            HELD[code] = time.monotonic()
        else:
            HELD.pop(code, None)
    key_events([(code, value)])


def _hold_watchdog():
    while True:
        time.sleep(1)
        now = time.monotonic()
        with _kbd_lock:
            stale = [c for c, t in HELD.items() if now - t > HOLD_LIMIT]
        for c in stale:
            print(f"Key {c} held for {HOLD_LIMIT:.0f} s – released", flush=True)
            key_state(c, 0)


def tap(code, mods=(), hold=0.03):
    seq = [(m, 1) for m in mods] + [(code, 1), ("sleep", hold), (code, 0)]
    seq += [(m, 0) for m in reversed(mods)] + [("sleep", 0.012)]
    key_events(seq)


# US layout – character -> (keycode, shift)
_rows = {
    "1234567890": (2, "!@#$%^&*()"),
    "qwertyuiop": (16, "QWERTYUIOP"),
    "asdfghjkl": (30, "ASDFGHJKL"),
    "zxcvbnm": (44, "ZXCVBNM"),
}
CHARMAP = {}
for low, (start, up) in _rows.items():
    for i, ch in enumerate(low):
        CHARMAP[ch] = (start + i, False)
        CHARMAP[up[i]] = (start + i, True)
for ch, code, sh in [
    ("-", 12, False), ("_", 12, True), ("=", 13, False), ("+", 13, True),
    ("[", 26, False), ("{", 26, True), ("]", 27, False), ("}", 27, True),
    (";", 39, False), (":", 39, True), ("'", 40, False), ('"', 40, True),
    ("`", 41, False), ("~", 41, True), ("\\", 43, False), ("|", 43, True),
    (",", 51, False), ("<", 51, True), (".", 52, False), (">", 52, True),
    ("/", 53, False), ("?", 53, True), (" ", 57, False), ("\n", 28, False),
    ("\t", 15, False),
]:
    CHARMAP[ch] = (code, sh)
# Replace missing keys with keypad keys (only relevant without the Cardputer keymap)
FALLBACK = {12: 74, 13: 117}  # MINUS -> KPMINUS, EQUAL -> KPEQUAL
if 12 not in KBD_KEYS and "+" in CHARMAP:
    CHARMAP["+"] = (78, False)  # KPPLUS
if 55 in KBD_KEYS:
    CHARMAP["*"] = (55, False)

# The Cardputer Zero has only 40 keys. Every symbol gets its own key code, which the
# console keymap turns into the character (e.g. 26 = "!", 71 = "-"). Read that file and
# send symbols exactly like the built-in keyboard does.
KEYMAP_FILE = os.environ.get("CARDLINK_KEYMAP", "/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map")
_KEYSYMS = {
    "exclam": "!", "at": "@", "numbersign": "#", "dollar": "$", "percent": "%", "asciicircum": "^",
    "ampersand": "&", "asterisk": "*", "parenleft": "(", "parenright": ")", "asciitilde": "~",
    "grave": "`", "underscore": "_", "minus": "-", "plus": "+", "equal": "=", "bracketleft": "[",
    "bracketright": "]", "braceleft": "{", "braceright": "}", "semicolon": ";", "colon": ":",
    "apostrophe": "'", "quotedbl": '"', "less": "<", "greater": ">", "backslash": "\\", "bar": "|",
    "comma": ",", "period": ".", "slash": "/", "question": "?", "space": " ",
}


def load_device_keymap(path):
    """Parses lines like 'keycode 26 = exclam' and returns {character: code}."""
    found = {}
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                line = line.split("#", 1)[0].strip()
                parts = line.split()
                if len(parts) >= 4 and parts[0] == "keycode" and parts[2] == "=":
                    ch = _KEYSYMS.get(parts[3])
                    code = int(parts[1])
                    if ch and code in KBD_KEYS:
                        found[ch] = code
    except (OSError, ValueError):
        pass
    return found


DEVICE_KEYMAP = load_device_keymap(KEYMAP_FILE)
for _ch, _code in DEVICE_KEYMAP.items():
    CHARMAP[_ch] = (_code, False)


def type_text(text):
    skipped = 0
    for ch in text.replace("\r\n", "\n"):
        m = CHARMAP.get(ch)
        if not m:
            skipped += 1
            continue
        code, shift = m
        if code not in KBD_KEYS:
            code = FALLBACK.get(code, code)
            if code not in KBD_KEYS:
                skipped += 1
                continue
        tap(code, (KEY_LEFTSHIFT,) if shift else ())
    return skipped


# --------------------------------------------------------------------------
# Files


def resolve(p):
    if not p:
        return HOME
    p = os.path.expanduser(p)
    if not os.path.isabs(p):
        p = os.path.join(HOME, p)
    return os.path.normpath(p)


def list_dir(path):
    out = []
    with os.scandir(path) as it:
        for e in it:
            try:
                st = e.stat(follow_symlinks=True)
                is_dir = e.is_dir(follow_symlinks=True)
            except OSError:
                st, is_dir = None, False
            out.append({
                "name": e.name,
                "dir": is_dir,
                "size": st.st_size if st and not is_dir else 0,
                "mtime": int(st.st_mtime) if st else 0,
                "link": e.is_symlink(),
            })
    out.sort(key=lambda x: (not x["dir"], x["name"].lower()))
    return out


# --------------------------------------------------------------------------
# HTTP


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "CardLink/" + VERSION

    def log_message(self, fmt, *args):  # keep the journal quiet
        if os.environ.get("CARDLINK_DEBUG"):
            super().log_message(fmt, *args)

    # -- Helpers ----------------------------------------------------------
    def _parse(self):
        u = urllib.parse.urlsplit(self.path)
        self.route = u.path
        self.q = {k: v[-1] for k, v in urllib.parse.parse_qs(u.query, keep_blank_values=True).items()}

    def _auth(self):
        tok = self.headers.get("X-Token") or self.q.get("t", "")
        if secrets.compare_digest(tok, TOKEN):
            return True
        self._json({"error": self._t("Token falsch", "Wrong token")}, 401)
        return False

    def _json(self, obj, code=200):
        body = json.dumps(obj, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _body(self):
        n = int(self.headers.get("Content-Length") or 0)
        return self.rfile.read(n) if n else b""

    def _err(self, e, code=400):
        self._json({"error": str(e)}, code)

    def _t(self, de, en):
        """German or English message, depending on ?lang= or Accept-Language (default: English)."""
        lang = (self.q.get("lang") or self.headers.get("Accept-Language") or "en").lower()
        return de if lang.startswith("de") else en

    # -- Routes -----------------------------------------------------------
    def do_GET(self):
        self._parse()
        if self.route in ("/", "/index.html"):  # browser interface, contains no secret
            self._page()
            return
        if not self._auth():
            return
        try:
            if self.route == "/api/info":
                self._json({
                    "name": socket.gethostname(), "version": VERSION,
                    "width": W, "height": H, "home": HOME, "inbox": INBOX,
                    "capture": "drm" if os.path.exists(DRM_SOCK) else "fb0",
                })
            elif self.route == "/api/stream":
                self._stream()
            elif self.route == "/api/ls":
                path = resolve(self.q.get("path"))
                self._json({"path": path, "entries": list_dir(path)})
            elif self.route == "/api/get":
                self._download(resolve(self.q.get("path")))
            else:
                self._err(self._t("unbekannt", "unknown"), 404)
        except (BrokenPipeError, ConnectionResetError):
            pass
        except PermissionError as e:
            self._err(e, 403)
        except FileNotFoundError as e:
            self._err(e, 404)
        except OSError as e:
            self._err(e, 500)

    def do_PUT(self):
        self._parse()
        if not self._auth():
            return
        try:
            if self.route == "/api/put":
                self._upload(resolve(self.q.get("path")))
            else:
                self._err(self._t("unbekannt", "unknown"), 404)
        except PermissionError as e:
            self._err(e, 403)
        except OSError as e:
            self._err(e, 500)

    def do_POST(self):
        self._parse()
        if not self._auth():
            return
        try:
            data = json.loads(self._body() or b"{}")
            r = self.route
            if r == "/api/key":
                mods = [int(m) for m in data.get("mods", [])]
                if "char" in data:  # character with modifiers, e.g. Ctrl+C
                    code, shift = CHARMAP[data["char"]]
                    if code not in KBD_KEYS:
                        code = FALLBACK.get(code, code)
                    if shift and KEY_LEFTSHIFT not in mods:
                        mods.append(KEY_LEFTSHIFT)
                else:
                    code = int(data["code"])
                if "value" in data:
                    key_state(code, 1 if int(data["value"]) else 0)
                else:
                    tap(code, mods, float(data.get("hold", 0.03)))
                self._json({"ok": True})
            elif r == "/api/text":
                skipped = type_text(data.get("text", ""))
                self._json({"ok": True, "skipped": skipped})
            elif r == "/api/mkdir":
                os.makedirs(resolve(data["path"]), exist_ok=True)
                self._json({"ok": True})
            elif r == "/api/rm":
                p = resolve(data["path"])
                if p in ("/", HOME):
                    raise PermissionError(self._t("Das lösche ich nicht: ", "Refusing to delete: ") + p)
                if os.path.isdir(p) and not os.path.islink(p):
                    shutil.rmtree(p)
                else:
                    os.remove(p)
                self._json({"ok": True})
            elif r == "/api/mv":
                src, dst = resolve(data["from"]), resolve(data["to"])
                if os.path.exists(dst):
                    raise FileExistsError(self._t("Ziel existiert schon: ", "Target already exists: ") + dst)
                os.rename(src, dst)
                self._json({"ok": True})
            else:
                self._err(self._t("unbekannt", "unknown"), 404)
        except (KeyError, ValueError) as e:
            self._err(self._t("Ungültige Anfrage: ", "Invalid request: ") + str(e))
        except PermissionError as e:
            self._err(e, 403)
        except FileNotFoundError as e:
            self._err(e, 404)
        except OSError as e:
            self._err(e, 500)

    def _page(self):
        try:
            with open(WEB_FILE, "rb") as f:
                body = f.read()
        except OSError:
            self._err(self._t("Weboberfläche fehlt: ", "Web interface missing: ") + WEB_FILE, 404)
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        self.wfile.write(body)

    # -- Image stream ------------------------------------------------------
    def _stream(self):
        """Binary stream. Each packet has a 12-byte header (big endian):
        u16 y, u16 rows, u16 width, u16 height, u32 len  + zlib(RGB565 rows).
        rows == 0 is a keep-alive without payload."""
        fps = min(30.0, max(1.0, float(self.q.get("fps", 15))))
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Connection", "close")
        self.end_headers()
        self.close_connection = True
        self.connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        FRAMES.interval = 1 / fps
        FRAMES.attach()
        try:
            last_seq, last = -1, b""
            last_send = 0.0
            while True:
                seq, frame = FRAMES.wait(last_seq, 2.0)
                now = time.monotonic()
                if seq == last_seq or not frame:
                    if now - last_send > 2:
                        self.wfile.write(struct.pack(">HHHHI", 0, 0, W, H, 0))
                        self.wfile.flush()
                        last_send = now
                    continue
                band = changed_band(last, frame)
                last_seq = seq
                if band is None:
                    continue
                top, bottom = band
                rows = bottom - top + 1
                payload = zlib.compress(frame[top * STRIDE:(bottom + 1) * STRIDE], 1)
                self.wfile.write(struct.pack(">HHHHI", top, rows, W, H, len(payload)) + payload)
                self.wfile.flush()
                last, last_send = frame, now
                # limit the frame rate
                time.sleep(max(0.0, 1 / fps - (time.monotonic() - now)))
        except (BrokenPipeError, ConnectionResetError, TimeoutError):
            pass
        finally:
            FRAMES.detach()

    # -- Files --------------------------------------------------------------
    def _download(self, path):
        size = os.path.getsize(path)
        with open(path, "rb") as f:
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(size))
            name = urllib.parse.quote(os.path.basename(path))
            self.send_header("Content-Disposition", f"attachment; filename*=UTF-8''{name}")
            self.end_headers()
            shutil.copyfileobj(f, self.wfile, 256 * 1024)

    def _upload(self, path):
        n = int(self.headers.get("Content-Length") or -1)
        if n < 0:
            self._err(self._t("Content-Length fehlt", "Content-Length missing"), 411)
            return
        if os.path.isdir(path):
            self._err(self._t("Ziel ist ein Ordner", "Target is a folder"), 409)
            return
        if os.path.exists(path) and self.q.get("overwrite") != "1":
            self._err(self._t("Datei existiert schon", "File already exists"), 409)
            # discard the rest of the request so the connection stays clean
            self.close_connection = True
            return
        os.makedirs(os.path.dirname(path), exist_ok=True)
        tmp = path + ".cardlink-part"
        try:
            with open(tmp, "wb") as f:
                left = n
                while left > 0:
                    chunk = self.rfile.read(min(left, 256 * 1024))
                    if not chunk:
                        raise ConnectionError("connection lost")
                    f.write(chunk)
                    left -= len(chunk)
            os.replace(tmp, path)
        except BaseException:
            try:
                os.remove(tmp)
            except OSError:
                pass
            raise
        self._json({"ok": True, "path": path, "size": n})


class Server(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def main():
    os.makedirs(INBOX, exist_ok=True)
    threading.Thread(target=_hold_watchdog, daemon=True).start()
    srv = Server(("0.0.0.0", PORT), Handler)
    print(f"CardLink {VERSION} on port {PORT}, keyboard {KBD_PATH}, screen {FB_DEV} {W}x{H}, "
          f"symbols from keymap: {len(DEVICE_KEYMAP)}", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()
