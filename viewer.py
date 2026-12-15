import os
import sys
import re
import ssl
import html
import struct
import time
import platform
import socket
import threading
import urllib.request
import numpy as np
import pygame
import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM26"
W, H = 480, 320
SCALE = 2

MAGIC = b"\xAA\x55"
CMD_RECT_RLE  = 0x01
CMD_BEEP      = 0x02
CMD_HTTP_REQ  = 0x03
CMD_FILE_PULL = 0x04
CMD_WEB_GFX   = 0x05
CMD_PCM_AUDIO = 0x06

EVT_MOUSE_MOVE = 1
EVT_MOUSE_BTN  = 2
EVT_KEY        = 3
EVT_REFRESH    = 4
EVT_FILE_DROP  = 5
EVT_HTTP_DATA  = 6
EVT_HOST_INFO  = 7
EVT_WEB_IMG    = 8


def play_beep(freq: int, dur_ms: int) -> None:
    if freq <= 0 or dur_ms <= 0 or not pygame.mixer.get_init():
        return
    sr = 22050
    n = max(1, int(sr * dur_ms / 1000))
    t = np.arange(n, dtype=np.float32) / sr
    wave = (np.sign(np.sin(2.0 * np.pi * freq * t)) * 3500).astype(np.int16)
    stereo = np.column_stack((wave, wave))
    snd = pygame.sndarray.make_sound(stereo)
    snd.play()


def play_pcm(pcm_bytes: bytes, rate: int) -> None:
    if not pcm_bytes or not pygame.mixer.get_init():
        return
    samples = np.frombuffer(pcm_bytes, dtype=np.int16)
    if rate > 0 and rate != 22050 and len(samples) > 1:
        new_len = max(1, int(len(samples) * 22050 / rate))
        samples = np.interp(np.linspace(0, len(samples) - 1, new_len), np.arange(len(samples)), samples).astype(np.int16)
    stereo = np.column_stack((samples, samples))
    snd = pygame.sndarray.make_sound(stereo)
    ch = pygame.mixer.Channel(0)
    if ch.get_busy():
        ch.queue(snd)
    else:
        ch.play(snd)


def decode_rle_to_rgb888(data: bytes, expected_pixels: int) -> np.ndarray:
    pixels = np.empty(expected_pixels, dtype=np.uint16)
    out_i = 0
    in_i = 0
    n = len(data)
    while in_i < n and out_i < expected_pixels:
        hdr = data[in_i]
        in_i += 1
        if hdr >= 128:
            count = hdr - 128 + 2
            if in_i + 2 > n:
                break
            c = data[in_i] | (data[in_i + 1] << 8)
            in_i += 2
            end_i = min(out_i + count, expected_pixels)
            pixels[out_i:end_i] = c
            out_i = end_i
        else:
            count = hdr + 1
            for _ in range(count):
                if in_i + 2 > n or out_i >= expected_pixels:
                    break
                pixels[out_i] = data[in_i] | (data[in_i + 1] << 8)
                in_i += 2
                out_i += 1

    r = ((pixels >> 11) & 0x1F) << 3
    g = ((pixels >> 5) & 0x3F) << 2
    b = (pixels & 0x1F) << 3
    return np.stack([r, g, b], axis=-1).astype(np.uint8)


def send_event(ser: serial.Serial, evt_type: int, a: int, b: int, c: int) -> None:
    pkt = struct.pack("<BBBhHH", 0xAA, 0x55, evt_type, a, b, c)
    try:
        ser.write(pkt)
    except serial.SerialException:
        pass


def send_file(ser: serial.Serial, filepath: str) -> None:
    name = os.path.basename(filepath)[:22].encode("ascii", errors="ignore")
    with open(filepath, "rb") as f:
        data = f.read(1020)
    pkt = struct.pack("<BBBBH", 0xAA, 0x55, EVT_FILE_DROP, len(name), len(data)) + name + data
    try:
        ser.write(pkt)
        print(f"Uploaded {name.decode()} ({len(data)} B) -> /fs/")
    except serial.SerialException as e:
        print("Upload failed:", e)


def send_host_info(ser: serial.Serial) -> None:
    host = socket.gethostname()[:20]
    os_name = f"{platform.system()} {platform.release()}"[:24]
    info = f"{host} | {os_name}".encode("ascii", errors="ignore")[:60]
    pkt = struct.pack("<BBBB", 0xAA, 0x55, EVT_HOST_INFO, len(info)) + info
    try:
        ser.write(pkt)
    except serial.SerialException:
        pass


def fetch_url_worker(ser: serial.Serial, url: str) -> None:
    if not url.startswith(("http://", "https://")):
        url = "https://" + url
    try:
        try:
            import certifi
            ctx = ssl.create_default_context(cafile=certifi.where())
        except Exception:
            ctx = ssl._create_unverified_context()
        req = urllib.request.Request(url, headers={"User-Agent": "S3OS/1.0"})
        with urllib.request.urlopen(req, timeout=6, context=ctx) as resp:
            raw = resp.read(65536).decode("utf-8", errors="ignore")
        m_title = re.search(r"<title[^>]*>(.*?)</title>", raw, re.I | re.S)
        title = html.unescape(m_title.group(1)).strip() if m_title else url
        links = re.findall(r'<a[^>]+href=["\']([^"\'#]+)["\']', raw, flags=re.I)
        abs_links = []
        for lk in links:
            if lk.startswith(("http://", "https://")) and lk not in abs_links:
                abs_links.append(lk)
            if len(abs_links) >= 4:
                break
        cleaned = re.sub(r"<(script|style|head)[^>]*>.*?</\1>", " ", raw, flags=re.I | re.S)
        cleaned = re.sub(r"<(br|p|div|li|h[1-6]|tr)[^>]*>", "\n", cleaned, flags=re.I)
        cleaned = re.sub(r"<[^>]+>", " ", cleaned)
        cleaned = html.unescape(cleaned)
        lines = [re.sub(r"[ \t]+", " ", ln).strip() for ln in cleaned.splitlines()]
        body = "\n".join(ln for ln in lines if ln)
        link_sec = "\n".join(f"[{i+1}] {u}" for i, u in enumerate(abs_links))
        text = f"[{title}]\n{body}" + (f"\n---Links---\n{link_sec}" if link_sec else "")
        data = text.encode("ascii", errors="ignore")[:2000]
    except Exception as e:
        data = f"USB-Net Error: {e}".encode("ascii", errors="ignore")[:2000]
    pkt = struct.pack("<BBBH", 0xAA, 0x55, EVT_HTTP_DATA, len(data)) + data
    try:
        ser.write(pkt)
    except serial.SerialException:
        pass


def fetch_web_gfx_worker(ser: serial.Serial, url: str) -> None:
    import subprocess, tempfile
    from PIL import Image
    if not url.startswith(("http://", "https://")):
        url = "https://" + url
    edge = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
    tmp_png = os.path.join(tempfile.gettempdir(), "s3os_web_shot.png")
    try:
        subprocess.run(
            [edge, "--headless", "--disable-gpu", "--window-size=640,340",
             f"--screenshot={tmp_png}", url],
            timeout=10, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
        )
        im = Image.open(tmp_png).convert("RGB").resize((240, 128), Image.BILINEAR)
        arr = np.asarray(im, dtype=np.uint16)
        rgb565 = ((arr[:, :, 0] >> 3) << 11) | ((arr[:, :, 1] >> 2) << 5) | (arr[:, :, 2] >> 3)
        raw = rgb565.astype("<u2").tobytes()
        pkt = struct.pack("<BBBHH", 0xAA, 0x55, EVT_WEB_IMG, 240, 128) + raw
        for off in range(0, len(pkt), 1024):
            ser.write(pkt[off:off + 1024])
            time.sleep(0.002)
    except Exception as e:
        print("WebGfx error:", e)


def open_serial_clean(port: str) -> serial.Serial:
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = 921600
    ser.timeout = 0.05
    ser.rtscts = False
    ser.dsrdtr = False
    ser.dtr = False
    ser.rts = False
    ser.open()
    return ser


def reader_thread(ser: serial.Serial, fb_rgb: np.ndarray, lock: threading.Lock,
                  stats: dict, stop_flag: threading.Event) -> None:
    buf = bytearray()
    while not stop_flag.is_set():
        try:
            chunk = ser.read(4096)
        except serial.SerialException:
            break
        if chunk:
            buf.extend(chunk)
        else:
            continue

        while True:
            idx = buf.find(MAGIC)
            if idx < 0:
                if len(buf) > 1:
                    del buf[:-1]
                break
            if idx > 0:
                del buf[:idx]
            if len(buf) < 9:
                break

            cmd = buf[2]
            if cmd == CMD_BEEP:
                if buf[7] == 0x55 and buf[8] == 0xAA:
                    freq, dur = struct.unpack_from("<HH", buf, 3)
                    del buf[:9]
                    play_beep(freq, dur)
                else:
                    del buf[:2]
                continue

            if cmd == CMD_HTTP_REQ:
                if len(buf) < 5:
                    break
                ulen = struct.unpack_from("<H", buf, 3)[0]
                if ulen > 200:
                    del buf[:2]
                    continue
                if len(buf) < 7 + ulen:
                    break
                if buf[5 + ulen] == 0x55 and buf[6 + ulen] == 0xAA:
                    url = bytes(buf[5:5 + ulen]).decode("ascii", errors="ignore")
                    del buf[:7 + ulen]
                    threading.Thread(target=fetch_url_worker, args=(ser, url), daemon=True).start()
                else:
                    del buf[:2]
                continue

            if cmd == CMD_WEB_GFX:
                if len(buf) < 5:
                    break
                ulen = struct.unpack_from("<H", buf, 3)[0]
                if ulen > 200:
                    del buf[:2]
                    continue
                if len(buf) < 7 + ulen:
                    break
                if buf[5 + ulen] == 0x55 and buf[6 + ulen] == 0xAA:
                    url = bytes(buf[5:5 + ulen]).decode("ascii", errors="ignore")
                    del buf[:7 + ulen]
                    threading.Thread(target=fetch_web_gfx_worker, args=(ser, url), daemon=True).start()
                else:
                    del buf[:2]
                continue

            if cmd == CMD_FILE_PULL:
                if len(buf) < 6:
                    break
                nlen = buf[3]
                dlen = struct.unpack_from("<H", buf, 4)[0]
                if nlen > 24 or dlen > 1024:
                    del buf[:2]
                    continue
                total_p = 8 + nlen + dlen
                if len(buf) < total_p:
                    break
                if buf[6 + nlen + dlen] == 0x55 and buf[7 + nlen + dlen] == 0xAA:
                    fname = bytes(buf[6:6 + nlen]).decode("ascii", errors="ignore")
                    fdata = bytes(buf[6 + nlen:6 + nlen + dlen])
                    del buf[:total_p]
                    os.makedirs("downloads", exist_ok=True)
                    outp = os.path.join("downloads", os.path.basename(fname))
                    with open(outp, "wb") as f:
                        f.write(fdata)
                    print(f"Pulled /fs/{fname} ({dlen} B) -> {outp}")
                else:
                    del buf[:2]
                continue

            if cmd == CMD_PCM_AUDIO:
                if len(buf) < 7:
                    break
                rate, blen = struct.unpack_from("<HH", buf, 3)
                if blen > 2048:
                    del buf[:2]
                    continue
                if len(buf) < 9 + blen:
                    break
                if buf[7 + blen] == 0x55 and buf[8 + blen] == 0xAA:
                    pcm = bytes(buf[7:7 + blen])
                    del buf[:9 + blen]
                    play_pcm(pcm, rate)
                else:
                    del buf[:2]
                continue

            if cmd != CMD_RECT_RLE or len(buf) < 15:
                if cmd != CMD_RECT_RLE:
                    del buf[:2]
                break

            x, y, w, h, rle_len = struct.unpack_from("<HHHHI", buf, 3)
            if w == 0 or h == 0 or x + w > W or y + h > H or rle_len > 200000:
                del buf[:2]
                continue

            total_pkt = 17 + rle_len
            if len(buf) < total_pkt:
                break
            if buf[15 + rle_len] != 0x55 or buf[16 + rle_len] != 0xAA:
                del buf[:2]
                continue

            payload = bytes(buf[15:15 + rle_len])
            del buf[:total_pkt]

            rgb = decode_rle_to_rgb888(payload, w * h).reshape((h, w, 3))
            with lock:
                fb_rgb[y:y + h, x:x + w] = rgb
                stats["dirty"] = True
                stats["frames"] += 1
                stats["bytes"] += total_pkt


def wifi_reader_thread(base_url: str, fb_rgb: np.ndarray, lock: threading.Lock,
                       stats: dict, stop_flag: threading.Event) -> None:
    while not stop_flag.is_set():
        try:
            raw = urllib.request.urlopen(f"{base_url}/fb", timeout=2).read()
            if len(raw) == W * H * 2:
                px = np.frombuffer(raw, dtype=np.uint16).reshape((H, W))
                r = ((px >> 11) & 0x1F) << 3
                g = ((px >> 5) & 0x3F) << 2
                b = (px & 0x1F) << 3
                rgb = np.stack([r, g, b], axis=-1).astype(np.uint8)
                with lock:
                    fb_rgb[:] = rgb
                    stats["dirty"] = True
        except Exception:
            time.sleep(0.2)
        time.sleep(0.08)


def main() -> None:
    is_wifi = PORT.count(".") == 3
    base_url = f"http://{PORT}"
    ser = None
    if is_wifi:
        print(f"Connecting wirelessly to S3OS at {base_url}...")
    else:
        print(f"Connecting to S3OS on {PORT} (drop .txt/.bas files onto window to upload)...")
        ser = open_serial_clean(PORT)
        time.sleep(0.1)

    pygame.mixer.pre_init(22050, -16, 2, 512)
    pygame.init()
    screen = pygame.display.set_mode((W * SCALE, H * SCALE))
    pygame.display.set_caption(f"S3OS Wireless ({PORT})" if is_wifi else f"S3OS Virtual Monitor ({PORT} - {W}x{H})")
    surf = pygame.Surface((W, H))

    fb_rgb = np.zeros((H, W, 3), dtype=np.uint8)
    lock = threading.Lock()
    stats = {"dirty": False, "frames": 0, "bytes": 0}
    stop_flag = threading.Event()

    if is_wifi:
        t = threading.Thread(target=wifi_reader_thread, args=(base_url, fb_rgb, lock, stats, stop_flag), daemon=True)
        t.start()
    else:
        t = threading.Thread(target=reader_thread, args=(ser, fb_rgb, lock, stats, stop_flag), daemon=True)
        t.start()
        send_event(ser, EVT_REFRESH, 0, 0, 0)
        send_host_info(ser)

    clock = pygame.time.Clock()
    btn_mask = 0
    running = True
    while running:
        for ev in pygame.event.get():
            if ev.type == pygame.QUIT:
                running = False
            elif ev.type == pygame.DROPFILE and not is_wifi:
                send_file(ser, ev.file)
            elif ev.type == pygame.MOUSEMOTION and not is_wifi:
                mx = max(0, min(W - 1, ev.pos[0] // SCALE))
                my = max(0, min(H - 1, ev.pos[1] // SCALE))
                send_event(ser, EVT_MOUSE_MOVE, mx, my, btn_mask)
            elif ev.type == pygame.MOUSEBUTTONDOWN:
                mx = max(0, min(W - 1, ev.pos[0] // SCALE))
                my = max(0, min(H - 1, ev.pos[1] // SCALE))
                if is_wifi:
                    threading.Thread(
                        target=lambda x=mx, y=my: urllib.request.urlopen(f"{base_url}/click?x={x}&y={y}", timeout=1).read(),
                        daemon=True,
                    ).start()
                else:
                    if ev.button == 1: btn_mask |= 1
                    elif ev.button == 3: btn_mask |= 2
                    send_event(ser, EVT_MOUSE_BTN, mx, my, btn_mask)
            elif ev.type == pygame.MOUSEBUTTONUP and not is_wifi:
                mx = max(0, min(W - 1, ev.pos[0] // SCALE))
                my = max(0, min(H - 1, ev.pos[1] // SCALE))
                if ev.button == 1: btn_mask &= ~1
                elif ev.button == 3: btn_mask &= ~2
                send_event(ser, EVT_MOUSE_BTN, mx, my, btn_mask)
            elif ev.type == pygame.KEYDOWN and not is_wifi:
                if ev.key == pygame.K_RETURN: send_event(ser, EVT_KEY, 13, 0, 1)
                elif ev.key == pygame.K_BACKSPACE: send_event(ser, EVT_KEY, 8, 0, 1)
                elif ev.key == pygame.K_UP: send_event(ser, EVT_KEY, 0x11, 0, 1)
                elif ev.key == pygame.K_DOWN: send_event(ser, EVT_KEY, 0x12, 0, 1)
                elif ev.key == pygame.K_LEFT: send_event(ser, EVT_KEY, 0x13, 0, 1)
                elif ev.key == pygame.K_RIGHT: send_event(ser, EVT_KEY, 0x14, 0, 1)
                elif ev.key == pygame.K_ESCAPE: send_event(ser, EVT_KEY, 27, 0, 1)
                elif ev.unicode and len(ev.unicode) == 1:
                    code = ord(ev.unicode)
                    if 0x20 <= code <= 0x7E:
                        send_event(ser, EVT_KEY, code, 0, 1)

        with lock:
            if stats["dirty"]:
                pygame.surfarray.blit_array(surf, np.transpose(fb_rgb, (1, 0, 2)))
                stats["dirty"] = False
                pygame.transform.scale(surf, (W * SCALE, H * SCALE), screen)
                pygame.display.flip()

        clock.tick(60)

    stop_flag.set()
    if ser:
        ser.close()
    pygame.quit()


if __name__ == "__main__":
    main()
