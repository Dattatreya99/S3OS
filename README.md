# S3OS — Lightweight GUI Operating System for ESP32-S3

**S3OS** is a lightweight, pure-C GUI operating system built on **ESP-IDF v5.5** for the **ESP32-S3-N16R8** (16 MB Flash, 8 MB Octal PSRAM, 240 MHz Dual-Core). It renders a `320×240` RGB565 framebuffer directly on the microcontroller and streams dirty-rectangle RLE frames to your laptop over USB-Serial/JTAG—or wirelessly to your phone/laptop over Wi-Fi.

## Key Features
- **Graphics & Window Manager:** `320×240` RGB565 framebuffer, 5×7 bitmap font, 60 FPS cursor-patch updates, movable/minimizable/maximizable/closable windows, desktop icons, right-click context menu, `[S3OS]` Start Menu, on-screen virtual keyboard (`[KB]`), and 4 persistent themes (*Dark Tech*, *Retro 95*, *Matrix*, *Amber CRT*).
- **Plug-and-Play Sensors (`Sens`):**
  - **I2C Auto-Detect + Live Readout** (`0x03–0x77` on `SDA8/SCL9`, `4/5`, `1/2`, `17/18`): MPU6050, DS3231, BME280/BMP280, INA219, ADS1115, BH1750, SHT30, VL53L0X, SSD1306, plus live raw register dumps for unknown I2C chips.
  - **6-Channel Analog & Digital Monitor:** Live `0.00V–3.30V` bar graphs and `HI/LO` states on `GPIO1, 2, 4, 5, 6, 7`.
  - **Ultrasonic (`Sonar`):** Plug-and-play HC-SR04 distance (`Trig=IO5`, `Echo=IO6`).
- **Networking & Wireless Display:**
  - Wi-Fi STA with saved credentials (`/fs/wifi.cfg`) + NTP clock sync.
  - **Phone Remote Desktop:** Built-in HTTP server (`http://<esp-ip>/`) to view and click S3OS from any browser.
  - **Web Browser:** HTTP/HTTPS text browser with Wi-Fi + automatic USB-Net bridge fallback, clickable bookmarks, history (`<`), and link following (`1`–`4`).
  - **Wi-Fi OTA Updates:** Dual `2 MB` OTA partitions (`ota_0`/`ota_1`) + `ota <url>` command.
- **Storage & Scripting:**
  - **6 MB Persistent SPIFFS** (`/fs`) with File Explorer (`New`, `Open`, `Ren`, `Del`, `Pull`), Notepad, and drag-and-drop upload from `viewer.py`.
  - **Mini-BASIC VM:** Run `.bas` scripts (`PRINT`, `LET`, `FOR`..`NEXT`, `CLS`, `PIXEL`, `RECT`, `LINE`, `BEEP`, `PIN`) without reflashing.
- **Hardware, Security & Apps:**
  - **Devices:** Chip/Flash/MAC ID, Laptop Host Recognition, I2C scanner, and NimBLE **BLE Scanner**.
  - **Tools & Hardware:** Terminal, SysMon (SRAM/PSRAM/Flash/SoC Temp/FreeRTOS tasks), Onboard `GPIO48` RGB LED Studio, ADC Oscilloscope (`GPIO4`), `UART1` Serial Monitor (`TX17/RX18`), ESP-NOW MeshChat, Hardware AES-128 Vault, Lock Screen PIN (`1234`), Resistor/Ohm's Law Bench Tools, Calculator, Screenshot (`[SS]` → `/fs/shot.bmp`), BMP Viewer, Stopwatch/Pomodoro, Chiptune Synth, Snake, Tetris, Pong, Minesweeper, and Starfield Screensaver.
- **Power Management:** Sleep (wake via click, key, or `GPIO0` BOOT + Auto-Sleep timer), Reboot, and Deep-Sleep Shutdown.

## Project Structure
- `main/gfx.c`, `main/font.c` — Framebuffer, clipping, 2D primitives, 5×7 font
- `main/vdisp.c` — USB-Serial/JTAG RLE display, audio beep, file drop/pull, USB-Net bridge
- `main/wm.c` — Window manager, taskbar, Start menu, virtual keyboard, Lock Screen, Sleep/Shutdown
- `main/apps.c`, `main/apps_extra.c` — Built-in GUI apps and games
- `main/sensors.c` — Universal I2C, ADC1, Digital, and HC-SR04 sensor hub
- `main/hw_extras.c` — WS2812 RMT (`GPIO48`), ADC Oscope, UART1, ESP-NOW, AES-128 Vault, BMP writer
- `main/fs.c`, `main/vm.c`, `main/net.c`, `main/ble.c`, `main/web_srv.c`, `main/theme.c`
- `viewer.py` — Laptop Pygame virtual monitor (USB `COM` or wireless `IP` mode)

## Build & Run
1. **Build & Flash (ESP-IDF v5.5+):**
   ```powershell
   idf.py -p COM26 flash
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
