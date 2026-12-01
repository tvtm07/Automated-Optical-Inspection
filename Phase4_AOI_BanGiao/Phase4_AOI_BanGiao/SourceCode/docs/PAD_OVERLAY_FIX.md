# Sửa ROI và khung GOOD/NG trên LCD — 2026-10-30

**Cập nhật cài thường trú:** application mới đã được ghi và verify ở NOR
0x70100000; gói nằm trong `Binary_UART_ImageInjection`. Dùng `-align` khi ký
để vector nằm ở offset 0x400, phù hợp FSBL đang có. Chế độ chạy hằng ngày
là **SW1/BOOT1 = L và SW2/BOOT0 = L**. Phần mô tả nạp SRAM bên dưới là
quy trình thử phát triển; không cần nạp SRAM lại khi dùng bản NOR.

## Thay đổi

Ảnh UART vẫn là RGB888 1920×1080 nguyên vẹn. Firmware tìm dải pad theo
chiều dọc trước khi cắt strip 1732×256: lấy mẫu mỗi 4 pixel, đếm các đoạn
sáng có bề rộng phù hợp pad, chọn dải ổn định cao ít nhất 96 pixel. Với
`anh_test.jpg`, tâm ROI là **(960,414)** thay vì (960,540). Tọa độ được chặn
trong ảnh để crop không đọc vượt buffer. Nếu không tìm thấy dải lặp đủ rõ,
quay về tâm ảnh và để YOLO/geometry quyết định hợp lệ; bước này không tự
gán GOOD/NG.

Màn hình kết quả hiện **toàn bộ ảnh** theo tỉ lệ 16:9: 800×450 tại (0,15)
trên LCD 800×480. Crop strip chỉ dùng cho AI, không cắt phần trên pad khỏi
ảnh hiển thị. Tọa độ mỗi khung đi qua cùng phép biến đổi:

```text
tọa độ pad trong strip + gốc ROI → tọa độ ảnh 1920×1080
→ scale 800/1920 và 450/1080 → cộng offset LCD (0,15)
```

- **Xanh lá, dày 2 pixel:** Model 2 trả GOOD.
- **Đỏ, dày 2 pixel:** Model 2 trả NG. Vị trí pad thiếu trong một hàng hợp lệ
  cũng được vẽ đỏ, đồng thời ghi rõ MISSING ở dòng tổng kết.
- **Vàng:** detection chưa được phân loại khi geometry từ chối cả hàng.
  Không coi detection đơn thuần là GOOD.

Model 2 phân loại từng pad hiện diện của một hàng hợp lệ, kể cả khi hàng có
pad khác bị thiếu; không còn bỏ qua tất cả pad chỉ vì chưa đủ 21/21.

Đã chuyển invalidate D-cache của output YOLO lên **trước** bước CPU đọc và
postprocess. Firmware còn kiểm tra shape/layout và CRC trọng số khi boot;
không chạy AI nếu bộ model không khớp với bản bàn giao.

## Sửa trọng số NOR

Đọc toàn bộ vùng weights Model 1 cho thấy CRC32 **6A1F9E1F**, khác bản đúng
**73A94A5C**. Có **230923 byte** khác tại offset 0x2A7000..0x2DFFFF trong
vùng model, giải thích vì sao phần hậu xử lý DFL nhận dữ liệu sai và YOLO
không ra detection dù cùng ảnh có detection trên ONNX Runtime PC.

Đã sao lưu trước khi ghi, rồi cập nhật đúng 4 sector 64 KiB:

```text
Địa chỉ: 0x70620000
Độ dài:  0x00040000 (256 KiB)
Kết quả STM32CubeProgrammer: Download verified successfully
```

Phần còn lại của Model 1, Model 2, FSBL và application NOR được giữ nguyên.
OTP không được ghi. Sau cold power cycle, firmware đọc lại CRC32:

```text
M1=73A94A5C  M2=01AA9877
```

Backup và patch nằm trong `.uart_validation/`:

- `model1_before_fix.bin`: bản đọc trước sửa, 3068228 byte.
- `model1_tail_before_fix.bin`: nguyên 256 KiB sector trước sửa.
- `model1_tail_corrected.bin`: 256 KiB đã ghi và verify.

Không thay CRC kỳ vọng để bỏ qua lỗi model. Nếu regenerate model, cần cập
nhật nguyên bộ generated C/header/weights cùng CRC tương ứng.

## Kiểm tra

- Build sạch 493 đơn vị nguồn và link thành công.
- 8 test host UART đạt.
- Test C native chạy trực tiếp `aoi_capture.c`: tìm dải pad ở các độ cao khác
  nhau, sát hai mép ảnh, fallback ảnh trắng/thiếu pad, crop đúng pixel,
  layout CHW, vị trí guide, ánh xạ khung và từ chối tọa độ NaN/box rỗng.
- Chạy trực tiếp thuật toán C trên `anh_test.jpg`: tìm được y=414.
- Kiểm tra lại phần cứng: log trong `.uart_validation/pad_overlay_*.log`.

Kết quả cuối trên board với `anh_test.jpg`:

```text
ROI center=(960,414)
M1 peak confidence: 94% trên cả 3 tile
M1 detections/tile: 7/10/10; merged=24; lattice OK
FOV 1, pads 1..21, present=21/21
Model 2: 11 GOOD, 10 NG
NG: 10 11 12 13 14 15 16 18 19 20
M1 + geometry: 262 ms; M2: 219 ms
AOI stack free: 7500/16384 byte
```

Đây là kết quả suy luận của model với threshold P(NG) ≥ 50%, không phải
nhãn ground truth do người vận hành xác nhận. Firmware đã đi qua nhánh vẽ
khung xanh/đỏ thực tế; không còn dừng ở REJECTED/0 detection như trước.

Lệnh build và nạp RAM từ thư mục `SourceCode`:

```powershell
python tools/build_uart_firmware.py
powershell -NoProfile -ExecutionPolicy Bypass -File tools/load_uart_ram.ps1
python send_image.py anh_test.jpg --port COM5 --trigger
```

Nếu LCD đang giữ kết quả, bấm USER1 một lần về live trước `--trigger`.
Trong giai đoạn thử ban đầu, application được nạp SRAM. Nay bản sửa đã
được cài thường trú trong NOR và đã bắt được log tự khởi động sau khi rút
nguồn/cắm lại. Giữ cả SW1 và SW2 ở L khi dùng hằng ngày; không cần nạp
SRAM lại. `NAP_VAO_RAM.bat` gốc vẫn nạp application cũ.
