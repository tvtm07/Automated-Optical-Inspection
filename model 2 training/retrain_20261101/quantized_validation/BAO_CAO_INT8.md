# Kiểm tra ONNX lượng tử hóa ST Cloud — 01/11/2026

## File và nguồn gốc

- File: `model2_float_PerChannel_quant_calibration_data_npz_1.onnx`; 941,508 bytes.
- SHA256: `7eef0239c3191bfa33288024af9cc1c1985a9fc77e8fc1915a4fe4378d371c50`.
- ONNX checker full-check: passed. Không cần external data.
- QDQ thật: 66 QuantizeLinear và 172 DequantizeLinear; input float32 `[1,3,128,128]`, hai output logits float32 `[1,2]`. I/O float32 không đồng nghĩa thân mạng chưa lượng tử hóa.
- Đối chiếu 106 tensor tham số với chính model float của lần train này: 680,970 giá trị, tỷ lệ mã lượng tử khớp 100.00%. Xem `weight_origin_check.json`.

## Đánh giá

Sử dụng nguyên tiền xử lý và split đã khóa của lần train: val 1.149 crop, test 1.151 crop, không dùng test để chọn ngưỡng. Ngưỡng ST QDQ tối ưu balanced accuracy trên **validation** là `0.720`. Đây là một điểm vận hành để so sánh, không tự động coi là ngưỡng sản xuất.

| Model / ngưỡng P(NG) | Accuracy test | Balanced accuracy | Recall NG | NG → GOOD | GOOD → NG |
|---|---:|---:|---:|---:|---:|
| Float, ngưỡng 0.445 | 94.01% | 94.12% | 93.59% | 45 | 24 |
| ST QDQ, ngưỡng 0.445 | 89.49% | 87.33% | 97.15% | 20 | 101 |
| ST QDQ, ngưỡng 0.500 | 91.14% | 89.60% | 96.58% | 24 | 78 |
| ST QDQ, ngưỡng validation 0.720 | 92.35% | 92.93% | 90.31% | 68 | 20 |

ROC-AUC test: float `0.982944`, ST QDQ `0.977035`. Mean absolute difference P(NG) giữa QDQ và float trên test: `0.111377`.

**Lượng tử hóa làm lệch phân bố điểm số đáng kể.** Không giữ ngưỡng float 0.445 rồi mặc định chất lượng không thay đổi. Ở ngưỡng validation 0.720, QDQ còn 68 pad NG bị dự đoán GOOD và 20 pad GOOD bị loại. Ở ngưỡng 0.500, số tương ứng là 24 và 78. Việc chọn ngưỡng cuối cần theo ưu tiên bỏ lọt NG hay loại nhầm GOOD và xác nhận của QA.

Các số đo là ONNX Runtime CPU của graph QDQ; chưa phải kết quả của generated C hoặc NPU trên board. `val_predictions.csv`, `test_predictions.csv`, `validation_thresholds.csv` và `golden_quantized_io.npz` lưu bằng chứng để đối chiếu.

## Thông số lượng tử hóa trong graph gốc

- Input: scale `0.04116000607609749`, zero point `-52`, int8.
- Output: scale `0.026362456381320953`, zero point `-2`, int8.

Đây là thông số trích từ QDQ ONNX. Sau khi sinh C phải kiểm tra lại metadata STAI thực tế; compiler có thể thay biên I/O hoặc bố trí dữ liệu. Không chép các giá trị này vào firmware trước khi kiểm tra bộ generated files.

## Sinh C local — cập nhật 02/11/2026

**Đã sinh C thành công** bằng ST Edge AI Core 4.1.0-20732, STM32CubeAI 12.1.0-RC9 và Neural-ART 1.1.5-11. Công cụ đã cài tại `D:\STEdgeAI\4.1`.

- [Gói ZIP C + runtime GCC do ST tạo](../stedgeai_generated_20261102/stai_4_1_0_20732_stm32n6_model2_int8.zip).
- [Hướng dẫn, memory mapping và kiểm chứng](../stedgeai_generated_20261102/README.md).
- Generated input INT8 NCHW 1×3×128×128, output 2 logits INT8; scale/zero point đúng với các giá trị trích từ ONNX bên trên.
- Weights 696.960 bytes, activations 262.144 bytes; 54/54 epochs hardware theo compiler. Đã cross-compile 23 C units của model/runtime bằng GCC Cortex-M55 thành công; chưa link vào toàn firmware hoặc chạy board.
- Bản sinh theo memory pool mặc định có weights ở **0x71000000**, khác địa chỉ Model 2 **0x70700000** trong AOI hiện tại. Cần thống nhất memory pool, NOR, CRC/size và runtime của cả hai model trước khi tích hợp.

Không còn phải chờ Download C Code trên web cho bộ model này. Source firmware và board chưa được sửa/nạp trong bước sinh C.
