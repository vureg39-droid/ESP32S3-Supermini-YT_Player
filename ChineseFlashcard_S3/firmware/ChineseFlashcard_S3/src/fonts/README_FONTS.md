# Hướng dẫn tạo Font LVGL thật cho ESP32-S3 (PlatformIO)

Hai file `font_hanzi_48.c` và `font_ui_18.c` trong `src/fonts/` đã được tạo sẵn phủ **100%** ký tự HSK 1–9 (2.973 chữ Hán + 3.359 ký tự ví dụ/Pinyin/Tiếng Việt). Nếu sau này bạn mở rộng thêm nhiều chữ Hán mới, hãy tạo lại 2 file này theo hướng dẫn dưới đây.

## 1. Chuẩn bị file font nguồn
- **Chữ Hán & UI (`Noto Sans SC`):** Có sẵn trên Windows tại `C:\Windows\Fonts\Noto Sans SC (TrueType).otf` (hoặc tải `NotoSansSC-Regular.ttf`).

## 2. Chạy `prepare_vocab.py` và tạo lại file font C
Từ thư mục gốc dự án:
```bash
python tools/prepare_vocab.py server/data/vocab.txt --out-dir tools/out
```

Sau đó chọn 1 trong 2 cách để xuất vào `firmware/ChineseFlashcard_S3/src/fonts/`:
- **Cách 1 (Python thuần có sẵn, không cần Node.js):**
  ```bash
  python tools/build_lvgl_font.py --font "C:\Windows\Fonts\Noto Sans SC (TrueType).otf" --size 38 --bpp 2 --name font_hanzi_48 --charset-file tools/out/charset_hanzi.txt -o firmware/ChineseFlashcard_S3/src/fonts/font_hanzi_48.c
  python tools/build_lvgl_font.py --font "C:\Windows\Fonts\Noto Sans SC (TrueType).otf" --size 14 --bpp 2 --name font_ui_18 --charset-file tools/out/charset.txt -o firmware/ChineseFlashcard_S3/src/fonts/font_ui_18.c
  ```
- **Cách 2 (Node.js):** chạy 2 câu lệnh `npx lv_font_conv ...` mà `prepare_vocab.py` tự in ra (PlatformIO tự động biên dịch toàn bộ `.c` trong `src/fonts/`).
