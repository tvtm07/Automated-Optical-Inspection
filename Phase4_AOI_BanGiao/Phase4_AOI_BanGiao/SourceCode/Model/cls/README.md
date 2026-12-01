# Model 2 đang tích hợp — MobileNetV2-0.5, retrain 01/11/2026

Đây là bộ model đang được firmware liên kết, đã thay classifier cũ ngày 02/11/2026.

- RGB NCHW INT8 1×3×128×128; logits INT8 [GOOD, NG].
- Per-crop channel normalization; công thức/scale/CRC/ngưỡng: `aoi_model2_config.h`.
- Weights NOR `0x70700000`, 696.960 B, CRC32 `701CA5D3`; activations SRAM5 256 KiB tại `0x342E0000`.
- Compiler ST Edge AI 4.0.1 / atonn1.1.3-275 để dùng runtime12.0 hiện tại. Model 1 và runtime không đổi; fingerprint tại `generation/preserved_model1_runtime.json`.
- `model2_int8.onnx` là QDQ nguồn đã được xác minh khớp weights với checkpoint retrain. `generation/` lưu lệnh, profile, memory pool và report.

Gói firmware+weights đã build ở `../../../Binary_AOI_Model2_20261102`. Đọc README trong gói hoặc `SourceCode/docs/MODEL2_INTEGRATION_20261102.md`. Đã nạp/verify và kiểm tra cold boot + một ảnh trên board ngày20/11/2026; xem README trong gói firmware.

Backup source trước khi thay: `SourceCode/.uart_validation/model2_integration_20261102/backup`. Khi nạp thực tế phải backup flash thật bằng script nạp; source backup không bảo đảm là image rollback của NOR.
