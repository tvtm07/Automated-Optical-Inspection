# Model 2 MobileNetV2 — bản train ngày 01/11/2026

Hai file upload lên STM32AI:

1. [model2_float.onnx](artifacts/model2_float.onnx)
2. [calibration_data.npz](artifacts/calibration_data.npz)

Đánh giá sau lượng tử hóa: [test_data.npz](artifacts/test_data.npz).

Trọng số: [model2_best_state_dict.pt](artifacts/model2_best_state_dict.pt).

Đọc [báo cáo đầy đủ](BAO_CAO_TRAIN_MODEL2.md) trước khi tích hợp lên board. Nhãn lớp là GOOD=0, NG=1; input RGB NCHW 128×128, chuẩn hóa theo từng crop, không dùng ImageNet mean/std. Model trên board hiện chưa được thay.

## Code C Neural-ART — 02/11/2026

Đã sinh C thành công và cross-compile 23 C units bằng GCC Cortex-M55.

- [ZIP C/header/weights + runtime GCC](stedgeai_generated_20261102/stai_4_1_0_20732_stm32n6_model2_int8.zip).
- [Hướng dẫn tích hợp và memory mapping](stedgeai_generated_20261102/README.md).
- [Báo cáo kiểm tra model lượng tử hóa](quantized_validation/BAO_CAO_INT8.md).

Weights của bộ generated hiện map 0x71000000; AOI cũ dùng 0x70700000. Cần tích hợp đồng bộ trước khi nạp board.
