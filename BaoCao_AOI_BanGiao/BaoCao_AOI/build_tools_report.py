"""Báo cáo Word: toàn bộ công cụ và ứng dụng đã dùng trong dự án AOI bond-pad.

    python docs/build_tools_report.py
    -> docs/BaoCao_CongCu_UngDung.docx

Mọi công cụ nằm trong một danh sách TOOLS duy nhất; bảng theo nhóm và ma trận
"công cụ x giai đoạn" đều sinh từ đó, nên không thể lệch nhau. Cùng chốt an toàn
như các báo cáo khác: nếu file .docx đã tồn tại (bản chính, có thể đã sửa tay
trong Word) thì không ghi đè mà ghi vào docs/generated/.
"""
from __future__ import annotations

import datetime
import re
from pathlib import Path

from docx import Document
from docx.enum.table import WD_TABLE_ALIGNMENT
from docx.enum.text import WD_ALIGN_PARAGRAPH
from docx.oxml import OxmlElement
from docx.oxml.ns import qn
from docx.shared import Cm, Pt, RGBColor

HERE = Path(__file__).resolve().parent
NAME = "BaoCao_CongCu_UngDung.docx"

ACCENT = RGBColor(0x0A, 0x5B, 0x66)
INK2 = RGBColor(0x46, 0x52, 0x5D)
HL = "E2EFF0"

# ---------------------------------------------------------------------------
# Giai đoạn
# ---------------------------------------------------------------------------
PHASES = [
    ("KH", "Khảo sát và lập kế hoạch", "docs/ (gốc), support/", "08/2026 – 01/09",
     "Chọn camera, đánh giá chế độ 4K so với 1080p, lập kế hoạch và sơ đồ hệ thống, chạy thử các ví dụ mẫu của ST."),
    ("P2", "Kết nối camera USB với board", "Phase2_cam_connect_board", "17/08 – 18/09",
     "Board làm USB host cho webcam HY-6110: nhận MJPEG 1080p, giải mã phần cứng, preview trên LCD."),
    ("P3-AI", "Dữ liệu và huấn luyện AI", "Phase3_ML_training", "30/08 – 22/09",
     "Chụp ảnh, gán nhãn, huấn luyện Model 1 và Model 2, lượng tử hoá, đánh giá, toàn bộ báo cáo tổng hợp."),
    ("P3-FW", "Firmware AOI nhận ảnh từ PC", "Phase3_ObjectDetection_Pad, Phase4_USB_Image_Display", "04/09 – 10/09",
     "Đưa hai model lên NPU, port phần hình học sang C, nhận ảnh 1080p từ PC qua USB CDC."),
    ("P4", "Trạm AOI hoàn chỉnh, camera trên board", "Phase4_OnBoardCam_AOI", "16/09 – 22/09",
     "Hợp nhất P2 và P3-FW: board tự đọc camera, chạy cả chuỗi xử lý, không cần PC; đo đạc, sửa lỗi, rà soát mã."),
]
PCODES = [p[0] for p in PHASES]

# ---------------------------------------------------------------------------
# Công cụ: (nhóm, tên, nhiệm vụ, ý nghĩa trong dự án, [giai đoạn])
# ---------------------------------------------------------------------------
G_HW, G_FW, G_DBG, G_DATA, G_ML, G_BOARD, G_DOC, G_ENV = (
    "Phần cứng và thiết bị",
    "Phát triển firmware",
    "Nạp, gỡ lỗi và chẩn đoán trên board",
    "Thu thập dữ liệu và gán nhãn",
    "Huấn luyện, lượng tử hoá và đánh giá AI",
    "Phân tích kết quả trên board (Tools/ của Phase 4)",
    "Quản lý mã nguồn, tài liệu và báo cáo",
    "Môi trường làm việc và trợ lý AI",
)

TOOLS = [
    # ---- phần cứng ----
    (G_HW, "Board STM32N6570-DK",
     "Board đích: Cortex-M55 800 MHz, bộ tăng tốc AI Neural-ART (NPU), LCD 800×480, PSRAM 32 MB, NOR 128 MB, ST-LINK tích hợp.",
     "Toàn bộ trạm AOI chạy trên board này. NPU chạy hai model; PSRAM giữ ảnh 1080p và các lớp LCD; NOR giữ trọng số model.",
     ["KH", "P2", "P3-FW", "P4"]),
    (G_HW, "Camera HY-6110 (USB UVC)",
     "Webcam USB, VID:PID 0AC8:3420, xuất MJPEG; quảng cáo tới 3840×2160 nhưng cảm biến chỉ khoảng 2 MP thật; tự cấp nguồn 12 V.",
     "Nguồn ảnh duy nhất của dự án. Vì chỉ có cổng USB nên phải tự làm đường USB host; vì chỉ 2 MP thật nên chốt độ phân giải 1080p.",
     PCODES),
    (G_HW, "Mẫu die FOG/DDIC và giá đặt mẫu",
     "Vật được kiểm tra: hàng bond-pad của IC driver màn hình, đặt dưới camera ở zoom 1× (pitch 66,9 px).",
     "Cung cấp 387 ảnh cho tập dữ liệu. Vị trí mẫu là điểm đặt người vận hành căn theo khung hướng dẫn trên LCD, không bù bằng firmware.",
     ["KH", "P3-AI", "P3-FW", "P4"]),
    (G_HW, "Nguồn 12 V, cáp USB-C, cổng CN18",
     "Cấp nguồn cho camera; CN18 là cổng USB host, VBUS 5 V do chip TCPP03 đóng mở.",
     "Camera chỉ kết nối khi có VBUS; khi camera treo, cách phục hồi duy nhất là rút CN18 và tắt 12 V khoảng 10 giây.",
     ["P2", "P4"]),
    (G_HW, "PC Windows 11",
     "Máy phát triển: IDE, Python, huấn luyện trên CPU, chụp ảnh dataset; ở P3-FW còn là nguồn gửi ảnh cho board.",
     "Mọi công cụ phần mềm chạy ở đây. Từ P4 PC không còn nằm trong chuỗi kiểm tra, chỉ dùng để phát triển.",
     PCODES),
    (G_HW, "ST-LINK V3 (trên board) và cổng COM ảo COM9",
     "Nạp chương trình và đọc bộ nhớ qua SWD; console UART của firmware qua cổng COM ảo.",
     "Kênh duy nhất để nạp, xem log và điều khiển board. Lưu ý: cổng COM ảo phát lại log cũ khi mở, cần đóng dấu thời gian phía PC.",
     ["P2", "P3-FW", "P4"]),

    # ---- firmware ----
    (G_FW, "STM32CubeIDE 2.2.0",
     "IDE dựa trên Eclipse: quản lý project (.project/.cproject), build, Run As nạp chương trình vào SRAM; chế độ headless (stm32cubeidec) build không cần mở giao diện.",
     "Toàn bộ firmware được build bằng nó. Chế độ headless cho phép tự động hoá vòng build–nạp–test.",
     ["P2", "P3-FW", "P4"]),
    (G_FW, "GNU Arm toolchain 14.3 và GNU make",
     "arm-none-eabi-gcc biên dịch -O2 cho Cortex-M55; objcopy, objdump, nm, readelf, size, addr2line; make chạy build.",
     "objcopy chuyển trọng số model thành file .hex ở đúng địa chỉ NOR; nm/readelf đo bộ nhớ và tìm địa chỉ biến để đọc qua SWD; addr2line tra ngược địa chỉ lỗi, nhờ đó tìm ra lỗi giải phóng trùng trong USBX.",
     ["P2", "P3-FW", "P4"]),
    (G_FW, "Gói STM32CubeN6 (HAL, LL, BSP, CMSIS)",
     "Driver ngoại vi: USB OTG host, JPEG, DMA2D, LTDC, XSPI (PSRAM, NOR), RIF bảo mật, TCPP03 (VBUS).",
     "Nền tảng của mọi phần cứng. Dự án phải vá HAL cho endpoint isochronous băng thông cao (2 giao dịch/microframe); thiếu bản vá này không khung 1080p nào hoàn chỉnh.",
     ["P2", "P3-FW", "P4"]),
    (G_FW, "Ví dụ mẫu của ST (Ux_Host_VIDEO, GettingStarted_ObjectDetection)",
     "Mã khởi đầu: P2 dựa trên ví dụ USB host video; firmware AOI fork từ ví dụ phát hiện đối tượng.",
     "Rút ngắn nhiều tuần công việc, nhưng mang theo cả những thứ phải gỡ sau này: đường camera CSI thừa, lời gọi BSP làm assert dừng chương trình.",
     ["KH", "P2", "P3-FW", "P4"]),
    (G_FW, "Eclipse ThreadX (Azure RTOS)",
     "Hệ điều hành thời gian thực: 4 luồng (USB 10, AOI 20, video 30, preview 31), mutex cho console và LCD, semaphore cho JPEG.",
     "Bắt buộc vì lớp video của USBX không có chế độ không-RTOS. Thứ tự ưu tiên bảo đảm suy luận AI không bị preview chiếm CPU; ThreadX tô stack 0xEF giúp đo stack còn trống.",
     ["P2", "P4"]),
    (G_FW, "Eclipse USBX",
     "Ngăn xếp USB: lớp host video (UVC) ở P2 và P4; lớp device CDC-ACM ở P3-FW.",
     "Kênh ảnh của cả dự án. Dự án vá 5 file USBX: rò rỉ bộ đệm isochronous, hai lỗi giải phóng trùng, endpoint băng thông cao, và dấu vết cho mọi lần giải phóng sai.",
     ["P2", "P3-FW", "P4"]),
    (G_FW, "HW JPEG codec, DMA2D, jpeg_utils",
     "Giải mã MJPEG bằng phần cứng, DMA2D chuyển YCbCr sang RGB565 (preview) hoặc RGB888 (ảnh kiểm tra).",
     "Preview 720p 29 khung/giây và ảnh 1080p giải mã trong khoảng 78 ms; CPU tự giải mã sẽ không kịp.",
     ["P2", "P4"]),
    (G_FW, "ST Edge AI Core 4.0 (stedgeai)",
     "Chuyển model ONNX INT8 thành mã C và khối trọng số cho NPU Neural-ART (generate, analyze, mpool).",
     "Không có nó hai model không chạy được trên NPU. analyze cho biết lớp nào chạy NPU, lớp nào rơi về CPU; mpool thứ hai đưa trọng số Model 2 ra NOR để khỏi tràn SRAM.",
     ["P3-AI", "P3-FW", "P4"]),
    (G_FW, "Neural-ART runtime (stai API) và thư viện hậu xử lý STM32 vision models",
     "Chạy model trên NPU; giải mã đầu ra YOLOv8 thành box và NMS.",
     "Lớp nối giữa firmware và NPU: mỗi tile Model 1 và mỗi pad Model 2 đi qua đây.",
     ["P3-FW", "P4"]),
    (G_FW, "Git patch (.patch) cho mã nhà cung cấp",
     "Lưu các sửa đổi trong HAL/USBX thành file patch trong repo Phase 2.",
     "Các bản vá không nằm trong bản gốc của ST; lưu thành patch để không mất khi cập nhật middleware.",
     ["P2", "P4"]),

    # ---- nạp, gỡ lỗi, chẩn đoán ----
    (G_DBG, "STM32CubeProgrammer CLI",
     "Nạp ELF vào SRAM qua SWD (đặt MSP, PC), ghi trọng số vào NOR, đọc bộ nhớ khi board đang chạy (HOTPLUG).",
     "Công cụ chẩn đoán chủ lực: đọc thẳng ảnh 1080p và bộ nhớ LCD để đo độ lệch box; dòng \"Voltage 0.00V\" phân biệt board mất điện với firmware treo.",
     ["P2", "P3-FW", "P4"]),
    (G_DBG, "External loader MX66UW1G45G",
     "Trình nạp ngoài cho phép CubeProgrammer ghi vào NOR flash của board.",
     "Cách duy nhất đưa trọng số model vào NOR (Model 1 @ 0x70380000, Model 2 @ 0x70700000). Luôn bật kiểm tra (-v): từng có một lần ghi sai một bit.",
     ["P3-FW", "P4"]),
    (G_DBG, "PuTTY (phiên AOI-UART, 921600 baud)",
     "Console nối tiếp: xem log, gửi lệnh c (chụp), q (dừng camera), v (bật lại VBUS), 0/1/2 (chọn FOV).",
     "Giao diện của người vận hành và của người phát triển; lệnh qua console cho phép điều khiển board mà không cần bấm nút.",
     ["P2", "P3-FW", "P4"]),
    (G_DBG, "Script PowerShell đọc COM9 (cap, cap2, cycle)",
     "Đọc log, gửi lệnh, đóng dấu thời gian phía PC; chu trình nạp – chạy – ghi log.",
     "Tự động hoá các lần test phần cứng. Dấu thời gian loại bỏ log cũ do cổng COM ảo phát lại, thứ từng dẫn tới kết luận sai \"camera mất kết nối\".",
     ["P2", "P4"]),
    (G_DBG, "Đo đạc trong firmware (STAT, DIAG, LCDT, capture budget, [cam])",
     "Firmware tự in số liệu mỗi giây: gói USB, khung ảnh, thời gian giải mã (bộ đếm chu kỳ DWT), thời gian từng bước chụp, stack còn trống.",
     "Chỉ ra đúng nút thắt: preview giật 600 ms giảm còn khoảng 115 ms; 430 ms của thời gian chụp là do camera chứ không do chip.",
     ["P2", "P4"]),
    (G_DBG, "Fault handler có báo cáo (aoi_fault.c)",
     "Khi xảy ra lỗi HardFault/BusFault/..., in một dòng nêu lỗi, địa chỉ lệnh, thanh ghi lỗi, luồng đang chạy, rồi mới dừng.",
     "Trước đây board chỉ im lặng và phải dò thanh ghi bằng tay qua SWD; nay lỗi tự nêu nguyên nhân.",
     ["P4"]),
    (G_DBG, "Tools/swd_dump.py",
     "Đọc ảnh 1080p, lớp overlay, dải strip hoặc bản ghi lỗi từ board đang chạy; địa chỉ lấy từ file ELF.",
     "Địa chỉ buffer đổi theo bố cục bộ nhớ; ghi cứng địa chỉ trong tài liệu từng bị sai mà không ai biết.",
     ["P4"]),
    (G_DBG, "flash_nn_weights.bat, open_uart_log.bat, putty_AOI-UART.reg",
     "Ghi trọng số hai model vào NOR; mở phiên console; cấu hình phiên PuTTY.",
     "Gói các thao tác lặp lại thành một cú nhấp, kèm nhắc việc bắt buộc: rút điện board sau khi ghi NOR.",
     ["P3-FW", "P4"]),

    # ---- dữ liệu và gán nhãn ----
    (G_DATA, "Ứng dụng Camera của Windows, capture.py, preview.py",
     "Chụp ảnh die qua PC (OpenCV/DirectShow); preview.py hiển thị độ nét (phương sai Laplacian) để chỉnh ống kính.",
     "Tạo 387 ảnh của tập dữ liệu, cùng một camera với trạm thật.",
     ["KH", "P3-AI"]),
    (G_DATA, "ingest.py, to_1080p.py, dataset_stats.py, make_seed_set.py",
     "Nhập ảnh và lập manifest, thu 4K về 1080p, thống kê và ảnh tổng quan, chọn tập mồi khoảng 60 ảnh.",
     "Đưa ảnh thô vào một cấu trúc thống nhất; phân tích 4K cho thấy không có thêm chi tiết (SSIM ~0,97), từ đó chốt 1080p.",
     ["KH", "P3-AI"]),
    (G_DATA, "crop_strips.py",
     "Công cụ tương tác cắt dải 1732×256 chứa hàng pad từ mỗi ảnh 1080p.",
     "Kích thước strip này trở thành vùng ROI cố định của firmware và khung hướng dẫn trên LCD.",
     ["P3-AI"]),
    (G_DATA, "Roboflow (web) và import_roboflow.py",
     "Gán box cho mọi pad trên 387 strip; xuất định dạng YOLOv8 và nhập về cây dữ liệu.",
     "Toàn bộ nhãn của Model 1. Quyết định gán nhãn trên strip thay vì ảnh 4K giúp nhanh hơn nhiều.",
     ["P3-AI"]),
    (G_DATA, "make_tiles.py",
     "Cắt strip thành 3 tile xám 640×256 (chồng 94 px) và chuyển nhãn theo.",
     "Đúng cách firmware đưa ảnh vào Model 1, nên model được huấn luyện trên chính dạng dữ liệu nó gặp trên board.",
     ["P3-AI"]),
    (G_DATA, "make_pad_crops.py",
     "Cắt 8116 ảnh pad (21 pad có dây mỗi strip) từ khung 1080p gốc.",
     "Dữ liệu đầu vào của Model 2.",
     ["P3-AI"]),
    (G_DATA, "label_pad_crops.py, rank_strips.py, model2_stats.py",
     "Gán GOOD/NG bằng bàn phím, một phím mỗi ảnh; xếp strip theo mức gỉ để gán những strip nhiều lỗi trước; theo dõi tiến độ.",
     "Tạo 749 nhãn GOOD và 2983 nhãn NG gán tay cho Model 2.",
     ["P3-AI"]),
    (G_DATA, "relabel_ng_planA.py",
     "Chấm lại ảnh NG bằng điểm số bất biến với ám màu: chuyển 580 ảnh rõ ràng sạch sang GOOD, tách 846 ảnh mập mờ.",
     "Gỡ được lần huấn luyện Model 2 đầu tiên bị sụp đổ; nhưng khi đánh giá sau này, chính nhóm nhãn tự động là nguồn nhiễu chính.",
     ["P3-AI"]),
    (G_DATA, "split_model2.py, pack_model2.py",
     "Chia train/val/test cố định theo strip (nhãn tự động chỉ vào train); đóng gói thành zip để tải lên Colab.",
     "Bảo đảm tập test không rò dữ liệu từ tập train.",
     ["P3-AI"]),
    (G_DATA, "label_pads.py và cấu hình Label Studio",
     "Công cụ gán box ngoại tuyến.",
     "Phương án dự phòng khi không dùng được Roboflow; không dùng làm công cụ chính.",
     ["P3-AI"]),

    # ---- huấn luyện, lượng tử hoá, đánh giá ----
    (G_ML, "Google Colab và Jupyter notebook",
     "GPU miễn phí để huấn luyện: train_model1_colab, train_model2_colab, dump_dets_colab.",
     "Model 1 huấn luyện xong trong khoảng 8 phút trên GPU; máy phát triển không có GPU.",
     ["P3-AI"]),
    (G_ML, "Ultralytics YOLOv8",
     "Huấn luyện Model 1 (yolov8n, một lớp \"pad\"), xuất ONNX, lưu lịch sử huấn luyện results.csv.",
     "Model 1 đạt recall 1,000 trên tập test; lịch sử huấn luyện dùng lại cho báo cáo đánh giá.",
     ["P3-AI"]),
    (G_ML, "PyTorch, torchvision, timm",
     "Huấn luyện Model 2 MobileNetV2-0.5 từ trọng số ImageNet; huấn luyện lại trên máy để lấy learning curve.",
     "Model 2 GOOD/NG; bản huấn luyện lại cho thấy recall GOOD giảm dần theo epoch.",
     ["P3-AI", "P4"]),
    (G_ML, "ONNX và onnxruntime (kể cả quantization)",
     "Định dạng trung gian giữa huấn luyện và ST Edge AI; lượng tử hoá INT8 tĩnh; chạy model trên PC để đối chiếu với board.",
     "Phát hiện việc nén INT8 phần giải mã DFL làm lệch box (2,84 px so với 0,78 px) và tạo bản sửa đang chạy trên board.",
     ["P3-AI", "P4"]),
    (G_ML, "quantize_int8.py, quantize_model2.py, Tools/quantize_model1_dfl_float.py",
     "Lượng tử hoá hai model; bản DFL-float giữ riêng phần giải mã toạ độ ở float.",
     "Sinh ra đúng các model đang chạy trên NPU.",
     ["P3-AI", "P4"]),
    (G_ML, "OpenCV, NumPy, Pillow",
     "Xử lý ảnh: thu nhỏ, chuyển xám, so khớp mẫu NCC tìm dấu \"L\"/\"+\", nội suy tuyến tính.",
     "Mọi bước tiền xử lý được làm giống hệt firmware; lệch cách thu nhỏ ảnh từng làm Model 2 đổi kết luận.",
     ["KH", "P3-AI", "P4"]),
    (G_ML, "Gói src/aoi_pad và config/project.yaml",
     "Bản Python tham chiếu của phần hình học (geometry.py, frame.py) và toàn bộ hằng số dự án.",
     "Nguồn gốc của aoi_geometry.c trên board; một chỗ duy nhất cho kích thước strip, tile, pitch.",
     ["P3-AI", "P3-FW"]),
    (G_ML, "eval_geometry.py, eval_dets.py, eval_e2e.py, infer.py",
     "Kiểm chứng phần hình học trên nhãn thật và trên phát hiện thật; chạy cả chuỗi xử lý trên PC giống board.",
     "Đo được độ chính xác của từng khâu trước khi đưa lên board.",
     ["P3-AI"]),
    (G_ML, "gen_geometry_fixtures.py, verify_geometry_c.py, test_aoi_geometry.c",
     "Sinh dữ liệu mẫu từ bản Python, kiểm tra bản C cho kết quả giống hệt.",
     "Bảo đảm bản port C đúng trước khi nạp; phần FOV và box khớp đường của P4 chưa có kiểm thử tương tự.",
     ["P3-AI", "P3-FW"]),
    (G_ML, "Bộ đánh giá evaluation/ (scikit-learn, umap-learn, matplotlib, seaborn, pandas)",
     "Embedding t-SNE/UMAP/PCA, confusion matrix, AP50/AP50-95, calibration, quét ngưỡng, learning curve; sinh báo cáo đánh giá hai model.",
     "Chỉ ra nhãn GOOD tự động là nguyên nhân Model 2 loại oan pad tốt; xác nhận Model 1 không bỏ sót pad nào.",
     ["P3-AI", "P4"]),
    (G_ML, "Hugging Face Hub",
     "Nguồn tải trọng số ImageNet cho timm.",
     "Điểm khởi đầu của Model 2 và của lần huấn luyện lại.",
     ["P3-AI", "P4"]),

    # ---- phân tích trên board ----
    (G_BOARD, "fov_offline.py, fov_mark.py, mark_offset.py",
     "Đo hai dấu hiệu nhận biết vùng FOV (pad giả, dấu in) trên 387 strip; đo khoảng cách từ dấu in tới pad.",
     "Cơ sở cho tính năng tự nhận FOV 1/FOV 2 và đánh số pad đúng theo số in trên die (0,797 và 0,807 pitch).",
     ["P4"]),
    (G_BOARD, "box_vs_pad.py, box_error_src.py",
     "Đo từng box vẽ trên LCD so với mép pad thật trong cùng ảnh chụp.",
     "Tìm ra ba nguyên nhân lệch box (box cụt ở mép tile, tile có pad sát biên, làm tròn toạ độ) và dẫn tới phát hiện lỗi INT8.",
     ["P4"]),
    (G_BOARD, "eval_model1_int8_boxes.py",
     "So độ chính xác vị trí box của bản float, INT8 và bản trên board, trên tile test và trên ảnh chụp bằng board.",
     "Chứng minh lỗi nằm ở lượng tử hoá chứ không ở ảnh hay camera.",
     ["P4"]),
    (G_BOARD, "board_pad_crops.py",
     "Cắt ảnh từng pad từ ảnh chụp bằng chính board, bằng phần hình học của firmware, kèm manifest để gán nhãn.",
     "Chuẩn bị tập test Model 2 bằng ảnh camera thật, việc cần làm trước khi huấn luyện lại.",
     ["P4"]),
    (G_BOARD, "pc_send_webcam.py, send_image_serial.py",
     "PC chụp webcam và gửi ảnh cho board qua USB CDC; thử nghiệm hiển thị ảnh qua CDC.",
     "Thay camera trong khi board chưa làm được USB host; bỏ đi từ P4.",
     ["P3-FW"]),

    # ---- tài liệu, báo cáo ----
    (G_DOC, "Git",
     "Quản lý phiên bản cho 4 repo; mỗi thay đổi firmware chỉ commit sau khi test trên board đạt.",
     "Lịch sử đầy đủ để quay lại bản chạy tốt; không đẩy lên remote vì origin là repo công khai của ST.",
     PCODES),
    (G_DOC, "python-docx và các script build_*.py",
     "Sinh báo cáo Word, Markdown, HTML từ dữ liệu: báo cáo tổng, khó khăn, danh mục lỗi, đánh giá hai model, báo cáo này.",
     "Số liệu trong báo cáo lấy thẳng từ kết quả, không chép tay; script không ghi đè bản Word đã sửa tay.",
     ["P3-AI", "P4"]),
    (G_DOC, "Microsoft Word",
     "Bản chính của các báo cáo, người dùng sửa trực tiếp; tự động hoá qua COM để xuất PDF kiểm tra bố cục.",
     "Định dạng bàn giao cuối cùng của dự án.",
     ["KH", "P3-AI", "P4"]),
    (G_DOC, "Microsoft PowerPoint",
     "Bài trình bày tổng quan hệ thống (AOI_System_Overview_v3.pptx).",
     "Trình bày kiến trúc hệ thống cho người nghe không chuyên.",
     ["KH", "P3-AI"]),
    (G_DOC, "PyMuPDF",
     "Chuyển trang PDF thành ảnh để soát bố cục báo cáo.",
     "Phát hiện bảng bị cắt qua trang, trang thừa, số in sai định dạng trước khi giao.",
     ["P4"]),
    (G_DOC, "Markdown (PHASE4_FIRMWARE.md, PHASE4_PLAN.md, HANDOFF.md, README)",
     "Tài liệu kỹ thuật đặt cạnh mã nguồn: cách hệ thống hoạt động, nhật ký theo ngày, hướng dẫn cho phiên làm việc sau.",
     "Ai tiếp quản cũng đọc được hiện trạng và lý do của từng thay đổi.",
     PCODES),
    (G_DOC, "Trang kết quả tương tác (HTML)",
     "Trang web trình bày kết quả đánh giá Model 2 với hình và bảng.",
     "Cách trình bày nhanh trước khi chuyển thành báo cáo Word.",
     ["P4"]),

    # ---- môi trường ----
    (G_ENV, "Trợ lý AI lập trình (tích hợp trong VS Code)",
     "Đọc và viết mã, build, nạp, đọc log, phân tích dữ liệu, viết báo cáo; bộ nhớ lưu kiến thức giữa các phiên.",
     "Thực hiện phần lớn công việc phát triển và chẩn đoán cùng người dùng; bộ nhớ giữ lại các bẫy đã gặp để không lặp lại.",
     ["P2", "P3-AI", "P3-FW", "P4"]),
    (G_ENV, "Visual Studio Code",
     "Trình soạn thảo mã và môi trường chạy trợ lý AI lập trình.",
     "Nơi làm việc hằng ngày ngoài CubeIDE.",
     ["P2", "P3-AI", "P3-FW", "P4"]),
    (G_ENV, "Anaconda và pip (môi trường base, ai_env)",
     "Quản lý môi trường Python: base cho xử lý ảnh và onnxruntime, ai_env cho PyTorch/timm.",
     "Tách các thư viện nặng; máy chỉ có CPU nên huấn luyện dài chạy nền.",
     ["P3-AI", "P4"]),
    (G_ENV, "PowerShell 5.1",
     "Tự động hoá: build headless, gọi CubeProgrammer, đọc cổng COM, xử lý file.",
     "Nối các công cụ thành một vòng làm việc lặp lại được.",
     PCODES),
]

GROUPS = [G_HW, G_FW, G_DBG, G_DATA, G_ML, G_BOARD, G_DOC, G_ENV]

FLOWS = [
    ("Model 1 – từ ảnh chụp tới NPU",
     "Chụp ảnh (Camera của Windows, capture.py) → ingest.py, to_1080p.py → crop_strips.py → Roboflow → "
     "import_roboflow.py → make_tiles.py → Google Colab + Ultralytics → ONNX → quantize_model1_dfl_float.py "
     "(onnxruntime) → ST Edge AI Core → objcopy thành .hex → CubeProgrammer + external loader ghi NOR @ 0x70380000."),
    ("Model 2 – từ ảnh pad tới NPU",
     "make_pad_crops.py → rank_strips.py → label_pad_crops.py → relabel_ng_planA.py → split_model2.py, pack_model2.py → "
     "Google Colab + timm → ONNX → quantize_model2.py → ST Edge AI Core (mpool NOR) → ghi NOR @ 0x70700000."),
    ("Vòng build – nạp – test firmware",
     "Sửa mã (VS Code + trợ lý AI) → build headless (STM32CubeIDE hoặc make) → gửi \"q\" qua COM9 (PowerShell) → "
     "CubeProgrammer nạp ELF vào SRAM → gửi \"c\" → đọc các dòng AOI: → swd_dump.py, box_vs_pad.py nếu cần đo → commit Git."),
    ("Đánh giá và báo cáo",
     "evaluation/ (run_model1_eval.py, run_model2_eval.py) → hình PNG và bảng CSV → build_*_report.py (python-docx) → "
     "Word → xuất PDF (Word COM) → PyMuPDF soát từng trang."),
]


# ---------------------------------------------------------------------------
# helpers định dạng (giống các build_*_report.py khác)
# ---------------------------------------------------------------------------
def add_runs(par, text, size=None, color=None, italic=False, bold=False):
    for i, chunk in enumerate(re.split(r"\*\*(.+?)\*\*", text)):
        if not chunk:
            continue
        r = par.add_run(chunk)
        r.bold = bold or (i % 2 == 1)
        r.italic = italic
        if size:
            r.font.size = Pt(size)
        if color is not None:
            r.font.color.rgb = color
    return par


def para(doc, text="", style=None, size=None, color=None, italic=False, after=6):
    p = doc.add_paragraph(style=style)
    add_runs(p, text, size, color, italic)
    p.paragraph_format.space_after = Pt(after)
    return p


def shade(cell, fill):
    shd = OxmlElement("w:shd")
    shd.set(qn("w:val"), "clear")
    shd.set(qn("w:color"), "auto")
    shd.set(qn("w:fill"), fill)
    cell._tc.get_or_add_tcPr().append(shd)


def table(doc, header, rows, widths, size=8.5, center_cols=(), bold_first=True):
    tb = doc.add_table(rows=1, cols=len(header))
    tb.style = "Light Grid Accent 1"
    tb.alignment = WD_TABLE_ALIGNMENT.CENTER
    trpr = tb.rows[0]._tr.get_or_add_trPr()
    th = OxmlElement("w:tblHeader")
    th.set(qn("w:val"), "true")
    trpr.append(th)
    for i, h in enumerate(header):
        c = tb.rows[0].cells[i]
        c.text = ""
        r = c.paragraphs[0].add_run(h)
        r.bold = True
        r.font.size = Pt(size)
        if i in center_cols:
            c.paragraphs[0].alignment = WD_ALIGN_PARAGRAPH.CENTER
    for row in rows:
        cells = tb.add_row().cells
        for i, v in enumerate(row):
            p = cells[i].paragraphs[0]
            r = p.add_run(str(v))
            r.font.size = Pt(size)
            r.bold = bold_first and i == 0
            if i in center_cols:
                p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    for row in tb.rows:
        # hàng không bị ngắt đôi khi sang trang
        trpr = row._tr.get_or_add_trPr()
        cs = OxmlElement("w:cantSplit")
        cs.set(qn("w:val"), "true")
        trpr.append(cs)
        for c, w in zip(row.cells, widths):
            c.width = Cm(w)
    doc.add_paragraph().paragraph_format.space_after = Pt(2)
    return tb


def page_number_footer(section, label):
    p = section.footer.paragraphs[0]
    p.alignment = WD_ALIGN_PARAGRAPH.RIGHT
    r = p.add_run(f"{label}  ·  trang ")
    r.font.size = Pt(8)
    r.font.color.rgb = INK2
    fld = OxmlElement("w:fldSimple")
    fld.set(qn("w:instr"), "PAGE")
    rr, rpr, sz, t = OxmlElement("w:r"), OxmlElement("w:rPr"), OxmlElement("w:sz"), OxmlElement("w:t")
    sz.set(qn("w:val"), "16")
    rpr.append(sz)
    t.text = "1"
    rr.append(rpr)
    rr.append(t)
    fld.append(rr)
    p._p.append(fld)


def save_guarded(doc, name: str) -> Path:
    out = HERE / name
    if out.exists():
        gen = HERE / "generated"
        gen.mkdir(exist_ok=True)
        out = gen / f"{datetime.date.today():%Y%m%d}_{name}"
        print(f"  ! {name} exists and is the master (hand-edited in Word) - not touched.")
        print(f"    fresh render written to {out.relative_to(HERE)} instead.")
    doc.save(out)
    return out


# ---------------------------------------------------------------------------
# nội dung
# ---------------------------------------------------------------------------
def build() -> Path:
    doc = Document()
    sec = doc.sections[0]
    sec.page_height, sec.page_width = Cm(29.7), Cm(21.0)
    sec.left_margin = sec.right_margin = Cm(2.0)
    sec.top_margin = sec.bottom_margin = Cm(1.8)
    page_number_footer(sec, "Công cụ và ứng dụng")
    st = doc.styles["Normal"]
    st.font.name = "Calibri"
    st.font.size = Pt(10.5)
    for sname, size in (("Heading 1", 15), ("Heading 2", 12), ("Title", 24)):
        s = doc.styles[sname]
        s.font.name = "Calibri"
        s.font.size = Pt(size)
        s.font.color.rgb = ACCENT if sname != "Title" else RGBColor(0x13, 0x17, 0x1C)

    n_tools = len(TOOLS)
    doc.add_paragraph("Công cụ và ứng dụng trong dự án AOI bond-pad", style="Title")
    para(doc, f"STM32N6570-DK · camera HY-6110 · hai model AI trên NPU · ngày {datetime.date.today():%Y-%m-%d} · "
              f"{n_tools} công cụ, {len(GROUPS)} nhóm, {len(PHASES)} giai đoạn", size=9, color=INK2, italic=True, after=10)
    para(doc, "Báo cáo liệt kê toàn bộ phần cứng, phần mềm, thư viện và script đã dùng để xây dựng trạm kiểm tra "
              "bond-pad tự động: từ lúc chụp ảnh lập tập dữ liệu, huấn luyện hai model, đưa model lên NPU, tới lúc "
              "board tự đọc camera và kết luận GOOD/NG. Với mỗi công cụ báo cáo nêu **nhiệm vụ** (nó làm gì), "
              "**ý nghĩa trong dự án** (nó giải quyết được gì, hoặc kết quả nào có được nhờ nó) và **giai đoạn** dùng tới nó.")

    # ----- 1. giai đoạn -----
    doc.add_heading("1.  Các giai đoạn của dự án", level=1)
    para(doc, "Mã giai đoạn dưới đây được dùng trong mọi bảng của báo cáo. Các giai đoạn chồng lên nhau về thời gian: "
              "phần AI (P3-AI) chạy song song với phần camera (P2) và phần firmware (P3-FW, P4).")
    table(doc, ["Mã", "Giai đoạn", "Thư mục", "Thời gian", "Nội dung chính"],
          [list(p) for p in PHASES], widths=(1.4, 3.3, 3.8, 2.3, 6.2))

    # ----- 2. ma trận -----
    doc.add_heading("2.  Bảng tổng hợp: công cụ theo giai đoạn", level=1)
    para(doc, "Dấu ● cho biết công cụ được dùng trong giai đoạn đó. Chi tiết nhiệm vụ và ý nghĩa ở các mục 3 – 10.")
    counts = {c: 0 for c in PCODES}
    rows = []
    for g in GROUPS:
        rows.append([g.upper()] + [""] * len(PCODES))
        for grp, name, _, _, ph in TOOLS:
            if grp != g:
                continue
            rows.append([name] + ["●" if c in ph else "" for c in PCODES])
            for c in ph:
                counts[c] += 1
    tb = table(doc, ["Công cụ"] + PCODES, rows, widths=(8.5,) + (1.7,) * len(PCODES), size=8,
               center_cols=tuple(range(1, len(PCODES) + 1)), bold_first=False)
    group_labels = {g.upper() for g in GROUPS}
    for row in tb.rows[1:]:
        if row.cells[0].text in group_labels:
            for c in row.cells:
                shade(c, HL)
                c.paragraphs[0].paragraph_format.keep_with_next = True   # never alone at a page end
                for r in c.paragraphs[0].runs:
                    r.bold = True
    para(doc, "Số công cụ dùng trong mỗi giai đoạn: " +
              ", ".join(f"{c} {counts[c]}" for c in PCODES) + ".", size=9.5, color=INK2)

    # ----- 3..10. theo nhóm -----
    intro = {
        G_HW: "Thiết bị vật lý tạo nên trạm kiểm tra và máy dùng để phát triển.",
        G_FW: "Công cụ và thư viện để viết, build firmware và đưa hai model AI lên NPU.",
        G_DBG: "Công cụ để nạp chương trình, xem board đang làm gì và tìm nguyên nhân khi nó làm sai. "
               "Phần lớn lỗi khó của dự án không báo lỗi, nên nhóm này quyết định tốc độ sửa lỗi.",
        G_DATA: "Công cụ biến ảnh chụp thành tập dữ liệu có nhãn cho hai model.",
        G_ML: "Công cụ huấn luyện, nén (lượng tử hoá) và đo chất lượng hai model.",
        G_BOARD: "Script chạy trên PC để đo những gì board thực sự làm, dựa trên ảnh và bộ nhớ đọc từ board.",
        G_DOC: "Công cụ giữ lịch sử mã nguồn và tạo tài liệu, báo cáo.",
        G_ENV: "Môi trường làm việc hằng ngày.",
    }
    for k, g in enumerate(GROUPS, start=3):
        doc.add_heading(f"{k}.  {g}", level=1)
        para(doc, intro[g], size=10)
        rows = [[name, task, mean, ", ".join(ph) if ph != PCODES else "tất cả"]
                for grp, name, task, mean, ph in TOOLS if grp == g]
        table(doc, ["Công cụ", "Nhiệm vụ", "Ý nghĩa trong dự án", "Giai đoạn"], rows,
              widths=(3.4, 5.6, 6.1, 1.9))

    # ----- 11. chuỗi công cụ -----
    doc.add_heading(f"{len(GROUPS) + 3}.  Công cụ nối với nhau thế nào", level=1)
    para(doc, "Bốn luồng công việc chính, theo thứ tự công cụ được dùng:")
    for title, chain in FLOWS:
        p = doc.add_paragraph(style="List Number")
        add_runs(p, f"**{title}.** ", size=10)
        add_runs(p, chain, size=10, color=INK2)
        p.paragraph_format.space_after = Pt(5)

    # ----- 12. ghi chú -----
    doc.add_heading(f"{len(GROUPS) + 4}.  Ghi chú", level=1)
    for t in [
        "Phiên bản công cụ là phiên bản tại thời điểm viết báo cáo (STM32CubeIDE 2.2.0, GNU Arm 14.3, ST Edge AI Core 4.0, "
        "Python 3.10/3.13, torch 2.12).",
        "Script được nêu theo tên file; vị trí: scripts/, evaluation/, src/ và docs/ trong Phase3_ML_training; Tools/ trong "
        "Phase4_OnBoardCam_AOI.",
        "Các bẫy khi dùng từng công cụ (ví dụ nạp bằng -run không đủ, phải rút điện sau khi ghi NOR) được ghi trong báo cáo "
        "khó khăn và danh mục lỗi cùng thư mục.",
    ]:
        para(doc, t, style="List Bullet", after=4)

    return save_guarded(doc, NAME)


if __name__ == "__main__":
    print("wrote", build())
