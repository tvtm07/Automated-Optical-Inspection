# Model 2 — code C Neural-ART sinh local ngày 02/11/2026

**Sinh C thành công**, tương đương bước Download C Code trên web ST. Dùng đúng ONNX lượng tử hóa đã kiểm chứng của lần train 01/11/2026.

## File sử dụng

- `stai_4_1_0_20732_stm32n6_model2_int8.zip`: gói ZIP gốc do ST tạo, đã kiểm tra CRC archive và giữ nguyên nội dung/chữ ký hash.
- `package/generated/`: `network_cls.c`, `network_cls.h`, `network_cls_ecblobs.h`, `stai_network_cls.c`, `stai_network_cls.h`, weights `network_cls_atonbuf.xSPI2.raw`.
- `package/runtime/`: headers, NPU runtime sources và thư viện GCC `NetworkRuntime1210_CM55_GCC.a` cùng phiên bản.
- `package/app_build_info.json`: danh sách C sources, include dirs, defines, libraries và memory mapping chính thức.
- `network_cls_generate_report.txt`, `network_cls_c_info.json`: báo cáo compiler.
- `generation_command.json`, `compiler_version.txt`, `generation.log`: lệnh và log thực tế.
- `build_check/`: log/result của kiểm tra cross-compile, không phải firmware đã link để nạp.

## Đặc tả đo từ generated files

- ST Edge AI Core 4.1.0-20732, STM32CubeAI 12.1.0-RC9, Neural-ART compiler 1.1.5-11.
- Target STM32N6 Neural-ART; tên model/API `network_cls`.
- Input **INT8 NCHW [1,3,128,128]**, 49.152 bytes, scale `0.04116000607609749`, zero point `-52`, alignment 32 bytes.
- Output **INT8 [1,2]**, 2 bytes, scale `0.026362456381320953`, zero point `-2`. Thứ tự logits GOOD, NG; dequantize rồi softmax để tính P(NG).
- Weights initializer: **696.960 bytes**; CRC32 `701CA5D3`.
- Activations: **262.144 bytes** trong npuRAM5, bao gồm input/output.
- Theo compiler: **54/54 epochs hardware/EC**, 0 software, 0 hybrid. Đây là báo cáo mapping, chưa phải benchmark tốc độ trên board.
- Đã cross-compile **23 C units** của gói (generated model và NPU runtime) bằng GCC ARM Cortex-M55 trong CubeIDE. Chưa link vào toàn firmware AOI và chưa chạy board.

## Memory mapping và tích hợp

Bản này sinh bằng memory pool mặc định STM32N6:

| Vùng | Địa chỉ bắt đầu | Dung lượng dùng |
|---|---|---:|
| npuRAM5, activations | `0x342E0000` | 262.144 B |
| octoFlash, weights | **`0x71000000`** | 696.960 B |

**Weights của bộ này được compiler gắn với 0x71000000. Firmware AOI hiện tại đang dùng Model 2 ở 0x70700000.** Không nạp initializer mới vào địa chỉ cũ rồi dùng code này. Khi tích hợp cần thống nhất memory pool/địa chỉ NOR, CRC/size, metadata I/O và runtime của cả hai model. Có thể sinh lại với pool riêng cho AOI; không tự sửa literal địa chỉ trong generated C.

Firmware hiện tại dùng thư viện `NetworkRuntime1200_CM55_GCC.a`; gói mới cung cấp `NetworkRuntime1210_CM55_GCC.a`. Cần kiểm tra tương thích của Model 1 và Model 2 khi nâng runtime; không trộn tùy ý headers/libraries giữa hai bản.

Giữ tiền xử lý per-crop RGB mean/std như lần train, không đổi sang ImageNet normalization. Ngưỡng float 0.445 không còn cho cùng kết quả sau PTQ; xem `../quantized_validation/BAO_CAO_INT8.md` và đo lại generated C/NPU trước khi chọn ngưỡng sản xuất.

Chưa sửa source firmware, chưa ghi NOR/OTP, chưa nạp board trong bước sinh code này.

## Công cụ đã cài và chạy lại

Compiler: `D:\STEdgeAI\4.1\Utilities\windows\stedgeai.exe`.

```powershell
powershell -ExecutionPolicy Bypass -File ..\generate_model2_c.ps1 -Compiler 'D:\STEdgeAI\4.1\Utilities\windows\stedgeai.exe'
```

Script tạo một thư mục lần chạy mới trong `D:\AOI_Training_Runtime\model2_codegen`, kiểm tra SHA256 của model trước khi sinh. Không sửa bản gốc ZIP/C/header đã sinh. Cài tại đường dẫn ngắn vì launcher ST từ chối đường dẫn quá dài trên máy hiện tại; không thay Registry LongPathsEnabled.
