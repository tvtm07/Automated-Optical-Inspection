import json
from pathlib import Path
HERE=Path('C:/Users/Admin/Desktop/AOI/model 2 training/retrain_20261101')
OUT=HERE/'quantized_validation'
r=json.loads((OUT/'evaluation_quantized.json').read_text(encoding='utf-8'))
origin=json.loads((OUT/'weight_origin_check.json').read_text(encoding='utf-8'))
flo=json.loads((HERE/'artifacts/evaluation.json').read_text(encoding='utf-8'))
def pct(x): return f'{100*x:.2f}%'
fm=flo['test_selected_threshold']; qm=r['results']['test']
configs=[('Float, ngưỡng 0.445',fm),('ST QDQ, ngưỡng 0.445',qm['at_original_float_threshold_0_445']),
         ('ST QDQ, ngưỡng 0.500',qm['at_default_0_5']),
         (f"ST QDQ, ngưỡng validation {r['selected_quantized_validation_threshold']:.3f}",qm['at_quantized_validation_threshold'])]
rows='\n'.join(f"| {name} | {pct(m['accuracy'])} | {pct(m['balanced_accuracy'])} | {pct(m['recall_ng'])} | {m['false_accept_ng_as_good']} | {m['false_reject_good_as_ng']} |" for name,m in configs)
text=f'''# Kiểm tra ONNX lượng tử hóa ST Cloud — 01/11/2026

## File và nguồn gốc

- File: `{Path(r['model']).name}`; {r['bytes']:,} bytes.
- SHA256: `{r['sha256']}`.
- ONNX checker full-check: passed. Không cần external data.
- QDQ thật: {r['nodes']['QuantizeLinear']} QuantizeLinear và {r['nodes']['DequantizeLinear']} DequantizeLinear; input float32 `[1,3,128,128]`, hai output logits float32 `[1,2]`. I/O float32 không đồng nghĩa thân mạng chưa lượng tử hóa.
- Đối chiếu {origin['tensor_count']} tensor tham số với chính model float của lần train này: {origin['total_parameters_checked']:,} giá trị, tỷ lệ mã lượng tử khớp {pct(origin['exact_code_match_fraction'])}. Xem `weight_origin_check.json`.

## Đánh giá

Sử dụng nguyên tiền xử lý và split đã khóa của lần train: val 1.149 crop, test 1.151 crop, không dùng test để chọn ngưỡng. Ngưỡng ST QDQ tối ưu balanced accuracy trên **validation** là `{r['selected_quantized_validation_threshold']:.3f}`. Đây là một điểm vận hành để so sánh, không tự động coi là ngưỡng sản xuất.

| Model / ngưỡng P(NG) | Accuracy test | Balanced accuracy | Recall NG | NG → GOOD | GOOD → NG |
|---|---:|---:|---:|---:|---:|
{rows}

ROC-AUC test: float `{fm['roc_auc']:.6f}`, ST QDQ `{qm['at_default_0_5']['roc_auc']:.6f}`. Mean absolute difference P(NG) giữa QDQ và float trên test: `{qm['vs_float']['p_ng_mean_absolute_difference']:.6f}`.

**Lượng tử hóa làm lệch phân bố điểm số đáng kể.** Không giữ ngưỡng float 0.445 rồi mặc định chất lượng không thay đổi. Ở ngưỡng validation 0.720, QDQ còn 68 pad NG bị dự đoán GOOD và 20 pad GOOD bị loại. Ở ngưỡng 0.500, số tương ứng là 24 và 78. Việc chọn ngưỡng cuối cần theo ưu tiên bỏ lọt NG hay loại nhầm GOOD và xác nhận của QA.

Các số đo là ONNX Runtime CPU của graph QDQ; chưa phải kết quả của generated C hoặc NPU trên board. `val_predictions.csv`, `test_predictions.csv`, `validation_thresholds.csv` và `golden_quantized_io.npz` lưu bằng chứng để đối chiếu.

## Thông số lượng tử hóa trong graph gốc

- Input: scale `0.04116000607609749`, zero point `-52`, int8.
- Output: scale `0.026362456381320953`, zero point `-2`, int8.

Đây là thông số trích từ QDQ ONNX. Sau khi sinh C phải kiểm tra lại metadata STAI thực tế; compiler có thể thay biên I/O hoặc bố trí dữ liệu. Không chép các giá trị này vào firmware trước khi kiểm tra bộ generated files.

## Sinh C local

Máy hiện chưa có `stedgeai.exe` / compiler Neural-ART trong các vị trí đã kiểm tra. Chưa có code C mới được sinh. Đã chuẩn bị script `../generate_model2_c.ps1` kiểm tra hash model, chạy generate và lưu log vào thư mục mới trên ổ D.

Cần tải [ST Edge AI Core Windows](https://www.st.com/en/development-tools/stedgeai-core.html#get-software) và cài **STM32 MCU module + ST Neural-ART module**. Theo [tài liệu ST](https://stm32ai-cs.st.com/assets/embedded-docs/modular_installer.html), công cụ gồm các thành phần cài độc lập theo target.

Khi có compiler:

```powershell
powershell -ExecutionPolicy Bypass -File .\\generate_model2_c.ps1 -Compiler 'D:\\STEdgeAI\\4.1\\Utilities\\windows\\stedgeai.exe'
```

Đường dẫn trên chỉ là ví dụ, thay bằng nơi cài thực tế. Lệnh generate sử dụng STM32N6 Neural-ART, tên `network_cls`, INT8 I/O, NCHW input và gói runtime GCC. Memory pool mặc định chỉ phục vụ bộ sinh C độc lập; cần map lại theo dự án AOI trước tích hợp. Firmware đang dùng runtime cũ, nên phải kiểm tra tương thích compiler/runtime của cả hai model, không thay một vài file bất kỳ.

Script chưa được thử với compiler vì compiler chưa có. Báo cáo này không xác nhận việc sinh C hay chạy board đã thành công. Source firmware và flash board được giữ nguyên.
'''
(OUT/'BAO_CAO_INT8.md').write_text(text,encoding='utf-8')
print('Saved',OUT/'BAO_CAO_INT8.md')

# Refresh code-generation status when a generated package exists.
if (HERE/'stedgeai_generated_20261102/generation_summary.json').is_file():
    current=(OUT/'BAO_CAO_INT8.md').read_text(encoding='utf-8').split('## Sinh C local',1)[0]
    (OUT/'BAO_CAO_INT8.md').write_text(current+'## Sinh C local — cập nhật 02/11/2026\n\n**Đã sinh C thành công** bằng ST Edge AI Core 4.1.0-20732, STM32CubeAI 12.1.0-RC9 và Neural-ART 1.1.5-11. Công cụ đã cài tại `D:\\STEdgeAI\\4.1`.\n\n- [Gói ZIP C + runtime GCC do ST tạo](../stedgeai_generated_20261102/stai_4_1_0_20732_stm32n6_model2_int8.zip).\n- [Hướng dẫn, memory mapping và kiểm chứng](../stedgeai_generated_20261102/README.md).\n- Generated input INT8 NCHW 1×3×128×128, output 2 logits INT8; scale/zero point đúng với các giá trị trích từ ONNX bên trên.\n- Weights 696.960 bytes, activations 262.144 bytes; 54/54 epochs hardware theo compiler. Đã cross-compile 23 C units của model/runtime bằng GCC Cortex-M55 thành công; chưa link vào toàn firmware hoặc chạy board.\n- Bản sinh theo memory pool mặc định có weights ở **0x71000000**, khác địa chỉ Model 2 **0x70700000** trong AOI hiện tại. Cần thống nhất memory pool, NOR, CRC/size và runtime của cả hai model trước khi tích hợp.\n\nKhông còn phải chờ Download C Code trên web cho bộ model này. Source firmware và board chưa được sửa/nạp trong bước sinh C.\n',encoding='utf-8')
