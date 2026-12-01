# AOI — Model 2 mới, gói offline ngày 02/11/2026

**Đã tích hợp, nạp/verify và kiểm tra cold boot + một ảnh trên board ngày 20/11/2026.**

## Nội dung

- `uart_injection.elf`, `uart_injection.bin`: application chứa Model 1 hiện tại và mã Model 2 mới.
- `uart_injection_sign.bin`: application có ST boot header v2.3, payload bắt đầu tại offset 0x400, nạp NOR `0x70100000`.
- `model2_weights.bin`: **696.960 bytes**, nạp NOR **`0x70700000`**, CRC32 **701CA5D3**.
- `manifest.json`: hash, địa chỉ, kích thước và trạng thái offline.
- `native_validation.json`, `golden_model2_int8_io.npz`: đối chiếu tiền/hậu xử lý C với QDQ tham chiếu; golden inputs INT8 NCHW và output logits INT8 để kiểm tra sau này.
- `build.log`, `compiler_warnings.log`: log build đầy đủ.

## Những gì đã tích hợp

- MobileNetV2-0.5 retrain 01/11/2026, RGB NCHW 128×128, GOOD=0/NG=1.
- Sinh lại C bằng ST Edge AI 4.0.1, atonn **1.1.3-275**, khớp ABI runtime hiện tại. Không trộn bộ sinh 4.1/runtime12.1 vào dự án.
- **Model 1 và toàn bộ runtime giữ nguyên từng byte**, đã kiểm tra hash so với trước khi thay.
- Weights mới dùng slot NOR 0x70700000–0x70800000. Activations dùng 256 KiB trong SRAM5 tại 0x342E0000; không dùng SRAM6 của USB hoặc PSRAM/LCD.
- Input scale 0.04116000607609749, zp -52; output scale 0.026362456381320953, zp -2. Firmware kiểm tra CRC, shape, INT8 format và các thông số lượng tử hóa trước khi cho chạy AI.
- Tiền xử lý giữ bilinear RGB và per-crop mean/std; dùng tổng byte chính xác để giảm sai số số thực, std floor tương đương 0.001. Khung GOOD xanh/NG đỏ và nhận ảnh UART giữ nguyên.
- Ngưỡng mặc định **0.72**, chọn trên validation cho model INT8. Có thể sửa tại `SourceCode/Model/cls/aoi_model2_config.h`; không mặc định dùng lại ngưỡng float0.445.

## Kiểm chứng offline

- Build sạch **493/493** đơn vị và link ELF thành công bằng GCC Cortex-M55.
- 8 test giao thức UART passed.
- Đối chiếu actual C pre/postprocessing trên **2.300 crop validation+test**: input khác tối đa 1 LSB; 99.99996108% phần tử trùng; không đổi quyết định ở ngưỡng 0.72 so với source QDQ.
- Test reference với đầu vào do C tạo: accuracy 92.35%, balanced accuracy 92.93%, recall NG 90.31%. Còn 68 NG→GOOD và 20 GOOD→NG. Đây **không phải** phép đo generated C/NPU trên board.
- Boot header, raw payload và hash package được kiểm tra. Không sửa OTP, FSBL hoặc trọng số Model 1.
- Compiler còn các cảnh báo trong geometry/HAL cũ, ghi đầy đủ trong log; không tuyên bố build không có warning.

## Khi có board

Board cần có FSBL và Model 1 đang hoạt động như lần kiểm thử trước. Tại thư mục gốc dự án, chạy **`NAP_AOI_MODEL2_MOI.bat`**. Script đi kèm `SourceCode/tools/flash_aoi_model2.ps1`:

1. Kiểm tra hash và giới hạn vùng nhớ trước khi truy cập board.
2. Đọc backup application 2,5 MiB và toàn bộ slot Model 2 1 MiB trước khi ghi.
3. Nạp/verify **cả Model 2 mới lẫn application mới**. Không ghi FSBL hoặc Model 1.
4. Đặt cả hai boot switch L, ngắt toàn bộ nguồn 15 giây rồi cắm lại và thử ảnh UART.

**Không dùng `NAP_UART_VAO_NOR.bat` để cập nhật bộ Model 2 mới**: lệnh đó giữ gói UART cũ. `Binary_UART_ImageInjection` được giữ nguyên làm bản trước đã chạy phần cứng; không coi kết quả cold-boot trước đây là kiểm chứng cho firmware mới này.

Muốn rollback sau khi đã nạp, dùng đúng hai backup application/Model2 do script lưu cho lần nạp đó. Backup source trong `.uart_validation/model2_integration_20261102/backup` chỉ là source/artefact cũ, không thay thế backup flash thật.

## Build lại

Từ thư mục `SourceCode`:

```powershell
python -X utf8 tools/build_uart_firmware.py --output-dir .uart_validation/model2_20261102
python -X utf8 tests/validate_model2_integration.py
python -X utf8 tools/package_aoi_model2.py
```

Test native cần môi trường training có PyTorch/timm/ONNX Runtime/Pillow và MinGW GCC; trên máy hiện tại dùng `D:\AOI_Training_Runtime\venv\Scripts\python.exe`. Đường dẫn dataset được suy ra từ cây AOI hiện tại. Build/package chỉ dùng Python stdlib và các công cụ ST/GCC đã cài.

## Kiểm thử phần cứng ngày 20/11/2026

Đã nạp/verify cả application và Model 2 lên board ST-LINK SN 003F003B3234510E37333934. Đã xác nhận ngắt nguồn/cắm lại, cả hai boot switch L, board tự chạy từ NOR mà không load application SRAM qua SWD.

- Boot CRC: Model 1 `73A94A5C`, Model 2 `701CA5D3`, đều đúng. Log nhận đúng classifier retrain 01/11/2026 và ngưỡng72%.
- Gửi `SourceCode/anh_test.jpg` qua COM5, 921600 bps, đủ 6.220.800 bytes RGB888 được board xác nhận CRC.
- ROI center=(960,414), lattice OK, định vị21/21. Model 2 **báo**18 GOOD/3 NG (pad11,12,13); M1 266ms, M2 201ms. Đây là kết quả suy luận của model, không phải xác nhận ground truth của ảnh.
- AOI stack còn7500/16384 B sau lượt chạy, không thấy lỗi NPU/assert/halt trong log.
- Board giữ kết quả ảnh thử trên LCD; COM5 đã được đóng sau test.

Biên bản: `installation_record_20261120.json`; log: `hardware_test_20261120/`. Backup flash thật: `backups/20261120_182824_329/` (application, slotModel2, FSBL và Model1). Kiểm thử này xác nhận chức năng trên một ảnh; không thay thế đánh giá độ chính xác trên toàn bộ tập test hoặc kiểm thử sản xuất.

Giữ SW1/BOOT1=L, SW2/BOOT0=L để dùng hằng ngày. Cắm lại nguồn sẽ tự chạy firmware; ảnh đầu vào vẫn gửi bằng `send_image.py` khi dùng UART.
