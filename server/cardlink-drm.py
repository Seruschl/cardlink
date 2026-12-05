#!/usr/bin/env python3
"""cardlink-drm – reads the image currently shown on the panel directly from DRM/KMS.

Runs as root (needs CAP_SYS_ADMIN so the kernel hands out buffer handles for GETFB2)
and serves the images over a Unix socket that only the group ``video`` may open.
This way CardLink also sees apps that draw via KMSDRM (e.g. SDL2 games) and bypass
/dev/fb0.

Protocol: the client sends one byte, the answer is
``>HHI`` (width, height, length) + RGB565 pixels (little endian), length 0 = no image.

Copyright (C) 2026 CardLink contributors – GPL-3.0-or-later
"""
import fcntl
import grp
import mmap
import os
import socket
import struct
import sys
import threading

import numpy as np

DRM_DEV = os.environ.get("CARDLINK_DRM", "/dev/dri/by-path/platform-3f204000.spi-cs-0-card")
SOCK = os.environ.get("CARDLINK_DRM_SOCK", "/run/cardlink/drm.sock")
VERSION = "1.0.0"


def _IOC(d, t, nr, size):
    return (d << 30) | (size << 16) | (t << 8) | nr


def IOWR(nr, size, t=0x64):
    return _IOC(3, t, nr, size)


def IOW(nr, size, t=0x64):
    return _IOC(1, t, nr, size)


# drm.h / drm_mode.h
CARD_RES = struct.Struct("=QQQQ8I")                 # drm_mode_card_res, 64 bytes
CRTC = struct.Struct("=QIIIIIII68s")                # drm_mode_crtc, 104 bytes
FB2 = struct.Struct("=5I4I4I4I4x4Q")                # drm_mode_fb_cmd2, 104 bytes
MODEINFO_HV = struct.Struct("=I10H")                # start of drm_mode_modeinfo
GETRES = IOWR(0xA0, CARD_RES.size)
GETCRTC = IOWR(0xA1, CRTC.size)
GETFB2 = IOWR(0xCE, FB2.size)
GEM_CLOSE = IOW(0x09, 8)
PRIME_H2FD = IOWR(0x2D, 12)
MAP_DUMB = IOWR(0xB3, 16)
DROP_MASTER = _IOC(0, 0x64, 0x1F, 0)
DMABUF_SYNC = IOW(0x00, 8, t=ord("b"))
SYNC_READ, SYNC_START, SYNC_END = 1, 0, 4
O_CLOEXEC = os.O_CLOEXEC


def fourcc(s):
    return s[0] | s[1] << 8 | s[2] << 16 | s[3] << 24


FMT_RGB565 = fourcc(b"RG16")
FMT_XRGB8888 = fourcc(b"XR24")
FMT_ARGB8888 = fourcc(b"AR24")
FMT_XBGR8888 = fourcc(b"XB24")
FMT_ABGR8888 = fourcc(b"AB24")
FMT_RGB888 = fourcc(b"RG24")
FMT_BGR888 = fourcc(b"BG24")


class Drm:
    def __init__(self, path):
        self.fd = os.open(path, os.O_RDWR | O_CLOEXEC)
        self.lock = threading.Lock()
        # Whoever opens the panel card first automatically becomes DRM master. Give that up at once,
        # otherwise KMS apps cannot take over the display.
        try:
            fcntl.ioctl(self.fd, DROP_MASTER)
        except OSError:
            pass  # we were not master anyway

    def crtcs(self):
        buf = bytearray(CARD_RES.size)
        fcntl.ioctl(self.fd, GETRES, buf)
        n = CARD_RES.unpack(buf)[5]
        arr = bytearray(4 * max(n, 1))
        addr = _addr(arr)
        b = bytearray(CARD_RES.pack(0, addr, 0, 0, 0, n, 0, 0, 0, 0, 0, 0))
        fcntl.ioctl(self.fd, GETRES, b)
        return list(struct.unpack(f"={n}I", arr[:4 * n]))

    def crtc(self, cid):
        b = bytearray(CRTC.pack(0, 0, cid, 0, 0, 0, 0, 0, b"\0" * 68))
        fcntl.ioctl(self.fd, GETCRTC, b)
        _, _, _, fb_id, x, y, _, valid, mode = CRTC.unpack(b)
        hv = MODEINFO_HV.unpack(mode[:MODEINFO_HV.size])
        return fb_id, x, y, valid, hv[1], hv[6]  # hdisplay, vdisplay

    def fb2(self, fb_id):
        b = bytearray(FB2.size)
        struct.pack_into("=I", b, 0, fb_id)
        fcntl.ioctl(self.fd, GETFB2, b)
        v = FB2.unpack(b)
        return dict(width=v[1], height=v[2], format=v[3], handle=v[5], pitch=v[9],
                    offset=v[13], modifier=v[17])

    def close_handle(self, h):
        if h:
            try:
                fcntl.ioctl(self.fd, GEM_CLOSE, struct.pack("=II", h, 0))
            except OSError:
                pass

    def read_buffer(self, handle, length):
        """Read the buffer via dma-buf (PRIME) or dumb mmap."""
        try:
            b = bytearray(struct.pack("=IIi", handle, O_CLOEXEC, -1))
            fcntl.ioctl(self.fd, PRIME_H2FD, b)
            dfd = struct.unpack("=IIi", b)[2]
            try:
                m = mmap.mmap(dfd, length, mmap.MAP_SHARED, mmap.PROT_READ)
                try:
                    _sync(dfd, SYNC_START | SYNC_READ)
                    data = m[:length]
                    _sync(dfd, SYNC_END | SYNC_READ)
                    return data
                finally:
                    m.close()
            finally:
                os.close(dfd)
        except OSError:
            b = bytearray(struct.pack("=IIQ", handle, 0, 0))
            fcntl.ioctl(self.fd, MAP_DUMB, b)
            off = struct.unpack("=IIQ", b)[2]
            m = mmap.mmap(self.fd, length, mmap.MAP_SHARED, mmap.PROT_READ, offset=off)
            try:
                return m[:length]
            finally:
                m.close()

    def grab(self):
        """Current image as (w, h, RGB565 bytes) or None."""
        with self.lock:
            for cid in self.crtcs():
                fb_id, x, y, valid, hd, vd = self.crtc(cid)
                if fb_id and valid:
                    break
            else:
                return None
            info = self.fb2(fb_id)
            h = info["handle"]
            if not h:
                raise PermissionError("kernel returns no buffer handle (missing CAP_SYS_ADMIN?)")
            try:
                if info["modifier"] not in (0, 0xFFFFFFFFFFFFFF):  # linear buffers only
                    return None
                length = info["offset"] + info["pitch"] * info["height"]
                raw = self.read_buffer(h, length)
            finally:
                self.close_handle(h)
        w = min(hd or info["width"], info["width"] - x)
        hh = min(vd or info["height"], info["height"] - y)
        return convert(raw, info, x, y, w, hh)


def _addr(buf):
    import ctypes
    return ctypes.addressof((ctypes.c_char * len(buf)).from_buffer(buf))


def _sync(fd, flags):
    try:
        fcntl.ioctl(fd, DMABUF_SYNC, struct.pack("=Q", flags))
    except OSError:
        pass


def convert(raw, info, x, y, w, h):
    fmt, pitch, off = info["format"], info["pitch"], info["offset"]
    a = np.frombuffer(raw, dtype=np.uint8, count=pitch * info["height"], offset=off)
    a = a.reshape(info["height"], pitch)
    if fmt == FMT_RGB565:
        out = a[y:y + h, x * 2:(x + w) * 2]
        return w, h, np.ascontiguousarray(out).tobytes()
    if fmt in (FMT_XRGB8888, FMT_ARGB8888, FMT_XBGR8888, FMT_ABGR8888):
        px = a[y:y + h, x * 4:(x + w) * 4].reshape(h, w, 4)
        if fmt in (FMT_XRGB8888, FMT_ARGB8888):  # memory: B G R X
            b, g, r = px[..., 0], px[..., 1], px[..., 2]
        else:                                    # memory: R G B X
            r, g, b = px[..., 0], px[..., 1], px[..., 2]
    elif fmt in (FMT_RGB888, FMT_BGR888):
        px = a[y:y + h, x * 3:(x + w) * 3].reshape(h, w, 3)
        if fmt == FMT_RGB888:                    # memory: B G R
            b, g, r = px[..., 0], px[..., 1], px[..., 2]
        else:
            r, g, b = px[..., 0], px[..., 1], px[..., 2]
    else:
        return None
    v = ((r.astype(np.uint16) >> 3) << 11) | ((g.astype(np.uint16) >> 2) << 5) | (b.astype(np.uint16) >> 3)
    return w, h, v.astype("<u2").tobytes()


def serve(drm):
    os.makedirs(os.path.dirname(SOCK), exist_ok=True)
    try:
        os.unlink(SOCK)
    except FileNotFoundError:
        pass
    srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    srv.bind(SOCK)
    os.chown(SOCK, 0, grp.getgrnam("video").gr_gid)
    os.chmod(SOCK, 0o660)
    srv.listen(4)
    print(f"cardlink-drm {VERSION}: {DRM_DEV} -> {SOCK}", flush=True)

    def client(c):
        warned = False
        with c:
            while True:
                if not c.recv(1):
                    return
                try:
                    r = drm.grab()
                except OSError as e:
                    if not warned:
                        print("read failed:", e, flush=True)
                        warned = True
                    r = None
                if r is None:
                    c.sendall(struct.pack(">HHI", 0, 0, 0))
                else:
                    w, h, data = r
                    c.sendall(struct.pack(">HHI", w, h, len(data)) + data)

    while True:
        c, _ = srv.accept()
        threading.Thread(target=client, args=(c,), daemon=True).start()


def main():
    drm = Drm(DRM_DEV)
    if len(sys.argv) > 1 and sys.argv[1] == "--test":
        r = drm.grab()
        print("no image" if r is None else f"{r[0]}x{r[1]}, {len(r[2])} bytes")
        return
    serve(drm)


if __name__ == "__main__":
    main()
