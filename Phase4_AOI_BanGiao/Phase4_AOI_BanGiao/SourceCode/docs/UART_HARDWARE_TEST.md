# Biên bản thử UART Image Injection — 2026-10-30

**Kết quả trong biên bản này thuộc lượt kiểm tra đầu.** Đợt sửa tiếp theo đã
tìm đúng ROI và sửa phần weights Model 1 sai trong NOR; xem
[PAD_OVERLAY_FIX.md](PAD_OVERLAY_FIX.md) và log `pad_overlay_*.log` mới.

## Thiết bị và firmware

- STM32N6570-DK, ST-LINK serial `003F003B3234510E37333934`, VCP **COM5**.
- USART1 921600 bps, 8N1, không flow control.
- Firmware nạp vào **SRAM**, không ghi NOR, weights hoặc OTP.
- Bản cuối build sạch **493 đơn vị nguồn**, GCC Cortex-M55 13.3.1; link OK.
- Model đã khôi phục từ ZIP bàn giao: YOLO 640×256 CHW và classifier
  128×128 CHW, khớp địa chỉ weights 0x70380000/0x70700000.
- Buffer frame: `0x911E3400`, 6,220,800 byte, căn 32 byte.
- Tổng `.psram_section`: 14.25 MiB trong cửa sổ ứng dụng 16 MiB.

## Kết quả thực tế

| Thử nghiệm | Kết quả |
| --- | --- |
| Bắt tay `SYNC` | Board trả `ACK AOI1 6220800 4096` |
| Ảnh gốc `anh_test.jpg`, resize 3840×2160 → 1920×1080 | Nhận đủ ảnh trong khoảng 70.0 giây; không retry |
| Chunk cố ý CRC sai | Board trả `ERR 0`, không tăng offset |
| Gửi lặp nguyên chunk 0 đã được ACK | Board trả `ACK 0` lần nữa |
| Kết thúc ảnh sau thử gửi lặp | `DONE 1519`, CRC toàn ảnh khớp; không append lặp |
| Bản thử dịch ảnh xuống 125 pixel để đặt pad trong ROI | Nhận đủ ảnh trong 69.8 giây |
| Model 1 ×3 sau cold power cycle | Chạy thành công, tổng inference 208–209 ms |
| Crop + Model 1 + postprocess + geometry | Khoảng 214 ms theo HAL tick |
| Detection trên hai ảnh thử | `0/0/0`, merged=0, lattice FAIL |
| Quyết định pipeline | `REJECTED (too few detections)` |
| Model 2 | Chưa được gọi vì không đủ pad, chưa xác nhận trên phần cứng |
| ThreadX AOI stack sau suy luận | 12176/16384 byte chưa dùng |

Ảnh dịch được tạo riêng tại `.uart_validation/anh_test_roi_aligned.png`:
resize về 1920×1080, dịch toàn ảnh xuống 125 pixel, đệm đen phía trên và
cắt phần vượt đáy. **Không sửa file ảnh gốc**, không đổi ROI hoặc threshold
firmware. Bản dịch này vẫn không có detection; vì vậy không kết luận ROI
là nguyên nhân duy nhất của kết quả 0 detection. Độ chính xác model và
classifier cần đánh giá riêng bằng ảnh chuẩn/golden sample phù hợp.

8 test host simulator cũng đạt, bao gồm timeout ACK/retry hữu hạn và mất
DONE. Chưa thử vật lý rút cáp giữa payload hoặc bỏ ACK trên đường truyền.

## Vấn đề phát hiện và xử lý

Source đang mở ban đầu chứa model YOLO 320×320 (307200 byte), trong khi
tile extractor ghi 640×256×3 (491520 byte). Classifier cũng khác hình dạng.
Đã khôi phục 10 file generated C/header từ bản gốc
`AOI Project/Phase4_AOI_BanGiao.zip`, có weights HEX trùng SHA-256 với
`Binary_DaBuild`. Thư mục model 320×320 được người dùng chỉ ra là một bộ
khác, không thể thay trực tiếp vào pipeline 640×256 hiện tại.

Đã thêm kiểm tra byte count, shape và CHW flag để chặn ghi tràn khi thay
model. Nếu không khớp, firmware vẫn nhận ảnh nhưng bỏ qua AI và báo MODEL
MISMATCH trên LCD.

Hai lượt trước khi ngắt nguồn gặp `BUSIF0 ERR: 0x2` ở NPU. Sau khi người
dùng rút toàn bộ nguồn 15 giây rồi cắm lại và nạp bản clean build, hai lượt
Model 1 liên tiếp chạy thành công. Cold power cycle và clean build đều đã
thay đổi giữa các lượt, nên không khẳng định riêng yếu tố nào là nguyên nhân
duy nhất. Hướng dẫn bàn giao `DOC_TRUOC.md` cũng yêu cầu cold power cycle
khi gặp lỗi NPU sau reset.

NOR/PSRAM initialization hiện được kiểm tra giá trị trả về. Cấu hình fuse
mặc định chỉ đọc (`AOI_ALLOW_OTP_PROGRAMMING=0`), không tự burn OTP.

## Chạy lại

Mở terminal tại `SourceCode`. Nếu firmware RAM đã mất do ngắt nguồn:

```powershell
python tools/build_uart_firmware.py
powershell -NoProfile -ExecutionPolicy Bypass -File tools/load_uart_ram.ps1
```

Giữ SW1 ở development theo quy trình bàn giao. Đóng PuTTY/TeraTerm trước
khi dùng VCP. Khi LCD đang giữ kết quả REJECTED, bấm **USER1 một lần để về
live**, sau đó chạy:

```powershell
python send_image.py anh_test.jpg --port COM5 --trigger
```

Hoặc bỏ `--trigger` và bấm USER1 lần nữa khi script đang chờ. COM có thể đổi
sau khi cắm lại; kiểm tra bằng `python send_image.py --list-ports`.
`NAP_VAO_RAM.bat` ở thư mục gốc vẫn trỏ tới bản cũ trong `Binary_DaBuild`,
không dùng nó để nạp bản UART mới. Dùng `tools/load_uart_ram.ps1` ở trên.

Firmware thử nghiệm hiện tại chỉ ở SRAM và mất khi ngắt nguồn. Chưa ghi
bản UART mới thường trú vào NOR hoặc thay đổi quy trình boot từ flash.

## Log và artifact

Trong `SourceCode/.uart_validation/`:

- `full/uart_injection.elf`, `.bin`, `.map`: firmware build sạch cuối.
- `full/compiler.log`: warning từ toàn bộ quá trình build.
- `board_startup_cold.log`: xác nhận đúng model khi khởi động.
- `hardware_transfer_cold.log`, `board_ai_cold.log`: truyền ảnh gốc và kết quả.
- `hardware_transfer_aligned.log`, `board_ai_aligned.log`: CRC lỗi, chunk
  gửi lặp, ảnh căn ROI và kết quả.
- `model_restore.json`: file khôi phục và SHA-256; `previous_models/`: bản
  sao các generated source trước khi khôi phục.
