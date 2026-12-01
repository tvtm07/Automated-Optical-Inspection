# Tích hợp Model 2 mới — 02/11/2026

Source Model 2 đã thay bằng MobileNetV2 retrain 01/11/2026. Full firmware build/link và kiểm tra C trên PC đã qua. Đã kiểm tra cold boot và một ảnh trên board ngày20/11/2026; xem biên bản trong gói firmware để biết phạm vi kiểm thử.

Xem [gói application + weights và hướng dẫn nạp](../../Binary_AOI_Model2_20261102/README.md).

Các điểm thay đổi:

- `Model/cls/`: bộ generated C/header/weights mới, QDQ nguồn, cấu hình fingerprint và hồ sơ sinh.
- `Application/STM32N6570-DK/AOI/aoi_model2.c`: scale/zero point mới; thống kê crop ổn định hơn bằng tổng byte chính xác.
- `Application/STM32N6570-DK/AOI/aoi_model2.h` + `Model/cls/aoi_model2_config.h`: cấu hình chung; ngưỡng INT8 mặc định 0.72, chọn trên validation.
- `Application/STM32N6570-DK/Src/main.c`: CRC/size Model 2 mới và guard shape/layout/INT8/quantization.
- `tools/build_uart_firmware.py`: build vào thư mục riêng; dùng đường dẫn tương đối cho GNU tools để hỗ trợ checkout có dấu tiếng Việt.
- `tools/package_uart_nor.py`: nhận thư mục build/package qua tham số, giữ boot header offset 0x400.
- `tools/package_aoi_model2.py`, `tools/flash_aoi_model2.ps1`, `NAP_AOI_MODEL2_MOI.bat`: tạo/nạp cặp firmware và weights mới, có kiểm tra hash và backup hai vùng trước ghi.
- `tests/validate_model2_integration.py`: kiểm tra C thật với dataset đã khóa; golden INT8 I/O trong gói để đối chiếu NPU sau này.

Đã build 493/493 units và link ELF. UART 8 tests passed. C pre/postprocessing kiểm tra 2.300 mẫu, không đổi quyết định tại ngưỡng0.72 so với QDQ tham chiếu. Script nạp được kiểm tra bằng **mock CLI**, gồm thứ tự backup trước ghi và từ chối file weights sai hash; không chạy thật CubeProgrammer.

Model 1 và mọi file runtime được đối chiếu hash, giữ nguyên. Bộ 4.1 sinh ở bước trước vẫn là artifact độc lập; source đang tích hợp dùng bộ 4.0.1 đúng ABI.

## Những việc còn cần khi có board

Nạp cặp application/weights mới bằng entry `NAP_AOI_MODEL2_MOI.bat`, cold boot, gửi ảnh UART, kiểm tra CRC boot log, ROI/khung GOOD-NG và so sánh dự đoán thực tế. Log build/test hiện tại không thay cho kiểm chứng NPU hoặc power-cycle.

Ở ngưỡng0.72, source QDQ test còn 68 NG→GOOD và 20 GOOD→NG. Không mô tả đây là classifier hoàn hảo; QA nên xem lại các nhãn 2/3 và chọn điểm vận hành phù hợp sau kiểm thử.
