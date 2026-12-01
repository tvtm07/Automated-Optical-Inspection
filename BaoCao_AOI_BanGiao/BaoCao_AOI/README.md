# docs/ - quy ước sửa tài liệu

Từ 2026-09-21: **file .docx là bản chính.** Bạn sửa trực tiếp trong Word, không
cần chạy script.

| File | Vai trò |
| --- | --- |
| `AOI_Plan_updated.docx` | Báo cáo tổng của dự án. **Bản chính, sửa trong Word.** |
| `BaoCao_KhoKhan_VaCachKhacPhuc.docx` | Báo cáo khó khăn và cách khắc phục. **Bản chính, sửa trong Word.** |
| `BaoCao_Loi_TomTat.docx` | Tóm tắt lỗi toàn dự án, bảng tra nhanh 45 lỗi. **Bản chính, sửa trong Word.** |
| `BaoCao_Loi_ChiTiet.docx` | Chi tiết từng lỗi: hiện tượng, nguyên nhân, cách khắc phục. **Bản chính, sửa trong Word.** |
| `BaoCao_DanhGia_Model2.docx` | Đánh giá Model 2 (MobileNetV2 GOOD/NG): embedding, confusion matrix, quét ngưỡng, learning curves, calibration. **Bản chính, sửa trong Word.** |
| `BaoCao_DanhGia_Model1.docx` | Đánh giá Model 1 (YOLOv8n phát hiện pad): float / INT8 / INT8 + DFL float, AP50-95, sai số vị trí box, embedding, learning curves. **Bản chính, sửa trong Word.** |
| `BaoCao_CongCu_UngDung.docx` | Toàn bộ 61 công cụ và ứng dụng đã dùng: nhiệm vụ, ý nghĩa, giai đoạn; ma trận công cụ × giai đoạn. **Bản chính, sửa trong Word.** |
| `BaoCao_KetNoi_Camera_Board.docx` | Báo cáo cũ về đường kết nối camera (đã bị Phase 4 thay thế về mặt kỹ thuật) |
| `AOI_PLAN.md`, `aoi_plan.html` | Bản xem nhanh của báo cáo tổng, do script sinh ra |
| `BaoCao_KhoKhan_VaCachKhacPhuc.md`, `BaoCao_Loi_*.md` | Bản xem nhanh của các báo cáo lỗi, do script sinh ra |
| `build_docs.py`, `build_troubles_report.py`, `build_error_reports.py`, `build_model1_eval_report.py`, `build_model2_eval_report.py`, `build_tools_report.py` | Script đã dùng để tạo bản đầu tiên của các báo cáo |
| `generated/` | Nơi script ghi bản dựng mới; **không phải** bản chính |
| `AOI_Plan_updated_backup_*.docx` | Các bản sao lưu theo ngày |

## Chạy script thì có mất phần tôi sửa không?

Không. Cả ba script có chốt an toàn: nếu file .docx đã tồn tại, script **không
ghi đè** mà ghi bản dựng mới vào `generated/<ngày>_<tên file>.docx` rồi in cảnh
báo. Các file .md và .html vẫn được cập nhật, vì đó chỉ là bản xem nhanh.

Hệ quả cần biết: sau khi bạn sửa tay trong Word, nội dung trong script sẽ **cũ
hơn** file .docx. Đừng lấy `generated/` để thay cho bản chính.

## Muốn cập nhật nội dung báo cáo

Cập nhật thẳng vào file .docx. Cách làm sẽ là **sửa trực tiếp trong file
.docx** bằng python-docx (thêm mục, sửa bảng, sửa đoạn), giữ nguyên mọi thứ bạn
đã viết, chứ không dựng lại từ script. Trước khi sửa sẽ tạo một bản sao lưu
`AOI_Plan_updated_backup_<ngày>.docx`.

Nhớ đóng file trong Word trước khi nhờ sửa, vì Word khoá file khi đang mở.

## Hai báo cáo lỗi dùng chung mã số

`BaoCao_Loi_TomTat` và `BaoCao_Loi_ChiTiet` sinh ra từ cùng một danh sách trong
`build_error_reports.py`, nên không bao giờ lệch nhau. Mỗi lỗi có mã cố định
(E01...E45): bản tóm tắt cho biết lỗi gì, mức độ, đã xử lý chưa; bản chi tiết
tra theo mã đó để xem hiện tượng, nguyên nhân và cách khắc phục. Khi thêm lỗi
mới thì thêm vào cuối danh sách, **không đánh số lại**, vì các tài liệu khác
trích dẫn theo mã.

## Báo cáo đánh giá Model 1 và Model 2

`build_model1_eval_report.py` / `build_model2_eval_report.py` đọc số liệu và hình
từ `evaluation/results/model1/` / `model2/`. Sau khi huấn luyện lại một model:
chạy `evaluation/run_model1_eval.py` hoặc `run_model2_eval.py` (bằng
`E:\app\envs\ai_env\python.exe`), rồi chạy script báo cáo tương ứng. Vì file
.docx đã tồn tại, bản mới sẽ nằm ở `generated/` - so sánh rồi chép phần cần
thiết sang bản chính.

## Tài liệu kỹ thuật của firmware

Không nằm ở đây mà nằm cạnh mã nguồn, vì nó thay đổi theo từng commit firmware:

```
E:\Stm32n6570_AOI_project\Phase4_OnBoardCam_AOI\docs\PHASE4_FIRMWARE.md   cách hệ thống hoạt động
E:\Stm32n6570_AOI_project\Phase4_OnBoardCam_AOI\PHASE4_PLAN.md            nhật ký theo ngày, vì sao có từng thay đổi
```
