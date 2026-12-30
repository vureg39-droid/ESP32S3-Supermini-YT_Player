# ESP32-S3 SuperMini YouTube Player, AirPlay-S3, TikTok Feed, N16R8 HSK Companion & PC Controller

Hệ sinh thái **2 mạch ESP32-S3 + PC Python Server** giao diện **Obsidian + Sky Cyan** đồng nhất:
1. **ESP32-S3 SuperMini** *(2MB Quad PSRAM / 4MB Flash)* + màn **TFT 2.0" ST7789V (320×240)** + loa **I2S MAX98357A** + **6 nút nhấn điều hướng** + **LED RGB (GPIO 48)**.
2. **ESP32-S3 N16R8 Companion** *(8MB Octal PSRAM / 16MB Flash)* + màn **TFT 1.54" ST7789 (240×240)**: Nút đồng hành kiêm **Bộ thu AirPlay (`Airplay-S3`)**, chứa **kho từ vựng Anki HSK 1–9 (11.504 thẻ)**, **kho nhạc Lo-fi offline IMA-ADPCM 4:1**, đồng bộ **thời tiết & tin tức VNExpress (HTTPS Core 0)**, **Pomodoro**, và bộ tổng hợp phát âm **TTS trực tiếp qua LAN** ngay cả khi tắt PC.
3. **PC Python Server & Web Dashboard** (`server/`): Stream YouTube/Radio/TikTok tốc độ cao qua UDP/TCP, điều khiển & giám sát PC theo thời gian thực.

---

## 1. Tính năng nổi bật

### 🎬 YouTube, Nghe nhạc FFT, Radio & TikTok Feed (`firmware/`)
- **Phát Video YouTube & đồng bộ A/V**: Stream JPEG qua UDP (`8890`) + Audio PCM 22050Hz qua TCP (`8888`), PLL bám nhịp audio clock, tự khôi phục khi rớt luồng.
- **Chế độ Nghe nhạc & Radio**: Equalizer phổ **FFT 32 cột** dải màu RGB, ảnh bìa mini, thanh âm lượng trượt êm và **hỗ trợ phát nhạc nền** khi quay về Sảnh chính hoặc học Flashcard (`BACK` khi đang phát nhạc nền giữ nhạc chạy và hiện icon `♪` trên thanh trạng thái).
- **Bộ xử lý âm thanh DSP 4 tầng (`audio_dsp.h`)**: RBJ Biquad EQ + tăng ấm bass sóng hài bậc 2 *(psychoacoustic warmth)* + giới hạn biên mềm *(soft-knee limiter)*, đi kèm **4 cấu hình EQ trực tiếp** trong `Cài đặt → Âm thanh (EQ)` (`Ấm / Bass+`, `Bass mạnh`, `Dịu tai`, `Nguyên bản`, lưu NVS) và lọc bảo vệ loa `highpass=f=60` phía server.
- **TikTok Feed (`server/tiktok_service.py`)**:
  - Hỗ trợ **xoay màn hình 4 hướng** (`0° / 90° / 180° / 270°`, bấm **`2×OK`** nhanh để xoay), chuyển clip tức thì (`Lên / Xuống`), tự chuyển khi hết clip và **tải trước clip kế tiếp**.
  - Hỗ trợ đồng bộ phiên đăng nhập tài khoản TikTok để lấy feed *For You* cá nhân hóa.
- **LED RGB nháy theo âm Bass (`GPIO 48`)**: Bộ lọc thông thấp 2 cực cô lập dải bass (<140Hz), chỉ nháy theo nhịp bass và tắt hoàn toàn khi im lặng hoặc trong giờ ngủ.

### 🍏 AirPlay Audio (`Airplay-S3`) — Kết nối & Phát nhạc tự động từ iPhone/Mac
- **Kiến trúc giải mã trên N16R8 + truyền PCM sang SuperMini**:
  - N16R8 chạy máy chủ **RAOP / AirPlay 1** (`RTSP:5000`, `RTP:6000–6002`), giải mã **RSA-2048 + AES-CBC + ALAC thuần C++** (`alac_decoder.cpp/.h`), kết hợp **bộ lọc hạ mẫu chống răng cưa 15-tap Hamming sinc FIR** (`-53.98 dB @ 15 kHz`) giúp âm cao êm mượt không chói gắt, đệm vòng PSRAM chống giật nhịp, khôi phục gói tin mất (resend) và giữ sống phiên khi iPhone tạm dừng (`PAUSE` keepalive).
  - Âm thanh PCM chuẩn hóa được đẩy trực tiếp qua cầu nối LAN **TCP `8897` + UDP wake `8898`** sang SuperMini để phát qua MAX98357A.
- **Kết nối & ngắt hoàn toàn tự động**:
  - Khi iPhone/iPad/Mac chọn loa **`Airplay-S3`**, N16R8 tự đánh thức SuperMini vào thẳng giao diện **Trình phát nhạc (Equalizer FFT 32 cột, chỉnh âm lượng)** và hiển thị trạng thái kết nối AirPlay trên thanh trạng thái của **cả 2 mạch**.
  - Khi bấm **`BACK`** trên SuperMini, mạch tự động ngắt phiên AirPlay hiện tại với iPhone sạch sẽ.

### 🎨 Giao diện 60 FPS & Sảnh chính 12 danh mục (2 trang)
- Double-buffer toàn màn hình `320×240` trên PSRAM, SPI DMA `80 MHz`, chuyển động `easeOutQuart` 60 FPS và hiệu chuẩn ST7789V chống lưu ảnh IPS (`scrubLcdRetention()`).
- **Trang 1/2**: *Tìm kiếm* (bộ gõ ảo Telex + gợi ý trực tiếp), *TikTok*, *Đề xuất*, *Radio* (hỗ trợ cả **Nhạc offline trên N16R8** khi PC tắt), *Yêu thích*, *Lịch sử*.
- **Trang 2/2**: *Mở App PC*, *Phím tắt PC*, *LilyGO*, *Trò chơi*, *Đồng hồ*, *Cài đặt* (có **Âm thanh EQ**, **Chế độ đêm**, **Hẹn giờ ngủ** & **Cài đặt Wi-Fi**).
- **Chống bấm giả & Đổi Wi-Fi an toàn bằng nút `BOOT`**:
  - Bộ lọc ổn định trạng thái liên tiếp **24 ms** (`button_debounce.h`) chặn triệt để xung nhiễu EMI từ SPI/Wi-Fi/loa trên cả 6 nút điều hướng và nút `BOOT` (`GPIO 0`).
  - Khóa đích phản hồi mạng (`_pendingNetScreen`) và chặn luồng trễ sau khi bấm `BACK` giúp ngăn hoàn toàn lỗi tự nhảy danh mục từ gói dữ liệu nền.
  - Giữ nút **`BOOT` (`GPIO 0`) 5 giây** hiện thẻ tiến trình đổi Wi-Fi (tự đánh thức màn hình, thoát chế độ dọc TikTok và tạm dừng luồng video để không nhòe overlay), hiện lời nhắc *"Hãy thả nút BOOT"* tránh kẹt ROM Download Mode, sau đó mở cổng AP non-blocking **`ESP32-YouTube-Setup`** có đếm ngược và cho phép bấm **`BACK`** để hủy.

### 📚 ESP32-S3 N16R8 Companion & Học tiếng Trung HSK 1–9 (`n16r8_companion/`)
- **Màn hình TFT 1.54" 240×240 (ST7789 + LovyanGFX)**:
  - Sprite 16-bit trên 8MB PSRAM, **font tiếng Việt VLW có dấu (`14px / 19px / 50px`) kết hợp font tiếng Trung (`efontCN_16` / `efontCN_24`)** với bộ dựng văn bản hỗn hợp Việt–Trung UTF-8 (hiển thị mượt tiêu đề nhạc AirPlay, tiêu đề YouTube/TikTok tiếng Trung, tin tức và **thẻ từ vựng Hán tự HSK cỡ 24px kèm Pinyin & nghĩa** trên Trang 5).
  - **5 trang xoay vòng / khóa trang qua nút BOOT**: *Trang chủ (Đồng hồ + Thời tiết + HSK / Trạng thái đang phát)* → *Giám sát PC* → *Thời tiết & Tin mới VNExpress* → *Hệ thống (IP/PSRAM/LittleFS)* → *Tiến độ HSK 1–9 + Thẻ chữ Trung / Pomodoro*. (Khi khóa trang qua `BOOT`, vẫn xem được mọi trang kể cả lúc AirPlay đang phát).
  - **Đổi Wi-Fi mọi lúc bằng nút BOOT**: Nút `BOOT` (`GPIO 0`) dùng bộ lọc chống nhiễu **24 ms liên tiếp**; nhấn giữ **5 giây** (có thanh tiến trình trên màn hình và chờ thả nút an toàn trước khi khởi động lại để tránh kẹt ROM Download Mode) để mở lại cổng cấu hình Wi-Fi **`N16R8-Companion-Setup`**.
  - **Kết nối bền bỉ & Tiết kiệm pin thông minh**: Bảo vệ thông tin Wi-Fi router trong NVS (tự dò lại router định kỳ khi đang fallback AP), lưu `srs.bin` nguyên tử, tự giảm độ sáng (`BL_IDLE`) sau 60s không tương tác hoặc ban đêm (`22:30–06:30`), và giữ `BOOT`/LilyLink phản hồi tức thì ngay cả khi đang stream nhạc offline.
- **Chế độ đôi trong mục `LilyGO` trên SuperMini**:
  1. **Ghép nối LilyGO T-Display-S3**: Quét UDP (`8895`), lưu IP 1 chạm (`lily_ip`), chiếu giao diện & điều khiển thẻ từ xa qua TCP (`8896`).
  2. **Kho HSK 1–9 trên N16R8** (`11.504` thẻ + `2.972` glyph Hán 48×48 + SRS lưu Flash):
     - **Học thẻ Flashcard**: Tích chọn cấp `Tất cả / HSK 1..6 / HSK 7–9`, lật thẻ, hiện Pinyin, ví dụ song ngữ lớn (`efontCN_24` / `efontCN_16`), phát âm TTS tức thì qua LilyLink (`TCP 8899`) không lưu rác Flash.
     - **Trắc nghiệm Quiz 4 đáp án**: Chọn riêng cấp độ HSK, tính chuỗi & điểm, prefetch âm thanh câu kế tiếp (`TTFA ~12 ms`).
     - **Nghe thụ động (Audio Loop)**: Tự động đọc tuần tự Từ vựng → Câu ví dụ theo cấp HSK đã chọn, đồng bộ nhịp streaming qua ring buffer 96 KB mượt mà.
     - **Quản lý & Reset tiến độ SRS**: Bấm **`OK` 2 lần** trong mục *Reset tiến độ* trên SuperMini hoặc chọn cấp cần reset/sao lưu/khôi phục file `srs.bin` trên Web Portal.
- **Hoạt động độc lập khi tắt PC / mất Router**: Tự mở điểm phát **SoftAP `N16R8-Direct`** (`192.168.4.1`) để SuperMini tự bám vào học HSK, xem thời tiết cache & nghe nhạc offline IMA-ADPCM (`http://n16r8.local/`).

### 💻 Điều khiển PC, Đồng hồ 7 trang & 12 Mini-Game 60 FPS Độc Lập
- **Mở App PC / Phím tắt PC**: Mở/đóng app (bấm `2×OK` hoặc `Phải` để đóng), chụp màn hình PC, khóa màn hình, media, âm lượng PC.
- **Đồng hồ 7 trang (`clock_tools.h`)**:
  - **Trang 0–3**: Đồng hồ + Âm lịch + Thời tiết → Dự báo 5 ngày → Lịch tháng → Giám sát PC (CPU / RAM / Disk / Mạng + biểu đồ sparkline).
  - **Trang 4 — Bấm giờ (Stopwatch, tối đa `999:59:59.9`)**: `OK` chạy/dừng, `Lên` ghi vòng (tối đa 4 vòng gần nhất), `Xuống` đặt lại.
  - **Trang 5 — Hẹn giờ (Countdown Timer, tối đa `999:59:59`)**: 8 mốc nhanh (`1p, 5p, 10p, 15p, 25p, 30p, 1h, 2h`); chọn trực tiếp `Giờ / Phút / Giây / Bắt đầu / Mốc nhanh` (`Trái/Phải/Lên/Xuống`) → **`OK`** khóa chỉnh (viền vàng + `▲/▼`) → **`Lên/Xuống`** đổi giá trị (tăng tốc `+1/+5/+10` ở ô Giờ) → **`OK`** xác nhận (`Back` hủy). Khi hết giờ tự phát chuông 3 nốt I2S, hiện modal cảnh báo toàn màn hình và nháy LED RGB.
  - **Trang 6 — Báo thức hằng ngày (`HH:MM`, lưu NVS)**: Cùng cơ chế `OK -> Lên/Xuống -> OK` để chỉnh giờ/phút và bật/tắt báo thức, hiển thị đếm ngược theo giờ NTP, chuông 3 nốt I2S + modal toàn màn hình khi đến giờ.
- **12 Mini-Game 60 FPS (chơi offline không cần Wi-Fi)**: *Rắn săn mồi*, *Xếp gạch (Tetris có bóng rơi)*, *Chim bay*, *2048*, *Phá gạch (Breakout)*, *Khủng long chạy*, *Bắn phi thuyền*, *Bóng bàn AI*, *Đẩy thùng (Sokoban)*, *Cờ Caro AI (9×9)*, *Lật thẻ nhớ*, *Dò mìn* — lưu kỷ lục vào NVS.

---

## 2. Sơ đồ đấu nối chân (Pinout)

### A. ESP32-S3 SuperMini (Mạch chính)

#### Màn hình TFT 2.0" ST7789V (320×240, SPI 80 MHz)
| Chân ST7789V | Chân SuperMini | Ghi chú |
|---|---|---|
| VCC / GND | `3V3` / `GND` | Nguồn 3.3V & Mass chung |
| SCL / SCK | `GPIO 12` | SPI Clock |
| SDA / MOSI | `GPIO 11` | SPI Data |
| CS | `GPIO 10` | Chip Select |
| DC / RS | `GPIO 9` | Data/Command |
| RES / RST | `GPIO 8` | Reset |
| BLK / LED | `3V3` | Đèn nền (`TFT_BL_PIN = -1`) |

#### Module âm thanh MAX98357A (I2S) & LED RGB
| Chân linh kiện | Chân SuperMini | Ghi chú |
|---|---|---|
| MAX98357A `VIN / GND` | `5V` *(khuyên dùng)* / `GND` | Cấp `5V` giúp loa khỏe và ít rè |
| MAX98357A `BCLK / LRC / DIN` | `GPIO 5 / GPIO 6 / GPIO 4` | I2S Audio 22050Hz |
| LED RGB WS2812 | `GPIO 48` | LED tích hợp sẵn trên mạch |

#### 6 Nút nhấn điều hướng (`INPUT_PULLUP`, nối giữa GPIO và `GND`)
| Nút nhấn | GPIO | Thao tác đặc biệt |
|---|---|---|
| **LÊN (UP)** | `GPIO 1` | Cuộn / Tăng âm lượng / Chuyển clip TikTok trước |
| **XUỐNG (DOWN)** | `GPIO 2` | Cuộn / Giảm âm lượng / Chuyển clip TikTok kế |
| **TRÁI (LEFT)** | `GPIO 3` | Tua lùi / Tích chọn cấp / Quên thẻ |
| **PHẢI (RIGHT)** | `GPIO 7` | Tua tới / Bật-tắt TTS / Nhớ thẻ / Yêu thích |
| **XÁC NHẬN (OK)** | `GPIO 13` | Xác nhận / Tạm dừng · `2×OK` xoay TikTok hoặc đóng App PC |
| **QUAY LẠI (BACK)** | `GPIO 44` *(RX)* | Quay lại / Ẩn nhạc chạy nền / Hủy Wi-Fi Portal |
| **BOOT** | `GPIO 0` | Nút BOOT sẵn trên mạch · Giữ **5 giây** mở Wi-Fi Portal (`ESP32-YouTube-Setup`, bấm `BACK` để hủy) |

### B. ESP32-S3 N16R8 Companion Node
| Linh kiện | Chân N16R8 | Ghi chú |
|---|---|---|
| TFT 1.54" 240×240 `SCL / SDA` | `GPIO 42 / GPIO 41` | SPI 40 MHz (`SPI2_HOST`) |
| TFT `RST / DC / CS / BL` | `GPIO 10 / 9 / 8 / 18` | Hỗ trợ điều chỉnh độ sáng PWM qua chân `BL=18` |
| Nút **BOOT** | `GPIO 0` | Bấm ngắn đổi trang TFT (`0..4` & Auto) · Giữ **5 giây** mở Portal `N16R8-Companion-Setup` |
| LED RGB WS2812 | `GPIO 48` | Báo trạng thái Wi-Fi / PC / LilyLink S3 Mini (tắt ban đêm) |

---

## 3. Hướng dẫn thao tác nhanh

- **Đổi mạng Wi-Fi (cả 2 mạch)**: Giữ nút **`BOOT` (`GPIO 0`) 5 giây** cho đến khi màn hình báo *"Hãy thả nút BOOT"*, rồi nhả tay để mở cổng AP (`ESP32-YouTube-Setup` trên SuperMini, `N16R8-Companion-Setup` trên N16R8). Trên SuperMini có thể bấm **`BACK`** để hủy hoặc vào `Cài đặt → Cài đặt Wi-Fi`.
- **Chỉnh EQ âm thanh**: Vào `Cài đặt → Âm thanh (EQ)` trên SuperMini để đổi tức thì giữa 4 chế độ (`Ấm / Bass+`, `Bass mạnh`, `Dịu tai`, `Nguyên bản`).
- **YouTube / Nhạc**: `Lên/Xuống` chỉnh âm lượng · `Trái/Phải` tua · `OK` phát/dừng · `Back` thoát *(giữ phát nền nếu đang nghe nhạc)*.
- **AirPlay (`Airplay-S3`)**: Chọn `Airplay-S3` trên iPhone/Mac để tự kết nối & mở trình phát nhạc FFT · `Lên/Xuống` chỉnh âm lượng trên SuperMini · `Back` ngắt kết nối AirPlay với iPhone.
- **TikTok Feed**: `Lên/Xuống` chuyển clip trước/kế · `Trái/Phải` giảm/tăng âm lượng · `OK` tạm dừng · **`2×OK`** xoay khung hình `0° / 90° / 180° / 270°` · `Back` thoát.
- **Đồng hồ 7 trang**:
  - **Trang 0–3**: `Trái/Phải` chuyển trang · Trang Lịch (2) dùng `Lên/Xuống` đổi tháng.
  - **Trang 4 (Bấm giờ)**: `OK` chạy/dừng · `Lên` ghi vòng · `Xuống` đặt lại.
  - **Trang 5 (Hẹn giờ)**: `Trái/Phải/Lên/Xuống` chọn `Giờ / Phút / Giây / Bắt đầu / Mốc nhanh` → `OK` vào chế độ chỉnh (`Lên/Xuống` đổi giá trị, `OK` xác nhận, `Back` hủy) · Khi đang đếm: `OK` tạm dừng/tiếp, `Xuống` đặt lại.
  - **Trang 6 (Báo thức)**: `Trái/Phải/Lên/Xuống` chọn `Giờ / Phút / Đang bật-tắt` → `OK` vào chế độ chỉnh (`Lên/Xuống` đổi, `OK` xác nhận & lưu NVS) hoặc bật/tắt báo thức.
  - *(Khi chuông Hẹn giờ / Báo thức kêu: bấm **nút bất kỳ** để tắt thông báo).*
- **HSK 1–9 / LilyGO (`LILY_VIEW`)**:
  - **Sảnh bộ thẻ / Chọn cấp**: `Lên/Xuống` chọn cấp · `Trái` tích chọn bộ thẻ · `Phải` bật/tắt tự phát âm (`TTS`) · `OK` bắt đầu · `Back` quay lại.
  - **Mặt trước (`front`)**: `Lên/Xuống` chỉnh âm lượng · `Trái` hiện Pinyin · `Phải` đọc từ · `OK` lật thẻ.
  - **Mặt sau (`back`) / Ví dụ (`example`)**: `Lên/Xuống` chỉnh âm lượng · `Trái` **Quên** · `Phải` **Nhớ** · `OK` mở câu ví dụ / đọc câu ví dụ.
  - **Quiz 4 đáp án**: `Lên / Xuống / Trái / Phải` chọn đáp án A/B/C/D · `OK` nghe lại phát âm · `Back` về màn chọn cấp.
  - **Reset tiến độ (`reset_pick`)**: `Lên/Xuống` chọn cấp cần xóa · **`OK` 2 lần** xác nhận reset.

---

## 4. Kiến trúc cổng mạng & Cấu trúc thư mục

### Cổng kết nối trong LAN
| Cổng | Giao thức | Thành phần | Chức năng |
|---|---|---|---|
| `80` | HTTP | N16R8 Companion | Web Portal (`http://n16r8.local/`), kho nhạc ADPCM, TTS, sao lưu/reset SRS |
| `5000` | TCP (RTSP) | N16R8 Companion | Máy chủ RAOP / AirPlay (`Airplay-S3`) nhận điều khiển từ iPhone/Mac |
| `6000–6002` | UDP (RTP) | N16R8 Companion | Nhận luồng âm thanh ALAC (Data / Control / Timing) qua AirPlay |
| `8000` | HTTP | PC Server | Web Dashboard điều khiển & cấu hình (`http://localhost:8000`) |
| `8888` | TCP | PC Server ↔ SuperMini | Kênh lệnh, danh sách, audio PCM & điều khiển |
| `8889` | UDP | LAN Discovery | Tự động tìm PC Server (`ESPYT_DISCOVER`) |
| `8890` | UDP | PC Server → SuperMini | Truyền luồng khung hình video JPEG tốc độ cao |
| `8895` | UDP | Telemetry / Discovery | PC telemetry → N16R8 & dò thiết bị LilyGO (`LILYFC_DISCOVER`) |
| `8896` | UDP/TCP | N16R8 / LilyGO | Discovery N16R8 (`ESPYT_COMPANION_DISCOVER`) & Link LilyGO |
| `8897` | TCP | N16R8 → SuperMini | Cầu nối truyền luồng âm thanh PCM AirPlay từ N16R8 sang SuperMini |
| `8898` | UDP | N16R8 → SuperMini | Tín hiệu đánh thức tự động mở trình phát AirPlay trên SuperMini |
| `8899` | TCP | N16R8 ↔ SuperMini | Giao thức **LilyLink** truyền thẻ HSK, bitmap 48×48 & luồng TTS PCM |

### Cấu trúc dự án
```text
esp32s3supermini-youtube-player/
├── firmware/                       # Firmware ESP32-S3 SuperMini (PlatformIO)
│   ├── platformio.ini              # 4MB QIO Flash, 2MB PSRAM, tối ưu -O3
│   ├── include/
│   │   ├── config.h                # Placeholder Wi-Fi, chân GPIO, buffer PSRAM & cổng mạng
│   │   ├── display_driver.h        # Driver ST7789V 2.0" hiệu chuẩn VCOM & Gamma
│   │   ├── protocol.h              # Giao thức gói tin nhị phân PC <-> SuperMini
│   │   └── vn_fonts.h              # Font tiếng Việt VLW (14px, 19px, 50px + Pinyin)
│   └── src/
│       ├── main.cpp                # WiFiManager non-blocking + fallback N16R8-Direct, chờ thả BOOT, LED RGB
│       ├── audio_dsp.h             # DSP 4 tầng: RBJ Biquad EQ, tăng ấm bass sóng hài bậc 2 & soft-knee limiter
│       ├── av_player.cpp/.h        # Giải mã JPEG, I2S, FFT 32-band, TikTok swipe, AirPlay bridge, tạm dừng video & mixer TTS
│       ├── button_debounce.h       # Bộ lọc chống nhiễu EMI 24 ms liên tiếp & đếm giữ BOOT (C++11 thuần)
│       ├── buttons.cpp/.h          # Quét 6 nút + BOOT (GPIO 0), heldMask() & lặp phím
│       ├── clock_tools.h           # State machine Bấm giờ (999h), Hẹn giờ (999h) & Báo thức
│       ├── display_ui.cpp/.h       # Giao diện & animation 60 FPS, khóa đích mạng, BOOT hold overlay & AP Portal
│       ├── games.cpp/.h            # Game 1–4 (Snake, Tetris, Flappy, 2048)
│       ├── games_extra.cpp         # Game 5–12 (Breakout, Dino, Shooter, Pong, Sokoban, Caro, Memory, Mines)
│       ├── lily_client.cpp/.h      # Client LilyLink UDP/TCP + Keepalive & tự nối lại
│       ├── wifi_client.cpp/.h      # Client PC Server + fallback offline sang N16R8
│       ├── telex.h                 # Bộ gõ Telex & UTF-8
│       └── lunar.h                 # Lịch Âm dương & Can Chi
├── n16r8_companion/                # Firmware ESP32-S3 N16R8 Companion (PlatformIO)
│   ├── platformio.ini              # 16MB QIO Flash, 8MB Octal PSRAM (qio_opi)
│   ├── partitions_16mb.csv         # Bảng phân vùng 16MB (LittleFS ~13MB cho HSK & nhạc)
│   ├── include/
│   │   ├── config.h                # Placeholder Wi-Fi, chân TFT 1.54", mDNS & cổng
│   │   └── vn_fonts.h              # Font tiếng Việt VLW (14px, 19px, 50px)
│   └── src/
│       ├── main.cpp                # WiFi + N16R8-Direct AP fallback, mDNS, lọc BOOT 24 ms & giữ 5s mở Portal
│       ├── airplay_receiver.cpp/.h # Máy chủ RAOP/AirPlay-S3 (RSA/AES, 15-tap Hamming FIR, jitter ring, bridge TCP 8897)
│       ├── alac_decoder.cpp/.h     # Bộ giải mã âm thanh lossless ALAC thuần C++
│       ├── hsk_engine.cpp/.h       # Bộ máy Anki HSK 1–9, lưu SRS nguyên tử, xem trước HSK & LilyLink TCP 8899
│       ├── tts_synth.cpp/.h        # Tổng hợp TTS HTTPS + RAM cache + hàng đợi prefetch
│       ├── https_worker.cpp/.h     # Đồng bộ thời tiết Open-Meteo & tin VNExpress (Core 0)
│       ├── oled_dashboard.cpp/.h   # Giao diện ST7789 240×240 5 trang, dựng Việt–Trung (efontCN_16/24) & tiết kiệm pin
│       ├── companion_store.cpp/.h  # Lưu trữ LittleFS & giải mã IMA-ADPCM 4:1
│       └── web_portal.cpp/.h       # Web Portal cấu hình, nạp nhạc offline & sao lưu SRS
├── server/                         # PC Python Server & Web Dashboard
│   ├── server.py                   # Asyncio TCP/UDP/HTTP Server & xác thực Web UI
│   ├── youtube_service.py          # Tìm kiếm, đề xuất, Radio & pipeline FFmpeg (highpass 60 Hz bảo vệ loa)
│   ├── tiktok_service.py           # Lấy feed TikTok For You, prefetch & xoay khung hình
│   ├── pc_control_service.py       # Điều khiển app, tiến trình & phím tắt PC
│   ├── tts_service.py              # Tổng hợp giọng đọc TTS
│   ├── weather_service.py          # Thời tiết & dự báo 5 ngày
│   ├── storage.py                  # Lưu trữ cài đặt, lịch sử, yêu thích
│   └── web/                        # Giao diện Web Dashboard (HTML/CSS/JS)
└── tools/
    └── build_hsk_assets.py         # Tool tạo cards.tsv & font48.bin từ bộ thẻ Anki .apkg
```

---

## 5. Cài đặt, Biên dịch & Khởi chạy

### A. Chuẩn bị thông tin Wi-Fi
Trước khi biên dịch, điền tên & mật khẩu Wi-Fi của bạn vào 2 file cấu hình (hoặc để mặc định và dùng cổng Wi-Fi Portal trên mạch):
- [`firmware/include/config.h`](firmware/include/config.h): `WIFI_SSID`, `WIFI_PASSWORD` *(tùy chọn `SERVER_HOST`)*.
- [`n16r8_companion/include/config.h`](n16r8_companion/include/config.h): `WIFI_SSID`, `WIFI_PASSWORD`.

### B. Biên dịch & Nạp Firmware (PlatformIO)
1. **ESP32-S3 SuperMini**:
   ```bash
   cd firmware
   pio run -t upload
   ```
2. **ESP32-S3 N16R8 Companion**:
   ```bash
   cd n16r8_companion
   pio run -t upload
   ```
   > **Lưu ý dữ liệu LittleFS trên N16R8**: Khi đã nạp kho thẻ HSK (`cards.tsv`, `font48.bin`, `srs.bin`) và nhạc offline vào LittleFS (~13 MB), chỉ chạy `pio run -t upload` để cập nhật firmware (không chạy `uploadfs` nếu không muốn ghi đè tiến độ học và nhạc). Để tạo bộ thẻ từ file `.apkg`, dùng [`tools/build_hsk_assets.py`](tools/build_hsk_assets.py) và tải lên qua Web Portal **`http://n16r8.local/`**.

### C. Chạy PC Server
1. Cài **Python 3.10+**, **FFmpeg** (có trong `PATH`) và các thư viện cần thiết:
   ```bash
   pip install yt-dlp psutil pillow
   ```
2. Khởi chạy server:
   ```bash
   cd server
   python server.py
   ```
3. Mở Web Dashboard tại **`http://localhost:8000`** (mật khẩu mặc định: **`1510`**) và cho phép **Python** qua **Windows Firewall (Private Network)** trên các cổng `8000`, `8888`, `8889`, `8890`.
