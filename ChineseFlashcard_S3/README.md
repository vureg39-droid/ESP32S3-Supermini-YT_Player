# Máy học Flashcard Tiếng Trung Thông Minh (LILYGO T-Display-S3 — PlatformIO)

Dự án máy học Flashcard tiếng Trung sử dụng thuật toán lặp lại ngắt quãng **SRS kiểu Anki (SM-2)** trên bo mạch **LILYGO T-Display-S3 (ESP32-S3R8, 16MB Flash, 8MB OPI PSRAM, màn hình ST7789V 1.9" 320×170 giao tiếp song song 8-bit)**, phát triển chuẩn **PlatformIO**, đi kèm bộ công cụ Python bóc tách trực tiếp Anki `.apkg` / `.csv` / `.json`, tạo font LVGL và server đồng bộ cục bộ qua LAN.

> **Hướng dẫn sử dụng chi tiết:** Xem đầy đủ thao tác học, đánh dấu Thuộc lâu, cài đặt và đồng bộ tại [HUONG_DAN_SU_DUNG.md](HUONG_DAN_SU_DUNG.md).

---

## 1. Cấu trúc thư mục

```text
ChineseFlashcard_S3/
├── firmware/
│   └── ChineseFlashcard_S3/          # Dự án PlatformIO (board: lilygo-t-display-s3)
│       ├── platformio.ini            # Cấu hình PlatformIO (OPI PSRAM, LittleFS, libs)
│       ├── include/
│       │   ├── lv_conf.h             # Cấu hình LVGL v8.3.11 (LV_COLOR_16_SWAP = 1)
│       │   ├── PinConfig.h           # Toàn bộ sơ đồ chân LILYGO T-Display-S3
│       │   ├── StorageManager.h      # LittleFS + PSRAM + lưu nhị phân progress.bin
│       │   ├── TimeManager.h         # Đồng bộ NTP (UTC+7) + duy trì ngày học offline
│       │   ├── SRSEngine.h           # Thuật toán SM-2 & hàng đợi ôn tập theo cấp độ
│       │   ├── DisplayUI.h           # Arduino_GFX (PAR8Q) + LVGL + AW9364 16 mức + ADC pin
│       │   └── WebPortal.h           # Wi-Fi STA / SoftAP "Flashcard-S3" + đồng bộ HTTP
│       ├── src/
│       │   ├── main.cpp              # State machine chính & Deep Sleep
│       │   ├── StorageManager.cpp
│       │   ├── TimeManager.cpp
│       │   ├── SRSEngine.cpp
│       │   ├── DisplayUI.cpp
│       │   ├── WebPortal.cpp
│       │   └── fonts/                # font_hanzi_48.c (2.973 chữ Hán) & font_ui_18.c (3.359 ký tự)
│       └── data/
│           └── vocab.txt             # Dữ liệu từ vựng + câu ví dụ (nạp vào LittleFS)
├── tools/
│   ├── prepare_vocab.py              # Bóc tách .apkg / .txt / .csv / .json + tạo charset
│   ├── build_lvgl_font.py            # Tạo font C LVGL v8.3 từ TTF/OTF (không cần Node.js)
│   ├── hsk_common_chars.txt
│   └── vocab_sample.txt              # 90 từ mẫu HSK 1–9 (UTF-8 không BOM)
├── server/
│   ├── requirements.txt              # Flask + zstandard
│   └── app.py                        # Server LAN (CRUD, import .apkg, backup progress.bin)
├── start_server.bat                  # Nhấp đúp để chạy nhanh LAN server
└── README.md
```

---

## 2. Sơ đồ chân & Điều khiển 2 nút bấm

| Thành phần | GPIO | Ghi chú |
| --- | --- | --- |
| LCD Parallel `D0–D7` | `39, 40, 41, 42, 45, 46, 47, 48` | Bus 8-bit `Arduino_ESP32PAR8Q` |
| LCD `CS / DC / WR / RD / RST` | `6 / 7 / 8 / 9 / 5` | Màn hình ST7789V 170×320 xoay ngang `320×170` |
| Đèn nền (`BL`) | `38` | Giao thức xung số **AW9364 16 mức** (20%..100%) |
| Cấp nguồn (`PIN_POWER_ON`) | `15` | Set `OUTPUT` + `HIGH` ngay đầu `setup()` để chạy pin LiPo |
| Đo áp pin (`PIN_BAT_VOLT`) | `4` | ADC qua cầu chia áp 1/2 (`3.3V – 4.2V`) |
| `BTN_LEFT` / `BTN_RIGHT` | `0` / `14` | Active LOW, `INPUT_PULLUP`, đánh thức khỏi Deep Sleep |

### Hướng dẫn thao tác nút

| Trạng thái | `BTN_LEFT` (GPIO 0) | `BTN_RIGHT` (GPIO 14) |
| --- | --- | --- |
| **Sảnh chính (`STATE_HOME`)** | Bấm 1 lần: Chọn cấp độ HSK tiếp theo<br>Giữ lâu: Mở Cài đặt | Bấm 1 lần: **Vào học** cấp độ đang chọn<br>Giữ lâu: Mở Đồng bộ Wi-Fi |
| **Mặt trước (`STATE_FRONT`)** | Bấm 1 lần: Hiện/ẩn gợi ý Pinyin<br>Giữ lâu: Quay về **Sảnh chính** | Bấm 1 lần: Lật thẻ xem nghĩa<br>Giữ lâu: Mở Đồng bộ Wi-Fi |
| **Mặt sau (`STATE_BACK`)** | Bấm 1 lần: **Quên** (học lại trong phiên)<br>Bấm 2 lần: **Khó** (`×1.2` ngày)<br>Giữ lâu: Quay về **Sảnh chính** | Bấm 1 lần: **Nhớ** (`1d → 6d → ×ease`, tức thì 0 ms)<br>Giữ lâu: **Xem trọn câu ví dụ** |
| **Mặt trước / sau** | **Nhấn giữ đồng thời `[L + R]` (~0.3s)** | **Đánh dấu Thuộc lâu ngay** (chu kỳ ≥ `30` ngày) |
| **Hoàn thành (`STATE_DONE`)** | Bấm 1 lần: Về **Sảnh chính**<br>Giữ lâu: Mở Cài đặt | Bấm 1 lần: Học thêm `+10` thẻ<br>Giữ lâu: Mở Đồng bộ Wi-Fi |
| **Đồng bộ (`STATE_WEBSYNC`)** | Bấm 1 lần: Về **Sảnh chính** & tắt Wi-Fi | Bấm 1 lần: Sync LAN (`NTP → vocab → backup`) |
| **Cài đặt (`STATE_SETTINGS`)** | Bấm 1 lần: Chuyển mục (7 mục hệ thống)<br>Giữ lâu: Lưu & quay lại | Bấm 1 lần: Thay đổi giá trị / kích hoạt mục |

---

## 3. Biên dịch & Nạp bằng PlatformIO

### A. Trên VS Code (Extension PlatformIO IDE)
1. Mở VS Code → **PlatformIO → Open Project** → chọn thư mục `firmware/ChineseFlashcard_S3`.
2. PlatformIO tự tải đúng thư viện (`GFX Library for Arduino`, `lvgl@8.3.11`) và cấu hình sẵn `lilygo-t-display-s3` (16MB Flash, 8MB OPI PSRAM, 6.5MB APP, 3.5MB LittleFS).
3. Nạp dữ liệu từ vựng (`data/vocab.txt`): mở tab **PlatformIO → Project Tasks → lilygo-t-display-s3 → Platform → Upload Filesystem Image**.
4. Nạp firmware: bấm **PlatformIO: Upload** (biểu tượng mũi tên `→` dưới thanh trạng thái).

### B. Hoặc bằng dòng lệnh PlatformIO CLI
```bash
cd firmware/ChineseFlashcard_S3

# Biên dịch kiểm tra
pio run

# Nạp firmware lên mạch
pio run -t upload

# Nạp phân vùng LittleFS (data/vocab.txt)
pio run -t uploadfs

# Xem log Serial
pio device monitor
```

---

## 4. Chuẩn hóa từ vựng (`.apkg` / `.csv` / `.json`) & Tạo Font

1. Chạy script Python chuẩn hóa từ vựng (hỗ trợ trực tiếp file Anki `.apkg`, Anki `.txt`, `.csv`, `.json` HSK):
   ```bash
   python tools/prepare_vocab.py "duong_dan_toi_file.apkg" --out-dir server/data
   ```
   - Để nối thêm bộ từ mới vào `vocab.txt` đang dùng và gắn nhãn cấp độ mà **không làm mất ID SRS cũ**:
     ```bash
     python tools/prepare_vocab.py nguon_hsk4.csv --category "HSK 4" --merge server/data/vocab.txt --out-dir server/data
     ```
2. Tạo lại font bằng `tools/build_lvgl_font.py` (hoặc `lv_font_conv`) khi có thêm chữ Hán mới — xem hướng dẫn tại [src/fonts/README_FONTS.md](firmware/ChineseFlashcard_S3/src/fonts/README_FONTS.md).

---

## 5. Chạy Server Đồng Bộ LAN (`server/app.py`)

Nhấp đúp [start_server.bat](start_server.bat) hoặc chạy:
```bash
cd server
pip install -r requirements.txt
python app.py
```

- Mở trình duyệt tại `http://127.0.0.1:5000` để xem/tìm kiếm/thêm/sửa từng từ kèm câu ví dụ, hoặc upload trực tiếp file `.apkg` / `.csv` / `.json`.
- Trên mạch T-Display-S3, giữ **`BTN_RIGHT`** để vào `STATE_WEBSYNC` (lần đầu phát Wi-Fi `Flashcard-S3`, mật khẩu `12345678`, cấu hình tại `http://192.168.4.1`), rồi bấm **`BTN_RIGHT`** 1 lần để đồng bộ giờ NTP, tải `vocab.txt` mới nhất và sao lưu `progress.bin`.
