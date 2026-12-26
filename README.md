# ESP32-S3 SuperMini YouTube Video & Audio Player

Firmware + Web Server hoàn chỉnh cho **ESP32-S3 SuperMini (4MB Flash / 2MB PSRAM)** phát video YouTube lên màn hình **TFT 2.0" ST7789V (320×240)** và âm thanh I2S qua **MAX98357A**, điều khiển bằng **6 nút nhấn** và **Web Dashboard**.

---

## 1. Sơ đồ đấu nối chân (Pinout ESP32-S3 SuperMini)

### Màn hình TFT 2.0" ST7789V (SPI)
| Chân ST7789V | Chân ESP32-S3 SuperMini | Ghi chú |
|---|---|---|
| VCC | `3V3` | Nguồn 3.3V |
| GND | `GND` | Mass chung |
| SCL / SCK | `GPIO 12` | SPI Clock (60 MHz) |
| SDA / MOSI | `GPIO 11` | SPI Data |
| CS | `GPIO 10` | Chip Select |
| DC / RS | `GPIO 9` | Data/Command |
| RES / RST | `GPIO 8` | Reset |
| BLK / LED | `3V3` | Đèn nền (hoặc chỉnh `TFT_BL_PIN` trong `config.h`) |

### Module âm thanh MAX98357A (I2S)
| Chân MAX98357A | Chân ESP32-S3 SuperMini | Ghi chú |
|---|---|---|
| VIN | `5V` (hoặc `3V3`) | Khuyên dùng `5V` để loa khỏe, ít rè |
| GND | `GND` | Mass chung |
| BCLK | `GPIO 5` | I2S Bit Clock |
| LRC | `GPIO 6` | I2S Word Select |
| DIN | `GPIO 4` | I2S Data |
| GAIN | `GND` *(tùy chọn)* | Nối GND (12dB) hoặc bỏ trống (9dB) để tránh méo tiếng |

### 6 Nút nhấn điều hướng (Nối giữa GPIO và `GND`, dùng `INPUT_PULLUP`)
| Nút | Chân ESP32-S3 SuperMini | Chức năng |
|---|---|---|
| **LÊN (UP)** | `GPIO 1` | Di chuyển lên / Tăng âm lượng khi đang phát |
| **XUỐNG (DOWN)** | `GPIO 2` | Di chuyển xuống / Giảm âm lượng khi đang phát |
| **TRÁI (LEFT)** | `GPIO 3` | Di chuyển trái / Hiện thông tin (2s) khi đang phát |
| **PHẢI (RIGHT)** | `GPIO 7` | Di chuyển phải / Hiện thông tin (2s) khi đang phát |
| **XÁC NHẬN (OK)** | `GPIO 13` | Chọn mục, bấm phím ảo / Tạm dừng-Tiếp tục |
| **QUAY LẠI (BACK)** | `GPIO 44` *(RX)* | Thoát về trang trước / Dừng video về Trang chủ |

---

## 2. Cấu hình & Nạp Firmware (PlatformIO)

1. Mở file [`firmware/include/config.h`](firmware/include/config.h) và điền tên/mật khẩu Wi-Fi:
   ```cpp
   #define WIFI_SSID     "TEN_WIFI_CUA_BAN"
   #define WIFI_PASSWORD "MAT_KHAU_WIFI"
   ```
   *(Tùy chọn: có thể điền `SERVER_HOST` là IP LAN của máy tính chạy server, hoặc để trống `""` để ESP32 tự động tìm server qua UDP Discovery).*
2. Biên dịch và nạp firmware vào ESP32-S3 SuperMini:
   ```bash
   cd firmware
   pio run -t upload
   ```
   > Lưu ý: Board được cấu hình chuẩn `board_build.arduino.memory_type = qio_qspi` cho chip **ESP32-S3FH4R2 (4MB Quad Flash + 2MB Quad PSRAM)**.

---

## 3. Chạy Web Server trên máy tính

Yêu cầu máy tính đã cài:
- **Python 3.10+** với gói `yt-dlp` (`pip install yt-dlp`)
- **FFmpeg** trong `PATH`

Khởi động server:
```bash
cd server
python server.py
```
Mở trình duyệt truy cập **http://localhost:8000** (hoặc địa chỉ LAN hiển thị trên terminal).
> Lưu ý Firewall Windows: Cho phép Python giao tiếp qua Private Network (cổng TCP `8000`, TCP `8888`, UDP `8889`) để ESP32 kết nối tức thì.
