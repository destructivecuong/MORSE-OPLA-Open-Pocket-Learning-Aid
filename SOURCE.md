# SOURCE.md — MORSE OPLA (Open Pocket Learning Aid) Technical & Source Guide

> **Bilingual Documentation (English & Tiếng Việt)**  
> This document explains the project architecture, hardware pinout, firmware modules, 3D enclosure files, and build instructions for **MORSE OPLA — Prototype 1 (`OPLAV0.1`)**.  
> Tài liệu này giải thích kiến trúc dự án, sơ đồ chân phần cứng, các mô-đun chương trình cơ sở, tệp vỏ in 3D và hướng dẫn nạp code cho **MORSE OPLA — Prototype 1 (`OPLAV0.1`)**.

---

## 1. Project Overview / Tổng quan dự án

**MORSE OPLA** *(Open Pocket Learning Aid)* is an open-hardware, open-source pocket Morse code trainer and translator built on the **ESP32-C3 SuperMini** under the **GNU GPL v3.0** license. It combines an iambic/paddle-style Morse keying engine, real-time audio feedback via a passive buzzer, an OLED menu & practice UI, and a 3D-printable two-part pocket enclosure.

**MORSE OPLA** *(Open Pocket Learning Aid — Thiết bị hỗ trợ học tập mã Morse bỏ túi)* là thiết bị luyện tập và giải mã Morse bỏ túi mã nguồn mở, xây dựng trên vi điều khiển **ESP32-C3 SuperMini** theo giấy phép **GNU GPL v3.0**. Thiết bị kết hợp bộ xử lý gõ phím Morse (paddle), phản hồi âm thanh qua còi thụ động, giao diện OLED trực quan và bộ vỏ 2 mảnh in 3D.

---

## 2. Repository Structure / Cấu trúc thư mục

```text
OPLA/
├── LICENSE                       # GNU General Public License v3.0
├── README.md                     # Bilingual project overview / Giới thiệu song ngữ
├── SOURCE.md                     # Detailed technical & source guide / Tài liệu kỹ thuật chi tiết
├── OPLA_CASE_V0.1.step           # 3D CAD body enclosure (STEP) / Thân vỏ chính (STEP)
├── OPLA_COVER_V0.1.step          # 3D CAD top cover (STEP) / Nắp vỏ trên (STEP)
├── fef6b843-b4b2-4c3e-b3b1-2782ff088400.png
└── OPLAV0.1/
    ├── OPLAV0.1.ino              # Main ESP32-C3 firmware / Chương trình cơ sở chính
    ├── graphics_modes.h          # Mode icon bitmaps / Biểu tượng các chế độ
    ├── graphics_actions.h        # Action icon bitmaps / Biểu tượng thao tác
    ├── graphics_navigation.h     # Navigation arrow/UI bitmaps / Biểu tượng điều hướng
    ├── graphics_splash.h         # Wake/boot splash bitmap / Màn hình khởi động
    ├── 0.5drafts1.txt            # Earlier firmware draft / Bản nháp trước đó
    └── 0.5drafts2.txt            # Earlier firmware draft / Bản nháp trước đó
```

---

## 3. Hardware & Pinout / Phần cứng & Sơ đồ chân

| Component / Linh kiện | Specification / Thông số | GPIO / Interface | Notes / Lưu ý |
| :--- | :--- | :--- | :--- |
| **MCU** | ESP32-C3 SuperMini | — | Deep sleep & NVS (`Preferences`) supported |
| **OLED Display** | SSD1306 128×64 (I2C) | `SDA: GPIO 3`, `SCL: GPIO 4` | I2C Address: `0x3C`, `OLED_RESET: -1` |
| **Button L1** | Tactile switch (Active LOW) | `GPIO 10` | Navigation / Left action |
| **Button R1** | Tactile switch (Active LOW) | `GPIO 5` | Navigation / Right action & **Wake** (`5000 ms` hold) |
| **Button L2** | Tactile switch (Active LOW) | `GPIO 20` | Dot / Adjust down (hold-to-repeat) |
| **Button R2** | Tactile switch (Active LOW) | `GPIO 6` | Dash / Adjust up (hold-to-repeat) |
| **External Keyer (Left)** | External paddle input | `GPIO 7` | Enable/swap configurable in menu |
| **External Keyer (Right)** | External paddle input | `GPIO 8` | **Boot-strapping pin**: do not hold while powering on |
| **Passive Buzzer** | Audio feedback | `GPIO 21` | Configurable dot/dash tone (`300–1200 Hz`) |

---

## 4. Firmware Architecture (`OPLAV0.1/OPLAV0.1.ino`) / Kiến trúc Firmware

The firmware (`OPLAV0.1.ino`) is organized into the following core subsystems:

1. **Settings Persistence (NVS / `Preferences`)**
   - Stores and loads `globalWPM` (`5–100 WPM`, 1-WPM steps), `dotToneFrequency` & `dashToneFrequency` (`300–1200 Hz`), `buzzerEnabled`, `externalKeyerEnabled`, and `externalKeyerSwap`.
   - Supports resetting all settings back to defaults (`CFG_RESET`).

2. **Button Debouncing & Event Queue**
   - Polls `BTN_L1`, `BTN_R1`, `BTN_L2`, `BTN_R2`, `BTN_EXT_LEFT`, and `BTN_EXT_RIGHT` with `5 ms` debounce (`DEBOUNCE_BUTTON_MS`, `DEBOUNCE_EXT_MS`).
   - Implements hold-to-repeat ramping (`HOLD_START_MS = 500 ms`, ramping from `150 ms` down to `40 ms` over `1500 ms`) for adjusting values in Configuration mode.

3. **Atomic Morse Keyer Engine**
   - Converts paddle/button presses into timed dots (`.`) and dashes (`-`) using `dotDuration()` derived from `globalWPM`.
   - Handles press-order tracking (`pressOrder[]`), assisted lock, and simultaneous buzzer tone playback.

4. **Operating Modes & Screens (`MAIN_ITEMS`)**
   - **Configuration (`SCREEN_CONFIG`):** Adjust WPM, Dot/Dash tone frequencies, Buzzer on/off, External keyer enable/swap, and Reset settings.
   - **Free Input (`SCREEN_FREE_INPUT`):** Free-form Morse keying and live text decoding (`A–Z`, `0–9`) with pause/clear controls.
   - **Random Alphabet (`LEARN_RANDOM`):** Randomized `A–Z` Morse practice with attempt tracking and results summary (`SCREEN_LEARN_RESULTS`).
   - **Sequential Alphabet (`LEARN_SEQUENTIAL`):** Step-by-step `A–Z` practice.
   - **Number Practice (`LEARN_NUMBERS`):** Practice digits `0–9`.
   - **Power Off (`SCREEN_POWERED_OFF`):** Enters ESP32-C3 deep sleep; wakes on holding `R1` (`GPIO 5`) for `5000 ms` with `SCREEN_WAKE_SPLASH`.

5. **OLED Rendering (`~15 FPS` throttle)**
   - Uses `RENDER_INTERVAL_MS = 67` (`~15 FPS`) to render icons and UI bitmaps from `graphics_modes.h`, `graphics_actions.h`, `graphics_navigation.h`, and `graphics_splash.h`.

---

## 5. 3D Models / Mô hình 3D

- **`OPLA_CASE_V0.1.step`**: Main lower housing for the ESP32-C3 SuperMini, OLED, buttons, and buzzer.
- **`OPLA_COVER_V0.1.step`**: Matching top cover/bezel.
- Format: **STEP (`.step`)** — compatible with Fusion 360, FreeCAD, SolidWorks, Onshape, and modern slicers (PrusaSlicer, Bambu Studio, OrcaSlicer).

---

## 6. Building & Flashing / Biên dịch & Nạp Firmware

1. Install **Arduino IDE** (or PlatformIO) with the **ESP32 board package** (`esp32` by Espressif Systems).
2. Install required libraries via Library Manager:
   - `Adafruit GFX Library`
   - `Adafruit SSD1306`
3. Select board: **ESP32C3 Dev Module** (enable *USB CDC On Boot* if using USB serial).
4. Open `OPLAV0.1/OPLAV0.1.ino` (ensure all `graphics_*.h` headers are in the same `OPLAV0.1/` folder).
5. Compile and upload to your **ESP32-C3 SuperMini**.

---

## 7. License / Giấy phép

All source code, documentation, and 3D STEP files in this repository are licensed under the **GNU General Public License v3.0 (GPL-3.0)**. See [LICENSE](LICENSE) for details.
