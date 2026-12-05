# MORSE OPLA — Open Pocket Learning Aid

**MORSE OPLA** *(Open Pocket Learning Aid)* is an open-source, pocket-sized Morse code learning and practice device built around the **ESP32-C3 SuperMini**, a **128×64 SSD1306 OLED** display, tactile navigation/keying buttons, a passive buzzer, and a 3D-printed enclosure.

**MORSE OPLA** *(Open Pocket Learning Aid — Thiết bị hỗ trợ học tập mã Morse bỏ túi mã nguồn mở)* là thiết bị học và luyện tập mã Morse nhỏ gọn, mã nguồn mở, sử dụng vi điều khiển **ESP32-C3 SuperMini**, màn hình **OLED SSD1306 128×64**, các nút nhấn điều hướng/gõ phím, còi thụ động (passive buzzer) và vỏ in 3D.

> See [SOURCE.md](SOURCE.md) for full architecture, pinout, firmware modules, and build instructions.  
> Xem [SOURCE.md](SOURCE.md) để biết chi tiết kiến trúc, sơ đồ chân, mô-đun firmware và hướng dẫn nạp code.

---

## Prototype 1 (`V0.1`) — Contents / Thành phần phiên bản Prototype 1 (`V0.1`)

| Path / Đường dẫn | Description (EN) | Mô tả (VI) |
| :--- | :--- | :--- |
| `OPLAV0.1/OPLAV0.1.ino` | Main Arduino firmware (`V0.1`) for ESP32-C3 SuperMini | Chương trình cơ sở Arduino chính (`V0.1`) cho ESP32-C3 SuperMini |
| `OPLAV0.1/graphics_*.h` | OLED UI bitmap & graphics headers (`modes`, `actions`, `navigation`, `splash`) | Các tệp tiêu đề đồ họa & biểu tượng giao diện OLED |
| `OPLA_CASE_V0.1.step` | 3D CAD model — main enclosure case (STEP) | Mô hình 3D CAD — phần thân vỏ chính (STEP) |
| `OPLA_COVER_V0.1.step` | 3D CAD model — enclosure cover (STEP) | Mô hình 3D CAD — phần nắp vỏ (STEP) |
| `SOURCE.md` | Detailed technical & source documentation (EN/VI) | Tài liệu kỹ thuật & mã nguồn chi tiết (EN/VI) |

---

## Hardware & Pinout / Phần cứng & Sơ đồ chân (`V0.1`)

- **MCU:** ESP32-C3 SuperMini
- **Display / Màn hình:** SSD1306 128×64 I2C OLED (`0x3C` — `SDA: GPIO 3`, `SCL: GPIO 4`)
- **Buttons / Nút nhấn:** `L1` (`GPIO 10`), `R1` (`GPIO 5`, Wake), `L2` (`GPIO 20`), `R2` (`GPIO 6`)
- **External Keyer / Phím gõ ngoài:** Left `GPIO 7`, Right `GPIO 8` *(configurable enable/swap — lưu ý: GPIO 8 là chân boot-strapping trên ESP32-C3 SuperMini, không giữ phím phải ngoài khi cấp nguồn)*
- **Passive Buzzer / Còi thụ động:** `GPIO 21`

### Required Arduino Libraries / Thư viện Arduino cần thiết
- `Adafruit GFX Library`
- `Adafruit SSD1306`
- `Preferences` (included in ESP32 Arduino core / có sẵn trong bộ thư viện lõi ESP32)

---

## License / Giấy phép

Licensed under the **GNU General Public License v3.0 (GPL-3.0)**. See the `LICENSE` file in this repository for full terms.

Phát hành theo giấy phép **GNU General Public License v3.0 (GPL-3.0)**. Xem tệp `LICENSE` trong kho lưu trữ này để biết toàn bộ điều khoản.
