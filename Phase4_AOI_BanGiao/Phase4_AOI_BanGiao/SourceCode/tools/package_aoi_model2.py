"""Prepare an offline NOR package containing the paired firmware and Model 2.
Does not connect to the board or run STM32CubeProgrammer.
"""
from pathlib import Path
import hashlib, json, shutil, struct, subprocess, sys, zlib

SOURCE=Path(__file__).resolve().parents[1]
ROOT=SOURCE.parent
OUT=ROOT/'Binary_AOI_Model2_20261102'
TEST=SOURCE/'.uart_validation/model2_integration_20261102'
BUILD=SOURCE/'.uart_validation/model2_20261102'

def sha(p): return hashlib.sha256(p.read_bytes()).hexdigest()

def main():
    native=json.loads((TEST/'native_validation.json').read_text(encoding='utf-8'))
    assert native['passed'] and native['checked_crops']==2300
    for name,digest in native['source_sha256'].items(): assert sha(SOURCE/name)==digest,'Re-run native validation after source changes'
    provenance=SOURCE/'Model/cls/generation'
    baseline_path=provenance/'preserved_model1_runtime.json'
    if not baseline_path.exists():
        backup=json.loads((TEST/'backup/manifest.json').read_text(encoding='utf-8'))
        baseline_path.write_text(json.dumps(backup['preserved_model1_and_runtime'],indent=2),encoding='utf-8')
    baseline=json.loads(baseline_path.read_text(encoding='utf-8'))
    for name,digest in baseline.items(): assert sha(SOURCE/name)==digest,'Model 1/runtime changed: '+name
    raw=SOURCE/'Model/cls/network_cls_atonbuf.xSPI2.raw'
    assert raw.stat().st_size==696960 and zlib.crc32(raw.read_bytes())&0xffffffff==0x701CA5D3
    binary=BUILD/'uart_injection.bin'
    assert b'retrained 2026-11-01' in binary.read_bytes(),'Stale application binary'
    subprocess.run([sys.executable,'-X','utf8',str(SOURCE/'tools/package_uart_nor.py'),
        '--firmware-dir','.uart_validation/model2_20261102','--output-dir',OUT.name],check=True,cwd=SOURCE)
    shutil.copy2(raw,OUT/'model2_weights.bin')
    for name in ['native_validation.json','golden_model2_int8_io.npz','native_val_predictions.csv','native_test_predictions.csv']:
        shutil.copy2(TEST/name,OUT/name)
    shutil.copy2(TEST/'build.log',OUT/'build.log')
    shutil.copy2(BUILD/'compiler.log',OUT/'compiler_warnings.log')
    shutil.copy2(provenance/'integration.json',OUT/'model2_integration.json')
    manifest=json.loads((OUT/'manifest.json').read_text(encoding='utf-8'))
    manifest.update({'model2_file':'model2_weights.bin','model2_flash_address':'0x70700000',
        'model2_slot_size_bytes':0x100000,'model2_size_bytes':raw.stat().st_size,
        'model2_crc32':'701CA5D3','model2_sha256':sha(raw),
        'model2_source_onnx_sha256':sha(SOURCE/'Model/cls/model2_int8.onnx'),
        'model2_input_scale':.04116000607609749,'model2_input_zero_point':-52,
        'model2_output_scale':.026362456381320953,'model2_output_zero_point':-2,
        'model2_ng_threshold':.72,'model1_expected_crc32':'73A94A5C',
        'model1_and_runtime_preserved':True,'compiled_units':493,
        'status':'built_offline_not_flashed','hardware_validated':False})
    signed=(OUT/'uart_injection_sign.bin').read_bytes()
    assert signed[:4]==b'STM2' and signed[1024:1024+binary.stat().st_size]==binary.read_bytes()
    assert struct.unpack_from('<II',signed,1024)==struct.unpack_from('<II',binary.read_bytes())
    (OUT/'manifest.json').write_text(json.dumps(manifest,indent=2),encoding='utf-8')
    m=native['results']['test']['metrics']
    readme=f'''# AOI — Model 2 mới, gói offline ngày 02/11/2026

**Đã thay Model 2 trong source và build firmware thành công. Chưa nạp hoặc kiểm chứng phần cứng.**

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
- Đối chiếu actual C pre/postprocessing trên **2.300 crop validation+test**: input khác tối đa {native['max_input_difference_LSB']} LSB; {native['exact_input_elements_fraction']*100:.8f}% phần tử trùng; không đổi quyết định ở ngưỡng 0.72 so với source QDQ.
- Test reference với đầu vào do C tạo: accuracy {m['accuracy']*100:.2f}%, balanced accuracy {m['balanced_accuracy']*100:.2f}%, recall NG {m['recall_ng']*100:.2f}%. Còn {m['false_accept_ng_as_good']} NG→GOOD và {m['false_reject_good_as_ng']} GOOD→NG. Đây **không phải** phép đo generated C/NPU trên board.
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

Test native cần môi trường training có PyTorch/timm/ONNX Runtime/Pillow và MinGW GCC; trên máy hiện tại dùng `D:\\AOI_Training_Runtime\\venv\\Scripts\\python.exe`. Đường dẫn dataset được suy ra từ cây AOI hiện tại. Build/package chỉ dùng Python stdlib và các công cụ ST/GCC đã cài.
'''
    (OUT/'README.md').write_text(readme,encoding='utf-8')
    print(json.dumps({'package':str(OUT),'signed_bytes':len(signed),'weights_crc32':'701CA5D3','status':manifest['status']},indent=2),flush=True)

if __name__=='__main__': main()
