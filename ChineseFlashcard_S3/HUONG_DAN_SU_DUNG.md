# Hướng Dẫn Sử Dụng — Máy Học Flashcard Tiếng Trung (LILYGO T-Display-S3)

Tài liệu hướng dẫn chi tiết cách vận hành, đánh dấu từ vựng, tùy chỉnh hệ thống, đồng bộ dữ liệu qua LAN và nạp lại firmware trên bo mạch **LILYGO T-Display-S3** (ESP32-S3R8, 16MB Flash, 8MB PSRAM, màn hình ngang 320×170).

---

## 1. Làm quen với phần cứng & bố cục màn hình

### Vị trí 2 nút bấm vật lý (khi cầm màn hình xoay ngang)
- **`[L]` — Nút Trái (`GPIO 0`, nút `BOOT`)**: thao tác gợi ý, **Quên / Khó**, chuyển mục, chọn cấp độ.
- **`[R]` — Nút Phải (`GPIO 14`, nút `KEY`)**: lật thẻ, **Nhớ / Dễ**, xác nhận, đồng bộ Wi-Fi.
- **Nhấn giữ đồng thời `[L + R]` (~0,3 giây)**: **Đánh dấu Đã thuộc lâu ngay lập tức** cho thẻ đang học.
- **Nút `RST` (cạnh bên)**: khởi động lại mạch hoặc đánh thức khi đang Deep Sleep (cả `[L]` và `[R]` cũng đánh thức được mạch).

### Bố cục hiển thị 320×170
1. **Thanh trên cùng (23 px):**
   - Góc trái: `Ôn: <số thẻ đến hạn> | Mới: <số thẻ mới>` (hoặc tên màn hình hiện tại).
   - Ở giữa: cấp độ đang học (ví dụ `HSK 1`..`HSK 7-9`, hoặc `Tất cả`).
   - Góc phải: hiển thị **`USB`** (màu xanh lam) khi cắm vào **cổng USB máy tính/laptop** có truyền dữ liệu; hiển thị **`% pin`** (chuẩn đường cong xả **pin LiPo 500mAh**: xanh lá > 45%, vàng ≤ 45%, đỏ ≤ 20%) khi **chạy bằng pin** hoặc khi **cắm cục sạc tường / sạc dự phòng**.
2. **Thanh tiến độ (2 px ngay dưới thanh trên):** hiển thị tỷ lệ hoàn thành phiên học hiện tại.
3. **Vùng thẻ trung tâm:** khung thẻ bo góc chứa chữ Hán lớn, Pinyin, nghĩa tiếng Việt và câu ví dụ song ngữ (nếu có).
4. **Thanh dưới cùng (26 px):** luôn gợi ý chức năng của `[L]` bên trái và `[R]` bên phải; đồng thời nháy dải màu phản hồi khi chấm thẻ:
   - **Đỏ**: Quên | **Vàng**: Khó | **Xanh lá**: Nhớ | **Ngọc bích**: Thuộc lâu.

---

## 2. Bảng thao tác đầy đủ theo từng màn hình

> Khi bật máy, thiết bị vào thẳng **Sảnh chính (`STATE_HOME`)** với toàn bộ danh mục cấp độ **HSK 1 .. HSK 7-9** và **Tất cả** hiển thị ngay bên phải màn hình, giúp chọn nhanh cấp độ trước khi vào học.

### A. Sảnh chính (`STATE_HOME` — Màn hình khởi động)

| Thao tác | Chức năng |
| --- | --- |
| Bấm 1 lần `[L]` | Di chuyển xuống cấp độ HSK tiếp theo (0 ms) |
| Giữ `[L]` (~0,5s) | Mở **Cài đặt hệ thống** |
| Bấm 1 lần `[R]` | **Vào học** cấp độ đang chọn |
| Giữ `[R]` (~0,5s) | Mở **Đồng bộ Wi-Fi & Web Portal** |

### B. Khi đang học thẻ (`STATE_FRONT` & `STATE_BACK`)

| Màn hình | Thao tác | Chức năng |
| --- | --- | --- |
| **Mặt trước** | Bấm 1 lần `[L]` | Bật / tắt gợi ý **Pinyin** (0 ms) |
| **Mặt trước** | Giữ `[L]` (~0,5s) | Quay về **Sảnh chính** (đổi cấp độ HSK) |
| **Mặt trước** | Bấm 1 lần `[R]` | **Lật thẻ** sang mặt sau (0 ms) |
| **Mặt trước** | Giữ `[R]` (~0,5s) | Mở **Đồng bộ Wi-Fi & Web Portal** |
| **Mặt trước hoặc sau** | **Nhấn giữ đồng thời `[L + R]` (~0,3s)** | **Đánh dấu Thuộc lâu ngay** (nhảy tối thiểu `30d`, hiện thông báo `✓ Đã thuộc lâu (...)`) |
| **Mặt sau** | Bấm 1 lần `[L]` | **Quên** (`Again`) — đặt lại từ, đưa xuống sau 3 thẻ để ôn lại ngay trong phiên |
| **Mặt sau** | Bấm 2 lần `[L]` | **Khó** (`Hard`) — lặp lại ngắn (`1d` hoặc `×1.2`) |
| **Mặt sau** | Giữ `[L]` (~0,5s) | Quay về **Sảnh chính** (đổi cấp độ HSK) |
| **Mặt sau** | Bấm 1 lần `[R]` | **Nhớ** (`Good`) — phản hồi tức thì `0 ms` (`1d → 6d → ×ease`) |
| **Mặt sau** | Giữ `[R]` (~0,5s) | Bật / tắt màn **Chi tiết câu ví dụ đầy đủ** |

> **Mẹo khi xem Chi tiết ví dụ:** Bấm `[L]` hoặc `[R]` bất kỳ (hoặc giữ `[R]`) để quay lại mặt sau thẻ mà không làm mất trạng thái chấm điểm.

### C. Các màn hình hoàn thành, cài đặt & đồng bộ

| Màn hình | `[L]` (Trái) | `[R]` (Phải) |
| --- | --- | --- |
| **Hoàn thành (`STATE_DONE`)** | Bấm 1 lần: Về **Sảnh chính**<br>Giữ lâu: Mở Cài đặt | Bấm 1 lần: Học thêm **`+10` từ**<br>Giữ lâu: Mở Đồng bộ Wi-Fi |
| **Cài đặt (`STATE_SETTINGS`)** | Bấm 1 lần: Chuyển xuống mục tiếp theo<br>Giữ lâu: **Lưu cài đặt & quay lại** | Bấm 1 lần: Đổi giá trị / kích hoạt mục đang chọn |
| **Đồng bộ Wi-Fi (`STATE_WEBSYNC`)** | Bấm 1 lần hoặc giữ: Thoát về Sảnh chính & tắt Wi-Fi | Bấm 1 lần: Đồng bộ LAN tự động (`NTP → Tải từ vựng → Sao lưu tiến độ`) |

---

## 3. Thuật toán SRS, "Thuộc lâu" & cơ chế lưu an toàn

- **Thuộc lâu là gì?** Một từ vựng được tính vào mục **Thuộc lâu** khi khoảng cách ôn tiếp theo (`interval`) đạt **từ 21 ngày trở lên**.
- **2 cách đưa từ sang Thuộc lâu:**
  1. **Tự động qua SRS:** Ôn đúng nhịp (`Nhớ` ~4 lần liên tiếp: `1d → 6d → 15d → 38d`).
  2. **Đánh dấu ngay (`[L + R]` giữ ~0,3s):** Phù hợp khi gặp từ bạn đã biết vững từ trước. Lệnh `GRADE_MASTERED` đặt chu kỳ lên tối thiểu **30 ngày** (hoặc **nhân đôi** nếu thẻ đã có chu kỳ ≥ 30 ngày, tối đa 10 năm), nâng nhẹ độ dễ (`ease >= 2.80`) và loại thẻ khỏi hàng đợi hôm nay.
- **Lưu tiến độ không gây khựng (`progress.bin`):** Toàn bộ 10.945 từ và tiến độ được nạp sẵn vào **8 MB PSRAM**. Khi bạn chấm thẻ, tiến độ được ghi trễ vào LittleFS sau khoảng 4,5 giây rảnh (hoặc sau mỗi 20 lần chấm) khi không có hoạt cảnh đang chạy, và **luôn được ép ghi ngay lập tức** trước khi vào **Deep Sleep**, trước khi **Đồng bộ Wi-Fi**, hoặc khi **Thay bộ từ vựng**.

---

## 4. Cài đặt hệ thống & Tiết kiệm pin

Trong **Cài đặt (Giữ `[L]` từ Sảnh chính hoặc Hoàn thành)**, có **7 mục hệ thống**:
1. **Độ sáng:** Xoay vòng `20% → 40% → 60% → 80% → 100%` (chip đèn nền AW9364 16 mức, mức `100%` sáng nhất).
2. **Xoay 180°:** `Tắt ↔ Bật` — xoay ngược màn hình 180° tức thì và tự động lưu cho các lần bật sau.
3. **Từ mới/ngày:** Xoay vòng `10 → 20 → 30 → 50 → 5` từ mới mỗi ngày.
4. **Tự ngủ:** `1 → 3 → 5 → 10 phút → Tắt`.
5. **Đồng bộ Wi-Fi:** Vào màn hình kết nối mạng & Web Portal.
6. **Ngủ sâu ngay:** Lưu tiến độ, tắt màn hình và đưa ESP32-S3 vào Deep Sleep ngay lập tức.
7. **Xóa tiến độ học:** Bấm `[R]` lần 1 để hiện xác nhận, bấm `[R]` lần 2 để xóa toàn bộ lịch sử học.

- **Tự giảm sáng:** Sau **30 giây** không bấm nút (trừ lúc đang Đồng bộ Wi-Fi), màn hình tự giảm về mức 15%; lần bấm nút đầu tiên sẽ sáng lại mà không bị bấm nhầm chức năng.
- **Đánh thức sau Deep Sleep:** Bấm nút **`[L]`**, **`[R]`**, hoặc **`RST`**. (Lưu ý: khi mạch đang Deep Sleep bằng USB, cổng COM sẽ tạm ẩn trên Windows cho tới khi bạn bấm nút đánh thức mạch).

---

## 5. Đồng bộ từ vựng & Sao lưu với máy tính (LAN)

Máy flashcard **hoạt động hoàn toàn độc lập không cần server**. Bạn chỉ cần bật server khi muốn thêm/sửa từ vựng hoặc sao lưu tiến độ về máy tính:

1. Trên máy tính, mở server bằng cách nhấp đúp `start_server.bat` (hoặc chạy `python server/app.py`), sau đó mở trình duyệt `http://127.0.0.1:5000` để quản lý từ vựng / import file Anki `.apkg`, `.csv`, `.json`, `.txt`.
2. Trên mạch, giữ **`[R]`** (ở mặt trước hoặc màn Hoàn thành) để vào **Đồng bộ Wi-Fi**:
   - Nếu chưa lưu Wi-Fi, mạch phát điểm truy cập **`Flashcard-S3`** (mật khẩu `12345678`). Kết nối điện thoại/máy tính vào Wi-Fi này và truy cập `http://192.168.4.1` để nhập Wi-Fi nhà và địa chỉ LAN Server (ví dụ `http://192.168.1.10:5000`), rồi bấm **Lưu cấu hình**.
   - Nếu đã kết nối Wi-Fi STA cùng mạng LAN với máy tính, bấm **`[R]`** 1 lần để mạch tự động cập nhật giờ NTP (UTC+7), tải `vocab.txt` mới nhất và sao lưu `progress.bin` lên thư mục `server/backups/`.

---

## 6. Biên dịch & Nạp lại firmware (PlatformIO)

1. Mở terminal tại `firmware/ChineseFlashcard_S3` (hoặc mở thư mục này trong VS Code với PlatformIO IDE).
2. Các lệnh chính:
   - Biên dịch kiểm tra: `pio run`
   - Nạp firmware: `pio run -t upload`
   - Nạp dữ liệu từ vựng (`data/vocab.txt`) vào LittleFS: `pio run -t uploadfs`
   - Theo dõi log Serial (`115200` baud): `pio device monitor`
3. **Nếu nạp báo không thấy cổng COM:** Bấm nút **`[L]`** hoặc **`[R]`** trên mạch để đánh thức khỏi Deep Sleep rồi chạy lại lệnh `upload`.
