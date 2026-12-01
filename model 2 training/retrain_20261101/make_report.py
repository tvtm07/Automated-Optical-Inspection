"""Create the Vietnamese delivery report from measured artifacts, never invented scores."""
import json, shutil, sys, importlib.metadata as md
from pathlib import Path
HERE=Path('C:/Users/Admin/Desktop/AOI/model 2 training/retrain_20261101')
OUT=HERE/'artifacts'
def load(f): return json.loads((OUT/f).read_text(encoding='utf-8-sig'))
a=load('data_audit.json'); e=load('evaluation.json'); c=load('calibration_info.json')
t=load('training_summary.json'); config=load('training_config.json'); manifest=load('artifact_manifest.json')
firmware_check=load('firmware_preprocessing_check.json')
m=e['test_selected_threshold']; default=e['test_default_0_5']; v=e['validation_selected_threshold']
p=e['onnx_parity']; ci=e['clustered_test_uncertainty']; u=e['test_unanimous_only']; q=e['test_majority_2_of_3_only']
def pct(x): return f'{100*x:.2f}%'
cm=m['confusion_matrix_good_ng']
rows='\n'.join(f"| {s} | {a['splits'][s]['frames']} | {a['splits'][s]['n']} | {a['splits'][s]['labels']['good']} | {a['splits'][s]['labels']['ng']} |" for s in ['train','val','test'])
packages=['torch','torchvision','timm','numpy','pandas','scikit-learn','scipy','Pillow','onnx','onnxruntime','matplotlib','safetensors','huggingface-hub']
versions={name:md.version(name) for name in packages}
(HERE/'requirements-training.txt').write_text('--extra-index-url https://download.pytorch.org/whl/cu126\n'+'\n'.join(f'{k}=={v}' for k,v in versions.items())+'\n',encoding='utf-8')
report=f'''# Bàn giao Model 2 MobileNetV2 — 01/11/2026

Đã huấn luyện lại từ ImageNet pretrained với nhãn của ba người, đánh giá trên tập test giữ riêng, xuất ONNX float và calibration NPZ. Model đang nạp trong board và mã firmware chưa được thay đổi.

## 1. Hai file dùng trên STM32AI

- `artifacts/model2_float.onnx`: ONNX float32, opset 13, input `input` `[1,3,128,128]`, output `output` `[1,2]`, batch tĩnh 1. Toàn bộ weights nằm trong một file, không cần `.onnx.data`.
- `artifacts/calibration_data.npz`: {c['samples']} crop từ **train**, {c['class_counts']['good']} GOOD + {c['class_counts']['ng']} NG, lấy từ {c['unique_frames']} ảnh gốc, không augmentation. `x_test` float32 `{c['input_shape']}`, `y_test` one-hot `[N,2]`.
- `artifacts/test_data.npz`: toàn bộ {m['n']} crop **test**, chỉ dùng đánh giá độc lập sau lượng tử hóa, không dùng làm calibration.
- `artifacts/validation_test_64.npz`: 64 mẫu test cân bằng lớp để kiểm tra nhanh nếu cần file nhỏ.
- `artifacts/calibration_input_only.npz`: cùng 256 tensor calibration, chỉ có key `input`; dùng cho công cụ ONNX yêu cầu đặt key bằng tên input. File chính cho ST Cloud là `calibration_data.npz`.

NPZ chính theo ví dụ `x_test`/`y_test` trong [tài liệu chính thức ST Edge AI Developer Cloud](https://stm32ai-cs.st.com/assets/docs/STM32CubeAIDeveloperCloud.html). Tensor đầu vào đã tiền xử lý; không chia 255 hoặc normalize thêm lần nữa. Các file trong thư mục cha `model 2 training` là bản cũ, nên upload đúng file thuộc lần train này.

## 2. Kiểm tra dữ liệu và sửa ghép nhãn

- Kiểm tra đủ {a['image_count']} ảnh từ {a['original_frame_count']} ảnh gốc; tất cả đọc được. Không có ảnh trùng byte hay trùng pixel sau decode.
- Ba CSV có thứ tự dòng khác nhau. Script gộp cũ gán nhãn theo vị trí dòng nên bị lệch ảnh. Bản mới ghép khóa **`stem + pad_index`**, kiểm tra cùng đường dẫn và không trùng khóa.
- So với CSV tổng hợp cũ, có **{a['old_merged_csv_comparison']['disagreed']} nhãn khác trên {a['old_merged_csv_comparison']['matched']} ảnh đối chiếu**. Chi tiết trong `old_merge_mismatches.csv`.
- Chỉ coi `good` và `ng` là phiếu hợp lệ. `review`, `bad` không được tự suy diễn thành NG. Một nhãn cần ít nhất 2 phiếu giống nhau; còn lại loại khỏi train.
- {a['consensus']['unanimous']} ảnh đồng thuận 3/3; {a['consensus']['majority']} ảnh đa số 2/3; {a['consensus']['excluded']} ảnh bị loại. Tổng dùng {a['usable']} ảnh: {a['labels']['good']} GOOD và {a['labels']['ng']} NG.
- Fleiss kappa trên các bộ ba chỉ chứa nhãn nhị phân: {a['fleiss_kappa_binary_triplets']:.4f}. Biểu quyết là nhãn tham chiếu của nhóm, chưa phải ground truth đã được chuyên gia QA xác minh.
- File Excel người 2 có cùng 8.116 khóa, chỉ khác một ô trống tại `img_0195, pad 7`, còn CSV là GOOD; hai người khác đều GOOD. CSV mới hơn Excel và được dùng làm nguồn chính; nhãn đa số của ảnh đó vẫn GOOD trong cả hai trường hợp. Chi tiết `xlsx_comparison.json`.
- `annotations_audit.csv` chứa từng phiếu, đa số, hash ảnh, kích thước, split. `labels_to_review.csv` và các ảnh ghép `review_*.jpg` để team xem ca chưa đồng thuận.

## 3. Chia tập và chống rò rỉ

Bạn xác nhận không có chụp lặp cùng mẫu/phiên. Chia nhóm theo ảnh gốc `stem`; mọi pad cùng ảnh luôn nằm cùng một tập. Dùng StratifiedGroupKFold 7 folds, seed 42: fold 0 test, fold 1 validation, 5 fold còn lại train. Không giao nhau về stem và hash pixel giữa ba tập.

| Tập | Ảnh gốc | Crop pad | GOOD | NG |
|---|---:|---:|---:|---:|
{rows}

Checkpoint và ngưỡng quyết định được chọn bằng validation. Tập test chỉ chạy sau khi đã cố định model và ngưỡng. Calibration chỉ lấy từ train. Split không bảo đảm đánh giá khác nhà máy/thiết bị/ánh sáng nếu dữ liệu ban đầu chưa bao phủ các tình huống đó.

## 4. Cấu hình và tiền xử lý

- MobileNetV2 width multiplier 0.5, `{config['parameter_count']:,}` parameters, ImageNet pretrained chính thức [timm](https://huggingface.co/timm/mobilenetv2_050.lamb_in1k), thay đầu phân loại bằng 2 logits.
- RGB 128×128; resize bilinear half-pixel, clamp mép, làm tròn về uint8 giống `aoi_model2.c`. Giữ kiểu kéo crop thành hình vuông như firmware, không thêm letterbox.
- Chuẩn hóa **mỗi ảnh, từng kênh**: `x = rgb/255`; `z = (x - mean_channel) / max(std_channel, 0.001)`; std population (`ddof=0`). Sau đó NCHW. Không dùng mean/std ImageNet.
- Đã biên dịch mã C firmware trên PC và đối chiếu {firmware_check['sample_count']} crop trải khắp tập dữ liệu: sai lệch INT8 lớn nhất {firmware_check['max_int8_difference']} đơn vị, tỷ lệ phần tử khác nhau cao nhất trong một crop {pct(firmware_check['max_different_fraction'])}, khi dùng thông số lượng tử hóa cũ. Mã C cộng mean/std tuần tự float32 còn Python dùng phép giảm tổng khác thứ tự; cùng công thức không đồng nghĩa trùng bit. Đây là kiểm chứng tiền xử lý C/Python, chưa phải kiểm chứng model INT8 mới trên NPU/ARM. Phải đánh giá lại sau tích hợp.
- Augmentation nhẹ: lật ngang, xoay tối đa 2 độ, scale 0.97–1.03, dịch tối đa 1% kích thước ảnh mỗi hướng (tọa độ normalized ±0.02). Không lật dọc, không xóa vùng hay cắt mất lỗi nhỏ.
- AdamW, class weights chỉ tính từ train, label smoothing 0.03; mẫu 2/3 có trọng số 0.75, mẫu 3/3 có trọng số 1.0.
- Warmup 3 epoch chỉ train classifier và giữ nguyên BN stats backbone; sau đó fine-tune toàn mạng, LR backbone 1e-4 và head 3e-4, cosine decay, batch 64, dropout 0.2.
- Train tối đa 40 epoch, early stopping patience 10 sau ít nhất 15 epoch. Đã chạy {t['epochs_run']} epoch trong {t['total_seconds']:.1f} giây; checkpoint được chọn ở **epoch {t['best_epoch']}**.
- GPU Quadro T1000. Seed được cố định; CUDA `grid_sample` backward có thể có sai khác làm tròn giữa các lần chạy, nên không cam kết tái lập bit-for-bit.

## 5. Kết quả đo trên test độc lập

Ngưỡng float được chọn từ validation: **P(NG) ≥ {e['selected_threshold']:.3f} → NG**. Validation balanced accuracy tại ngưỡng này: {pct(v['balanced_accuracy'])}. Ngưỡng firmware cũ 0.50 cũng được đo riêng.

| Chỉ số trên {m['n']} crop test | Ngưỡng 0.50 | Ngưỡng validation {e['selected_threshold']:.3f} |
|---|---:|---:|
| Accuracy | {pct(default['accuracy'])} | {pct(m['accuracy'])} |
| Balanced accuracy | {pct(default['balanced_accuracy'])} | {pct(m['balanced_accuracy'])} |
| Recall NG | {pct(default['recall_ng'])} | {pct(m['recall_ng'])} |
| Recall GOOD | {pct(default['recall_good'])} | {pct(m['recall_good'])} |
| Precision NG | {pct(default['precision_ng'])} | {pct(m['precision_ng'])} |
| Macro F1 | {default['macro_f1']:.4f} | {m['macro_f1']:.4f} |
| ROC-AUC | {default['roc_auc']:.4f} | {m['roc_auc']:.4f} |

Ma trận nhầm lẫn ở ngưỡng {e['selected_threshold']:.3f}, hàng là nhãn tham chiếu, cột là dự đoán:

| | Dự đoán GOOD | Dự đoán NG |
|---|---:|---:|
| Nhãn GOOD | {cm[0][0]} | {cm[0][1]} |
| Nhãn NG | {cm[1][0]} | {cm[1][1]} |

Còn **{m['false_accept_ng_as_good']} pad NG bị cho qua thành GOOD**, và {m['false_reject_good_as_ng']} pad GOOD bị loại thành NG. Xem `false_accepts_ng_as_good.jpg`, `test_errors.jpg` và `test_predictions.csv`; đây là các ca ưu tiên QA kiểm tra, không tự đổi nhãn theo dự đoán của model.

Khoảng tin cậy 95% bằng 1.000 lần bootstrap theo ảnh gốc: balanced accuracy {pct(ci['balanced_accuracy_95ci'][0])}–{pct(ci['balanced_accuracy_95ci'][1])}, recall NG {pct(ci['ng_recall_95ci'][0])}–{pct(ci['ng_recall_95ci'][1])}. Khoảng này phản ánh lấy mẫu trên tập hiện tại và một checkpoint cố định, không bao gồm mọi biến thiên huấn luyện/điều kiện sản xuất.

Trên {u['n']} mẫu test đồng thuận 3/3: balanced accuracy {pct(u['balanced_accuracy'])}. Trên {q['n']} mẫu chỉ đồng thuận 2/3: {pct(q['balanced_accuracy'])}. `evaluation.json` có thêm ngưỡng ưu tiên recall NG ≥95% trên validation và kết quả test tương ứng; mục tiêu 95% trên validation không bảo đảm 95% ngoài thực tế.

## 6. Kiểm chứng ONNX và calibration

- ONNX checker full-check thành công, shape tĩnh và weights inline được kiểm tra.
- Đối chiếu PyTorch và ONNX Runtime trên toàn bộ **{p['checked_n']} crop validation + test**. Sai lệch logits lớn nhất `{p['logit_max_abs_error']:.8g}`, sai lệch trung bình `{p['logit_mean_abs_error']:.8g}`; **{p['decision_disagreements']} quyết định khác nhau** tại ngưỡng đã chọn.
- NPZ kiểm tra dtype float32, shape đúng, không NaN/Inf, cân bằng lớp, không giao ảnh gốc với val/test. Dải input calibration thực đo [{c['min']:.4f}, {c['max']:.4f}].
- `golden_io.npz` có 16 tensor input và logits ONNX để đối chiếu sau sinh code. `artifact_manifest.json` có SHA256 và kích thước các file quan trọng.

## 7. Đưa lên STM32AI và tích hợp sau lượng tử hóa

1. Upload `model2_float.onnx` trong thư mục artifacts của lần train này.
2. Quantize với `calibration_data.npz`, dùng dữ liệu thực. Chọn input/output INT8 cho triển khai hiện tại; giữ per-channel quantization nếu được hỗ trợ. Theo [ST Cloud](https://stm32ai-cs.st.com/assets/docs/STM32CubeAIDeveloperCloud.html), calibration ngẫu nhiên chỉ phù hợp benchmark bộ nhớ/thời gian, không dùng để xác nhận độ chính xác.
3. Đo lại model INT8 trên `test_data.npz` hoặc kiểm tra nhanh bằng `validation_test_64.npz`; so với float. Không dùng tập test để điều chỉnh lại weights. Nếu chọn ngưỡng INT8 mới, chọn trên validation rồi mới đánh giá test.
4. Khi generate code, chọn STM32N6570-DK / Neural-ART. Kiểm tra layout NCHW, input 3×128×128, hai logits theo thứ tự **GOOD, NG**, và báo cáo RAM/Flash/NPU thực tế.
5. Sau khi có generated C/header/weights mới, phải cập nhật đồng bộ cả model, weights NOR, `IN_SCALE/IN_ZP/OUT_SCALE/OUT_ZP`, CRC/size Model 2 trong `main.c` và ngưỡng `AOI_M2_THR`. Không tái sử dụng thông số lượng tử hóa của model cũ. Xem `deployment_contract.json`.
6. Giữ công thức per-crop normalization đã nêu, kiểm tra golden inputs rồi kiểm thử lại board bằng ảnh chuẩn trước khi bàn giao.

Chưa có kết quả lượng tử hóa ST hoặc benchmark NPU cho model mới, vì bước này bạn sẽ thực hiện trên web. Các chỉ số ở báo cáo là **float32**, không được coi là chỉ số INT8 trên board.

## 8. Trọng số, script và cách chạy

- `model2_best_state_dict.pt`: weights của checkpoint tốt nhất; load bằng `timm.create_model('mobilenetv2_050.lamb_in1k', pretrained=False, num_classes=2, drop_rate=0.2)` rồi `load_state_dict`, `eval()`.
- `model2_checkpoint.pt`: weights tốt nhất, config, epoch và metrics validation.
- `last_checkpoint.pt`: trạng thái cuối cùng kèm optimizer/RNG để hỗ trợ phục hồi thủ công; script hiện không có cờ auto-resume.
- `train.py`, `export_model.py`: pipeline; `predict_pad.py`: thử ONNX trên **ảnh crop pad**, không phải full-frame.
- `training.log`, `history.csv`, `training_config.json`, `training_summary.json`: cấu hình và lịch sử thực tế.
- `requirements-training.txt`: khóa phiên bản các thư viện liên quan; `artifacts/requirements-lock.txt`: bản kê toàn môi trường (bao gồm thư viện hệ thống khác, không cần cài toàn bộ).
- `artifacts/source_annotations/`: bản sao ba CSV đầu vào; ảnh gốc vẫn nằm ở `../anh`.

Ví dụ từ thư mục `model 2 training` trên máy hiện tại:

```powershell
& 'D:\\AOI_Training_Runtime\\venv\\Scripts\\python.exe' -X utf8 retrain_20261101/predict_pad.py anh/img_0000_pad01.jpg
# Chỉ xuất/kiểm tra lại từ checkpoint tốt nhất đã có:
& 'D:\\AOI_Training_Runtime\\venv\\Scripts\\python.exe' -X utf8 -u retrain_20261101/train.py --export-only
```

Muốn train lại, sao chép `train.py` và `export_model.py` vào một thư mục lần chạy mới cùng cấp với `retrain_20261101`, để `HERE.parent` vẫn trỏ tới tập `anh` và ba CSV. Tạo Python 3.14 venv, cài `requirements-training.txt`, tải đúng pretrained revision trong `training_config.json` bằng `huggingface_hub.hf_hub_download` nếu chưa có cache, rồi chạy `train.py`. Script chặn ghi đè khi output đã có weights tốt nhất.

Môi trường GPU được đặt ở `D:\\AOI_Training_Runtime` vì ổ C không đủ chỗ cài CUDA PyTorch. Không xóa dữ liệu hoặc thay môi trường Python cũ của nhóm. Các file trong lần train cũ và firmware/NOR hiện tại được giữ nguyên.
'''
(HERE/'BAO_CAO_TRAIN_MODEL2.md').write_text(report,encoding='utf-8')
(HERE/'README.md').write_text('''# Model 2 MobileNetV2 — bản train ngày 01/11/2026

Hai file upload lên STM32AI:

1. [model2_float.onnx](artifacts/model2_float.onnx)
2. [calibration_data.npz](artifacts/calibration_data.npz)

Đánh giá sau lượng tử hóa: [test_data.npz](artifacts/test_data.npz).

Trọng số: [model2_best_state_dict.pt](artifacts/model2_best_state_dict.pt).

Đọc [báo cáo đầy đủ](BAO_CAO_TRAIN_MODEL2.md) trước khi tích hợp lên board. Nhãn lớp là GOOD=0, NG=1; input RGB NCHW 128×128, chuẩn hóa theo từng crop, không dùng ImageNet mean/std. Model trên board hiện chưa được thay.
''',encoding='utf-8')
source=OUT/'source_annotations'; source.mkdir(exist_ok=True)
for item in a['sources']: shutil.copy2(HERE.parent/item['file'],source/item['file'])
from hashlib import sha256
for f in ['firmware_preprocessing_check.json','xlsx_comparison.json']:
    p=OUT/f; manifest[f]={'bytes':p.stat().st_size,'sha256':sha256(p.read_bytes()).hexdigest()}
for p in [HERE/'train.py',HERE/'export_model.py',HERE/'predict_pad.py',HERE/'BAO_CAO_TRAIN_MODEL2.md',HERE/'requirements-training.txt']:
    manifest['../'+p.name]={'bytes':p.stat().st_size,'sha256':sha256(p.read_bytes()).hexdigest()}
(OUT/'artifact_manifest.json').write_text(json.dumps(manifest,indent=2),encoding='utf-8')
print(json.dumps({'report':str(HERE/'BAO_CAO_TRAIN_MODEL2.md'),'selected_threshold':e['selected_threshold'],
    'test_balanced_accuracy':m['balanced_accuracy'],'test_auc':m['roc_auc'],'false_accepts':m['false_accept_ng_as_good']},indent=2))
