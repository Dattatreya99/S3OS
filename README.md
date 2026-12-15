# S3OS — Lightweight GUI Operating System for ESP32-S3

**S3OS** is a feature-rich, pure-C GUI operating system built on **ESP-IDF v5.5** for the **ESP32-S3-N16R8** (16 MB Flash, 8 MB Octal PSRAM, 240 MHz Dual-Core). It renders a **`480×320` RGB565** framebuffer in 8 MB PSRAM and streams delta-compressed, zero-division RLE updates to your laptop over USB-Serial/JTAG—or wirelessly over Wi-Fi—while also supporting physical SPI/RGB LCDs and I2C touchscreens (`hal_disp.c`).

## Screenshots (Live Hardware Captures)
| Doom Raycaster (`E1M1–E1M3`) | Render3D (`Luxo` & `Torus`) |
| :---: | :---: |
| ![Doom on S3OS](docs/doom.png) | ![Render3D Luxo](docs/render3d_luxo.png) |
| **Render3D Shaded Torus** | **Runtime JS Arcade (`breakout.js`)** |
| ![Render3D Torus](docs/render3d_torus.png) | ![Arcade Breakout](docs/arcade_breakout.png) |

| Graphical `[Gfx]` Web Browser |
| :---: |
| ![WebGfx Browser](docs/browser_webgfx.png) |

## Key Highlights
- **480×320 Window Manager & Desktop (`wm.c`, `gfx.c`, `vdisp.c`):**
  - Batched dirty-rectangle primitives, pixel-accurate delta framebuffer diffing (`s_prev_fb`), and sequential RLE streaming.
  - Movable/minimizable/maximizable/closable windows, **Left/Right Half-Screen Window Snap**, 3 wallpapers (*Grid*, *Sunset*, *Stars*), 4 persistent themes, virtual keyboard (`[KB]`), editable 4-digit Lock PIN (`theme_set_pin` / `setpin`), and `RTC_DATA_ATTR` **Warm-Restart Session Recovery**.
- **3D Graphics, Games & Emulation:**
  - **Doom (`doom.c`):** 3-level (`E1M1–E1M3`) DDA raycaster with procedural textured walls, Z-buffered Imp/Cacodemon/Medkit/Ammo sprites, minimap, and weapon bob/flash.
  - **Render3D (`render3d.c`):** Pixar-style Z-buffered 3D software rasterizer with Blinn-Phong shading, 256-entry trig LUT, *Luxo Lamp & Bouncing Ball*, *Torus*, *Lathe Vase*, plus an interactive **4-Keyframe Animation Studio** (`/fs/anim3d.dat`).
  - **Dynamic JS Arcade (`arcade.c`, `js.c`):** PSRAM-sandboxed 30 FPS JavaScript runtime (`/fs/*.js`) with bounds-checked arrays, CPU step watchdog, `//PERM:HW` guard, and `box3d()` 3D support. Seeds *Flappy Bird*, *Breakout*, *Space Inv*, *Meteor Dodge*, and *3D Cubes JS*.
  - **CHIP-8 Retro Console (`chip8.c`):** 35-opcode CHIP-8 VM running `/fs/*.ch8` ROMs (`bounce.ch8`, `maze.ch8`).
- **Real Media Player (`media.c`):**
  - **Audio:** Streams 16-bit PCM `.wav` files (`/fs/synth.wav`) over `CMD_PCM_AUDIO` to `viewer.py` with live equalizer bars.
  - **Photo & Video:** Decodes `.jpg`/`.jpeg` (`sunset.jpg`, `galaxy.jpg`) and `.mjp`/`.mjpeg` (`demo.mjp`) using ESP32-S3 **ROM `tjpgd`**, plus `.bmp` support.
- **TimeTravel OS Rewind (`rewind.c`):**
  - Continuously records a 20-frame `240×160` ring buffer in PSRAM so you can scrub backward/forward through your own OS session and export any past moment to `/fs/rewind.bmp`.
- **SmartHome, GPS & Sensors:**
  - **SmartHome (`smarthome.c`):** 4 touch device tiles (`IO4–IO7`), automated temp/fan rule, and live **MQTT** client (`s3os/state`, `s3os/cmd`).
  - **GPS Map (`gps.c`):** NMEA-0183 parser (`UART1`) + simulation mode, digital compass rose, breadcrumb trail map, and `/fs/trip.gpx` Blackbox Recorder.
  - **Sensors (`sensors.c`):** Plug-and-play I2C auto-detect (`0x03–0x77`), 6-channel ADC/Digital monitor, and HC-SR04 ultrasonic sonar.
- **Full-Control Terminal (`apps.c`), Browser (`[Gfx]`), Web Portal & OTA:**
  - **Terminal (`S3SH`):** Up/Down command history, `apps`, `open <app>`, `gpio`, `gpioread`, `pwm`, `rgb`, `adc`, `temp`, `df`, `touch`, `write`, `cp`, `wscan`, `wconn`, `ble`, `ota`, `mem`, `ps`.
  - **Notepad `[Run]`:** Edit `.js` or `.s3app` scripts on-device and run them immediately.
  - **Browser:** Text mode + **`[Gfx]` Graphical Web Proxy** (`CMD_WEB_GFX`) rendering real webpages via headless Edge.
  - **Memory & Resilience:** PSRAM heap/Wi-Fi/lwIP/NimBLE offloading (`~12.3 KB` internal `.bss`), on-demand app buffers (`apps_on_close`), and priority load-shedding.

## Project Structure
- `main/gfx.c`, `main/font.c`, `main/vdisp.c`, `main/hal_disp.c` — `480×320` framebuffer, delta-RLE + PCM audio protocol, LCD/Touch HAL
- `main/wm.c`, `main/theme.c` — Window manager, snap, wallpapers, `RTC_DATA_ATTR` session checkpointing, load-shedding
- `main/doom.c`, `main/render3d.c`, `main/arcade.c`, `main/chip8.c` — Doom raycaster, 3D keyframe engine, JS Arcade, CHIP-8 VM
- `main/media.c`, `main/media_samples.h` — ROM `tjpgd` JPEG/MJPEG decoder & WAV PCM streamer
- `main/smarthome.c`, `main/gps.c`, `main/rewind.c` — SmartHome/MQTT hub, GPS/GPX tracker, TimeTravel PSRAM scrubber
- `main/apps.c`, `main/apps_extra.c`, `main/js.c`, `main/vm.c`, `main/elf_ldr.c` — Built-in apps, full-control Terminal, PSRAM JS sandbox, `.s3app` VM, ELF32 loader
- `main/fs.c`, `main/net.c`, `main/ble.c`, `main/web_srv.c`, `main/sensors.c`, `main/hw_extras.c` — Storage, Wi-Fi/OTA, NimBLE, HTTP portal, hardware I/O
- `viewer.py` — Laptop Pygame virtual monitor (USB `COM` or wireless `IP`, PCM audio, WebGfx proxy)

## Build & Run
1. **Build & Flash (ESP-IDF v5.5+):**
   ```powershell
   idf.py -p COM26 build flash
   ```
2. **Launch Laptop Virtual Monitor (USB):**
   ```powershell
   python viewer.py COM26
   ```
3. **Launch Wirelessly (after connecting S3OS to Wi-Fi):**
   - Open `http://<esp-ip>/` in any phone/laptop browser, **or**
   - Run:
     ```powershell
     python viewer.py <esp-ip>
     ```
