# 🏁 Hướng Dẫn Đấu Dây & Nạp Code: Đồng Hồ GPS Tốc Độ + Lap Timer + Google Maps

Dự án thiết kế chuẩn **100% phần cứng thực tế** trong ảnh của em:
- **Màn hình:** Bo **ESP32-S3 3.5" LCD 320×480 Capacitive Touch Bảng Đen** (`ES3C35P` — chip hình `ST77922 QSPI` + Cảm ứng điện dung `0x55`, `16MB Flash + 8MB PSRAM`).
- **GPS:** Module **`GY-NEO6MV2`** kèm anten gốm rời (đã được code tự động kích từ `1Hz` lên **`5Hz`** mượt gấp 5 lần).

---

## 1. Cách nối 4 dây từ giắc `UART` (đang cắm sẵn trên mạch) sang `GY-NEO6MV2`

Nhìn đúng màu sợi cáp 4 dây em đang cắm ở cổng **`UART`** trên bo màn hình đen:

| Màu dây trên giắc `UART` | Ký hiệu trên bo ESP32-S3 | Cắm vào chân `GY-NEO6MV2` | Giải thích |
| :--- | :--- | :--- | :--- |
| 🔴 **Dây Đỏ** | `5V` | **`VCC`** | Cấp 5V qua IC ổn áp trên module GPS giúp bắt sóng khỏe nhất |
| ⚫ **Dây Đen** | `GND` | **`GND`** | Mass chung |
| 🟢 **Dây Xanh lá** | `RXD` (`IO44`) | **`TX`** *(đấu chéo)* | Chân phát `TX` của GPS truyền dữ liệu sang chân nhận `RXD` của ESP32 |
| 🟡 **Dây Vàng** | `TXD` (`IO43`) | **`RX`** *(đấu chéo)* | Chân phát `TXD` của ESP32 gửi lệnh kích `5Hz` sang `RX` của GPS |

> **Lưu ý cực quan trọng khi thử GPS:** Module `GY-NEO6MV2` không bắt được sóng vệ tinh nếu để sâu trong phòng kín mái bê tông. Khi thử thực tế, hãy đặt mặt gốm của anten hướng lên trời ở ngoài sân, ban công hoặc sát cửa sổ thoáng khoảng **30–60 giây** — đèn LED trên `GY-NEO6MV2` nhấp nháy **1 giây/lần** là đã khóa vệ tinh thành công!

---

## 2. Cách nạp code bằng VS Code (PlatformIO) — Chỉ 1 cú nhấp chuột

Toàn bộ driver màn hình QSPI, cảm ứng, bộ giải mã bản đồ PNG và giao diện Web Google Maps đều đã được đóng gói tự chủ 100% trong thư mục `src/` (**không cần tải thêm bất kỳ thư viện ngoài nào**):

1. Mở **Visual Studio Code** (đã có extension **PlatformIO IDE** như dự án trước của em).
2. Vào **File → Open Folder...** → chọn thư mục:
   `D:\tHIỆP MỜI\esp32s3_gps_racer`
3. *(Tuỳ chọn)* Nếu muốn điền sẵn tên Wi-Fi nhà hoặc tên Hotspot 4G điện thoại, mở `src/main.cpp` dòng 17–18 sửa `DEFAULT_WIFI_SSID` và `DEFAULT_WIFI_PASS` (hoặc cứ để trống rồi cài qua Web sau đều được!).
4. Cắm cáp USB-C vào mạch ESP32-S3 → bấm nút mũi tên **`→` (PlatformIO: Upload)** ở thanh dưới cùng VS Code.
   - *Mẹo:* Nếu lúc nạp hiện `Connecting...` lâu, giữ nút **`BOOT`**, bấm nhả nút **`RESET`**, rồi thả nút **`BOOT`** ra để vào chế độ nạp nhanh.

---

## 3. Cách kết nối Wi-Fi ngay trên màn hình cảm ứng 3.5" để xem Google Maps

Không cần dùng điện thoại cấu hình phức tạp — bạn chỉnh Wi-Fi **trực tiếp bằng tay ngay trên màn hình 3.5 inch**:

1. **Quét & Chọn Wi-Fi trên màn hình 3.5":**
   - Chạm vào tab **`WIFI / GPS`** ở góc dưới bên phải màn hình.
   - Mạch tự động quét 5 mạng Wi-Fi / Hotspot 4G mạnh nhất xung quanh (hoặc bấm **`QUET LAI`** để làm mới, bấm **`NHAP TEN`** nếu mạng ẩn).
   - **Chạm thẳng vào tên Wi-Fi** muốn kết nối → **Bàn phím ảo QWERTY cảm ứng** sẽ bung toàn màn hình (hỗ trợ chữ thường/HOA `a/A`, số, ký tự đặc biệt `#+=`, ẩn/hiện mật khẩu `AN MK`).
   - Gõ mật khẩu xong bấm **`KET NOI`** (hoặc **`LUU WIFI`**) → ESP32-S3 tự lưu vĩnh viễn vào bộ nhớ Flash và kết nối ngay!
2. **Xem bản đồ Google Maps sau khi đã vào Wi-Fi / 4G Hotspot:**
   - **Ngay trên màn hình cảm ứng 3.5 inch:** Bấm sang tab **`BAN DO`** → ESP32-S3 tự tải trực tiếp bản đồ đường phố **Google Maps Tiếng Việt** qua Wi-Fi vào bộ nhớ 8MB PSRAM, vẽ mũi tên xe chạy và vẽ đường đua từng vòng trực tiếp lên màn hình 3.5"!
   - **Trên điện thoại / Laptop (tuỳ chọn):** Mở địa chỉ `http://<IP-hiện-trên-thanh-trên-cùng-màn-hình>` (hoặc kết nối AP dự phòng `ESP32-GPS-Racer` / mật khẩu `12345678` tại `http://192.168.4.1`) để xem **Google Maps Đường phố / Vệ tinh**, tốc độ thời gian thực, bấm giờ từ xa và tải bảng kết quả các vòng chạy ra file Excel `.csv`!

---

## 4. Hai chế độ bấm giờ chạy 1 vòng (`Tab VONG DUA`)

1. **Chế độ Bấm tay (`BAM TAY THU CONG`):**
   - Chạm **`BAT DAU`** (hoặc bấm nút cứng **`BOOT`** bên hông mạch) khi bắt đầu xuất phát.
   - Mỗi khi hoàn thành 1 vòng, chạm **`VONG MOI`** (hoặc bấm nút cứng **`BOOT`**) → mạch chốt ngay thời gian + quãng đường vòng vừa chạy, tự đánh dấu **BEST LAP** (vòng nhanh nhất màu xanh lá) và đếm nối tiếp vòng sau!
2. **Chế độ Tự động chốt vòng bằng GPS (`TU DONG QUA VACH GPS`):**
   - Đứng tại vạch xuất phát → chạm **`VACH GPS`** để lưu toạ độ vạch đích → chạm **`BAT DAU`**.
   - Cứ chạy hết 1 vòng sân/đường đua (rời vạch > 32m rồi vòng về qua lại vạch đích trong bán kính 18m), ESP32-S3 **tự động chốt thời gian vòng vừa chạy** mà không cần chạm tay vào màn hình!
