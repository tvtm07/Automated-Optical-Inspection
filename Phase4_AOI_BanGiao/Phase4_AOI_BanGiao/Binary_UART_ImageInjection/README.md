# Firmware UART AOI thường trú

Đã ghi application vào NOR và verify thành công ngày 2026-10-30. Sau khi
rút nguồn/cắm lại với cả hai công tắc ở L, đã bắt được log firmware mới tự
khởi động, kiểm tra CRC hai model đều khớp. Chi tiết trạng thái kiểm thử
trong `installation_record.json`; log nằm ở `SourceCode/.uart_validation/`.

Kiểm tra cuối sau cold boot NOR đạt: truyền đủ ảnh RGB888 6,220,800 byte,
ROI y=414, tìm đủ 21/21 pad và Model 2 trả 11 GOOD / 10 NG, khớp bản đã thử
trong SRAM. Không nạp application vào SRAM qua SWD trong lượt kiểm tra này.

Bản này chứa sửa ROI, hiển thị toàn ảnh và khung GOOD xanh lá / NG đỏ.
Giữ bộ model đúng của bản bàn giao; trọng số đã được kiểm tra CRC trên board.

| Vùng | Địa chỉ |
| --- | --- |
| FSBL có sẵn, đã đối chiếu khớp | 0x70000000 |
| Application mới có header ST v2.3 | 0x70100000 |
| Model 1, giữ nguyên | 0x70380000 |
| Model 2, giữ nguyên | 0x70700000 |

File `uart_injection_sign.bin` có load address 0x34000400 và entry point
lấy từ ELF, không dùng giá trị mặc định của Signing Tool. Header là 576
byte, tiếp theo 448 byte căn chỉnh; vector application phải ở offset 1024
(`-align`). FSBL hiện tại chép nguyên signed image vào 0x34000000 rồi nhảy
qua vector 0x34000400. Manifest kiểm tra offset này, SHA-256 và kích thước.

Khi chạy hằng ngày, giữ **SW1/BOOT1 = L và SW2/BOOT0 = L (boot from flash)**.
Cấp nguồn là FSBL tự chép application vào SRAM và chạy; không cần nạp
lại bằng CubeIDE. Ảnh test vẫn được gửi từ PC qua `send_image.py` mỗi phiên,
không được lưu trong firmware.

Nếu build lại, chạy trong `SourceCode`:

```powershell
python tools/build_uart_firmware.py
python tools/package_uart_nor.py
powershell -NoProfile -ExecutionPolicy Bypass -File tools/flash_uart_nor.ps1
```

Ghi NOR cần SW1/BOOT1 ở H (development). Ghi xong đặt cả SW1 và SW2 ở L, rút mọi
nguồn 15 giây rồi cắm lại. Script chỉ ghi application, không ghi FSBL,
weights hoặc OTP, và sao lưu application trước khi ghi.

Ở thư mục gốc có thể dùng `NAP_UART_VAO_NOR.bat` để ghi lại gói này.
`NAP_VAO_NOR.bat` cũ vẫn trỏ tới bản firmware trước trong `Binary_DaBuild`.
