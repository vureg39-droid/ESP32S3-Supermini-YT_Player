# ESP32-S3 SuperMini YouTube Player, PC Controller & LilyGO Flashcard Link

Hệ thống **Firmware C++ (PlatformIO / Arduino)** + **PC Python Server & Web Dashboard** dành cho **ESP32-S3 SuperMini (`ESP32-S3FH4R2`: 4MB Quad Flash / 2MB Quad PSRAM)**, kết hợp màn hình **TFT 2.0" ST7789V (320×240)**, loa **I2S MAX98357A**, **6 nút nhấn điều hướng** và đèn **LED RGB onboard (GPIO 48)**.

---

## 1. Tính năng nổi bật

- **Phát Video YouTube, Chế độ Nghe nhạc & Radio trực tuyến**:
  - Stream video JPEG qua UDP (`8890`) + audio PCM 22050Hz qua TCP (`8888`), đồng bộ A/V bằng audio clock + PLL trên PC server, tự khôi phục khi rớt luồng giữa chừng.
  - **Chế độ Nghe nhạc / Radio**: Equalizer phổ FFT 32 cột dải màu RGB chuyển động mượt, ảnh bìa mini, thanh âm lượng trượt êm và **hỗ trợ phát nhạc nền** khi quay về Sảnh chính hoặc học Flashcard LilyGO (`BACK` khi đang phát nhạc nền sẽ giữ nhạc chạy, hiện icon `♪` ở góc trên).
  - **LED RGB nháy theo âm Bass (`GPIO 48`)**: Bộ lọc thông thấp 2 cực cô lập dải bass (<140Hz), chỉ nháy sáng theo nhịp bass và tắt hẳn khi im lặng, giới hạn độ sáng dịu mắt (`RGB_LED_MAX_BRIGHT = 44`).
- **Giao diện 60 FPS `easeOutQuart` & Chống lưu ảnh màn hình IPS**:
  - Double-buffer toàn màn hình `320×240` trên PSRAM, truyền SPI DMA tốc độ `60 MHz` + buffer DMA dải nội bộ (`s_dmaStrip`), biên dịch tối ưu `-O3`.
  - Hiệu chuẩn phần cứng ST7789V (`VCOM=0x24`, gamma +/- đối xứng, `FRCTR2=0x05` 90Hz) kết hợp `scrubLcdRetention()` triệt tiêu hiện tượng bóng mờ/lưu ảnh.
  - Hỗ trợ đầy đủ tiếng Việt có dấu (font VLW nhúng sẵn gồm cả dấu thanh Pinyin), chữ Hán (`efontCN_14/16/24`) và bộ gõ ảo **Telex + gợi ý từ khóa trực tiếp**.
- **Sảnh chính 2 trang gọn gàng (12 danh mục)**:
  - **Trang 1/2**: *Tìm kiếm*, *Đề xuất*, *Chủ đề*, *Radio*, *Yêu thích*, *Lịch sử*.
  - **Trang 2/2**: *Mở App PC*, *Phím tắt PC*, *LilyGO*, *Trò chơi*, *Đồng hồ*, *Cài đặt*.
- **Liên kết Hybrid với LilyGO T-Display-S3 (Flashcard Tiếng Trung)**:
  - Quét tự động thiết bị LilyGO qua UDP LAN (`8895`), lưu IP kết nối nhanh 1 chạm qua NVS (`lily_ip`), chia sẻ giao diện & chức năng học thẻ sang màn hình `320×240` với animation trượt/lật/gợi ý mượt 60 FPS.
  - **Phát âm tiếng Trung chuẩn (TTS)**: S3 Mini gửi chữ Hán hoặc câu ví dụ sang PC Server để tổng hợp giọng đọc (`tts_service.py`) phát ra loa MAX98357A (tự động giảm nhẹ nhạc nền xuống 25% khi đọc), cỡ chữ Hán câu ví dụ hiển thị lớn (`efontCN_24` / `efontCN_16`).
- **Điều khiển PC & Theo dõi hệ thống**:
  - *Mở App PC*: mở ứng dụng, file `.lnk` / URL trên máy tính, bấm **2×OK** hoặc **Phải** để đóng app, tự đồng bộ trạng thái đang mở / đã đóng theo thời gian thực.
  - *Phím tắt PC*: điều khiển media, âm lượng PC, khóa màn hình, tắt màn hình, chụp ảnh màn hình (lưu tại `D:\Document\Screenshots`), ngủ PC; kéo-thả sắp xếp thứ tự trên Web Dashboard.
  - *Đồng hồ 4 trang*: Đồng hồ + Âm lịch + Thời tiết → Dự báo 5 ngày → Lịch tháng → Giám sát PC (CPU / RAM / Disk / Mạng). Tự chuyển sang Đồng hồ khi rảnh 60 giây tại Sảnh chính.
- **4 Mini-Game 60 FPS độc lập (chạy cả khi không có Wi-Fi/Server)**:
  - *Rắn săn mồi*, *Xếp gạch (Tetris có bóng rơi)*, *Chim bay (Flappy)*, *2048*, lưu điểm cao vào NVS.
- **Web Dashboard có bảo mật**:
  - Điều khiển phát/tìm kiếm, cấu hình app/phím tắt PC, chỉnh cài đặt ESP32, quản lý mật khẩu đăng nhập (mặc định `1510`, bật/tắt hoặc đổi mật khẩu trong Cài đặt).

---

## 2. Sơ đồ đấu nối chân (Pinout ESP32-S3 SuperMini)

### Màn hình TFT 2.0" ST7789V (SPI 60 MHz)
| Chân ST7789V | Chân ESP32-S3 SuperMini | Ghi chú |
|---|---|---|
| VCC | `3V3` | Nguồn 3.3V |
| GND | `GND` | Mass chung |
| SCL / SCK | `GPIO 12` | SPI Clock |
| SDA / MOSI | `GPIO 11` | SPI Data |
| CS | `GPIO 10` | Chip Select |
| DC / RS | `GPIO 9` | Data/Command |
| RES / RST | `GPIO 8` | Reset |
| BLK / LED | `3V3` | Đèn nền (hoặc gán `TFT_BL_PIN` trong [`firmware/include/config.h`](firmware/include/config.h)) |

### Module âm thanh MAX98357A (I2S)
| Chân MAX98357A | Chân ESP32-S3 SuperMini | Ghi chú |
|---|---|---|
| VIN | `5V` *(khuyên dùng)* / `3V3` | Nguồn `5V` giúp loa khỏe và ít rè |
| GND | `GND` | Mass chung |
| BCLK | `GPIO 5` | I2S Bit Clock |
| LRC | `GPIO 6` | I2S Word Select |
| DIN | `GPIO 4` | I2S Data |
| GAIN | `GND` *(tùy chọn)* | Nối GND (12dB) hoặc bỏ trống (9dB) |

### 6 Nút nhấn điều hướng & LED RGB
| Linh kiện | Chân ESP32-S3 SuperMini | Ghi chú |
|---|---|---|
| **LÊN (UP)** | `GPIO 1` | Nối nút nhấn giữa GPIO và `GND` (`INPUT_PULLUP`) |
| **XUỐNG (DOWN)** | `GPIO 2` | Nối nút nhấn giữa GPIO và `GND` |
| **TRÁI (LEFT)** | `GPIO 3` | Nối nút nhấn giữa GPIO và `GND` |
| **PHẢI (RIGHT)** | `GPIO 7` | Nối nút nhấn giữa GPIO và `GND` |
| **XÁC NHẬN (OK)** | `GPIO 13` | Nối nút nhấn giữa GPIO và `GND` (giữ **3 giây** để mở Wi-Fi Portal) |
| **QUAY LẠI (BACK)** | `GPIO 44` *(chân RX)* | Nối nút nhấn giữa GPIO và `GND` |
| **LED RGB WS2812** | `GPIO 48` | LED tích hợp sẵn trên mạch ESP32-S3 SuperMini |

---

## 3. Hướng dẫn thao tác 6 nút nhấn

### Điều hướng chung & Phát Video / Nhạc
- **Menu / Danh sách**: `Lên/Xuống/Trái/Phải` chọn mục · `OK` xác nhận · `Back` quay lại. Trong danh sách video bấm `Phải` để thêm/bỏ **Yêu thích**.
- **Đang phát Video / Nhạc (`PLAYER`)**:
  - `Lên / Xuống`: Tăng / giảm âm lượng (hỗ trợ nhấn giữ).
  - `Trái / Phải`: Tua lùi / tới theo `Bước tua` (`10s / 15s / 30s`).
  - `OK`: Tạm dừng / Tiếp tục.
  - `Back`: Khi đang nghe nhạc nền (`Nhạc` / `Radio`) và đang phát, bấm `Back` để ẩn ra chạy nền; tạm dừng rồi bấm `Back` để tắt hẳn.
- **Mở App PC (`PC_APPS`)**: `OK` mở app · `2×OK` hoặc `Phải` đóng app · `Back` về Sảnh chính.

### Chế độ LilyGO Flashcard (`LILY_VIEW`)
Góc phải thanh tiêu đề hiển thị tách biệt **`[Loa] XX%`** (âm lượng loa S3 Mini) và **`[Pin] YY%` / `USB`** (pin của máy LilyGO).

| Màn hình | Lên / Xuống | Trái | Phải | OK | Back |
|---|---|---|---|---|---|
| **Sảnh bộ thẻ (`home`)** | Chọn bộ thẻ | Bật/tắt màn LilyGO | Bật/tắt tự phát âm | Vào học bộ thẻ | Ngắt kết nối |
| **Mặt trước (`front`)** | Chỉnh âm lượng +/- | Hiện/ẩn Pinyin | Đọc từ (TTS) | Lật xem mặt sau | Về Sảnh bộ thẻ |
| **Mặt sau (`back`)** | Chỉnh âm lượng +/- | **Quên** | **Nhớ** | Mở câu ví dụ *(hoặc Đọc nếu không có VD)* | Về Sảnh bộ thẻ |
| **Câu ví dụ (`example`)** | Chỉnh âm lượng +/- | **Quên** | **Nhớ** | Đọc câu ví dụ (TTS) | Đóng câu ví dụ |
| **Hoàn thành (`done`)** | Chỉnh âm lượng +/- | Về Sảnh bộ thẻ | Học thêm +10 từ | Học thêm +10 từ | Về Sảnh bộ thẻ |

---

## 4. Kiến trúc cổng mạng & Thư mục dự án

### Các cổng sử dụng trong LAN
| Cổng | Giao thức | Chức năng |
|---|---|---|
| `8000` | HTTP | Web Dashboard điều khiển & cài đặt trên trình duyệt |
| `8888` | TCP | Kênh lệnh, dữ liệu giao diện, PCM audio & TTS giữa PC Server ↔ S3 Mini |
| `8889` | UDP | Tự động tìm PC Server trong mạng LAN (`ESPYT_DISCOVER`) |
| `8890` | UDP | Truyền luồng khung hình video JPEG tốc độ cao tới S3 Mini |
| `8895` | UDP | Quét & tìm thiết bị LilyGO T-Display-S3 trong LAN (`LILYFC_DISCOVER`) |
| `8896` | TCP | Truyền dữ liệu Flashcard & bitmap chữ Hán giữa LilyGO ↔ S3 Mini |

### Cấu trúc thư mục
```text
esp32s3supermini-youtube-player/
├── firmware/
│   ├── platformio.ini              # Cấu hình ESP32-S3 (4MB Flash, 2MB PSRAM, -O3)
│   ├── include/
│   │   ├── config.h                # Wi-Fi, chân GPIO, LED RGB, buffer & cổng mạng
│   │   ├── display_driver.h        # Driver ST7789V 2.0" hiệu chuẩn VCOM & Gamma
│   │   ├── protocol.h              # Định nghĩa gói tin nhị phân PC <-> S3 Mini
│   │   └── vn_fonts.h              # Font tiếng Việt VLW (14px, 19px, 50px + Pinyin)
│   └── src/
│       ├── main.cpp                # Setup WiFiManager, tác vụ LED RGB & vòng lặp chính
│       ├── av_player.cpp/.h        # Giải mã JPEG, I2S audio, FFT 32-band & mixer TTS
│       ├── buttons.cpp/.h          # Tác vụ quét 6 nút chống dội & lặp phím
│       ├── display_ui.cpp/.h       # Giao diện & animation 60 FPS toàn bộ màn hình
│       ├── lily_client.cpp/.h      # Kết nối UDP/TCP & đồng bộ thẻ từ LilyGO S3
│       ├── wifi_client.cpp/.h      # Client TCP/UDP nhận video/audio & gửi telemetry
│       ├── games.cpp/.h            # 4 mini-game 60 FPS (Snake, Tetris, Flappy, 2048)
│       ├── telex.h                 # Bộ gõ tiếng Việt Telex & xử lý UTF-8
│       └── lunar.h                 # Tính Âm lịch & Can Chi
└── server/
    ├── server.py                   # Asyncio TCP/UDP/HTTP Server & xác thực Web UI
    ├── youtube_service.py          # Tìm kiếm, gợi ý, đề xuất, Radio & pipeline FFmpeg
    ├── tts_service.py              # Tổng hợp giọng đọc TTS & cache 128 mục
    ├── pc_control_service.py       # Mở/đóng app PC, theo dõi tiến trình & phím nhanh
    ├── weather_service.py          # Lấy thời tiết & dự báo 5 ngày
    ├── storage.py                  # Lưu JSON cài đặt, lịch sử, yêu thích
    └── web/                        # Giao diện Web Dashboard (HTML/CSS/JS)
```

---

## 5. Cài đặt, Biên dịch & Khởi chạy

### A. Nạp Firmware (PlatformIO)
1. *(Tùy chọn)* Chỉnh cấu hình mặc định trong [`firmware/include/config.h`](firmware/include/config.h) (`WIFI_SSID`, `SERVER_HOST`, chân GPIO...). Ngoài ra mạch hỗ trợ **WiFiManager** (tự phát AP **`ESP32-YouTube-Setup`** tại `192.168.4.1` khi chưa có Wi-Fi hoặc khi giữ nút **OK 3 giây** / mở từ mục *Cài đặt*).
2. Biên dịch và nạp vào **ESP32-S3 SuperMini**:
   ```bash
   cd firmware
   pio run -t upload
   ```
   > Lưu ý cấu hình phần cứng trong [`firmware/platformio.ini`](firmware/platformio.ini): `board_build.flash_size = 4MB`, `board_build.flash_mode = qio`, `board_build.arduino.memory_type = qio_qspi`, tối ưu `-O3`.

### B. Chạy PC Server
1. Yêu cầu trên PC:
   - **Python 3.10+** với gói `yt-dlp` (khuyên dùng thêm `psutil` để đo CPU/RAM/App đang chạy và `pillow` để chụp màn hình PC):
     ```bash
     pip install yt-dlp psutil pillow
     ```
   - **FFmpeg** đã thêm vào biến môi trường `PATH`.
2. Khởi chạy server:
   ```bash
   cd server
   python server.py
   ```
3. Truy cập Web Dashboard trên trình duyệt tại **`http://localhost:8000`** (hoặc IP LAN in trên terminal; mật khẩu mặc định là **`1510`**).
4. **Windows Firewall**: Cho phép `python` giao tiếp qua **Private Network** trên các cổng **HTTP `8000`**, **TCP `8888`**, **UDP `8889`** và **UDP `8890`** để ESP32 kết nối ổn định.
