"""Build two error reports from one catalogue, so they can never disagree.

    python docs/build_error_reports.py

  BaoCao_Loi_TomTat.docx / .md    - bản tóm tắt: bảng tra nhanh toàn bộ lỗi
  BaoCao_Loi_ChiTiet.docx / .md   - bản chi tiết: từng lỗi một, đủ trường

Mỗi lỗi có mã cố định (E01, E02, ...). Khi thêm lỗi mới thì thêm vào cuối danh
sách ERRORS, không đánh số lại, để các tài liệu khác trích dẫn được.

Nguồn: AOI_Plan_updated.docx (mục 7, 8, 14, 15), BaoCao_KhoKhan_VaCachKhacPhuc,
Phase4_OnBoardCam_AOI/PHASE4_PLAN.md, lịch sử commit của ba repo.
"""
from __future__ import annotations

import datetime
from pathlib import Path

HERE = Path(__file__).resolve().parent
REV = ("STM32N6570-DK – AOI kiểm tra bond-pad – danh mục lỗi toàn dự án – "
       "ngày 2026-09-21 – 45 lỗi, 39 đã xử lý")

# id, giai đoạn, nhóm, tên lỗi, hiện tượng, nguyên nhân, cách khắc phục, mức độ, trạng thái, tham chiếu
E = [
    ("E01", "Phase 3 - dữ liệu", "Dữ liệu",
     "Ảnh chụp tay nên hàng pad không cố định",
     "Hàng pad nằm lệch, nghiêng tới 5 độ, có khi chạy ra ngoài mép ảnh; màu ảnh đổi theo buổi chụp.",
     "Không có bàn máy, thao tác cầm tay.",
     "Bỏ ý định dùng vùng cắt cố định để tìm pad. Dùng AI tìm mọi pad rồi khớp một lưới đều khoảng "
     "cách lên các phát hiện; Model 1 chạy trên ảnh xám để loại ảnh hưởng của màu.",
     "Cao", "Đã xử lý", "AOI_PLAN mục 1, 9"),

    ("E02", "Phase 3 - dữ liệu", "Dữ liệu",
     "Không phân biệt được pad thật và pad giả bằng hình dáng",
     "Pad có dây bond và pad giả trông giống hệt nhau trên ảnh.",
     "Hai loại pad chỉ khác nhau ở chức năng, không khác ở bề ngoài.",
     "Định nghĩa lại bài toán: 21 pad cần kiểm tra là 21 pad đầu tiên tính từ số in trên die, tức "
     "là bài toán vị trí. Model 1 tìm mọi pad, bước hình học giữ đúng 21 ô từ mốc neo.",
     "Cao", "Đã xử lý", "AOI_PLAN mục 3, 9"),

    ("E03", "Phase 3 - dữ liệu", "Hình học",
     "Quy tắc đếm pad từ trái sang cho kết quả sai",
     "Số thứ tự pad lệch trên phần lớn ảnh.",
     "Ảnh strip thường chứa 1-3 pad giả bên trái pad 1; nếu pad 1 bị thiếu thì mọi số lệch theo.",
     "Neo theo dấu '+' in trên die bằng so khớp mẫu NCC, tức neo từ phía pad 21, độc lập với pad 1.",
     "Cao", "Đã xử lý", "AOI_PLAN mục 9"),

    ("E04", "Phase 3 - huấn luyện", "AI",
     "Model 2 sụp đổ ở lần huấn luyện đầu tiên",
     "Model dự đoán NG cho mọi ảnh đầu vào.",
     "Nhiều ảnh được gán NG bằng tay lại là pad trông sạch, giống hệt ảnh GOOD, nên không có ranh "
     "giới nào để học.",
     "Chấm lại ảnh NG bằng điểm số bất biến với ám màu: chuyển 580 ảnh rõ ràng sạch sang GOOD, tách "
     "846 ảnh mập mờ khỏi tập huấn luyện, giữ 2983 ảnh NG. Sau đó đạt AUC 0,94 trên tập test.",
     "Cao", "Đã xử lý", "AOI_PLAN mục 8"),

    ("E05", "Phase 3 - huấn luyện", "AI",
     "Lượng tử hoá INT8 làm lớp Sigmoid cuối của Model 1 sụp về 0",
     "Sau khi nén, độ tin cậy của mọi ô đúng bằng 0,0 trong khi toạ độ box vẫn bình thường.",
     "Lớp kích hoạt cuối quá nhạy với dải giá trị int8.",
     "Loại ba node cuối (Sigmoid và hai Concat cạnh nó) khỏi việc lượng tử hoá, giữ ở float; thân "
     "mạng vẫn int8 chạy trên NPU.",
     "Cao", "Đã xử lý", "AOI_PLAN mục 7"),

    ("E06", "Phase 3 - M6", "USB",
     "Cổng USB device enumerate được nhưng không truyền gì",
     "Windows nhìn thấy cổng COM, nhưng không có dữ liệu nào qua lại.",
     "Đoạn khởi tạo USB chép từ dự án mẫu thiếu lời gọi HAL_PCD_Start().",
     "Gọi HAL_PCD_Start() sau khi khởi tạo.",
     "Cao", "Đã xử lý", "AOI_PLAN mục 14"),

    ("E07", "Phase 3 - M6", "USB",
     "Lớp CDC không bao giờ được kích hoạt",
     "Thiết bị enumerate thành công, nhưng hàm kích hoạt CDC không chạy. Nhìn từ máy tính giống hệt "
     "một thiết bị bình thường.",
     "Thiếu định nghĩa UX_DEVICE_BIDIRECTIONAL_ENDPOINT_SUPPORT. CDC-ACM dùng chung số endpoint 1 "
     "cho hai chiều; không có định nghĩa này USBX gộp hai chiều vào một ô theo dõi và tạo endpoint "
     "thứ hai thất bại âm thầm.",
     "Thêm định nghĩa vào ux_user.h.",
     "Cao", "Đã xử lý", "AOI_PLAN mục 14"),

    ("E08", "Phase 3 - M6", "Bộ nhớ",
     "Tràn stack làm NPU báo lỗi bus",
     "NPU báo BUSIF0/1 ERR ở lần suy luận kế tiếp, không phải một cú sập rõ ràng.",
     "Các mảng box và bộ đệm hình học khai báo cục bộ trong main(), cộng chuỗi gọi sâu vài KB của "
     "aoi_fit_lattice, vượt stack 16 KB.",
     "Chuyển các bộ đệm thành static, nâng _Min_Stack_Size lên 24 KB.",
     "Cao", "Đã xử lý", "AOI_PLAN mục 14"),

    ("E09", "Phase 3 - M6", "Bộ nhớ",
     "Trọng số Model 2 làm tràn SRAM nội 584 KB",
     "Liên kết thất bại vì vùng nhớ nội tràn.",
     "ST Edge AI mặc định sinh trọng số ở chế độ relative_mode, khối ~700 KB biên dịch thẳng vào "
     ".rodata tức SRAM nội. Kèm theo là lỗi thiếu ec_copy_blob/ec_reloc do quên biên dịch ecloader.c.",
     "Sinh lại với .mpool thứ hai trỏ vào NOR ở chế độ absolute_mode, địa chỉ 0x70700000; biên dịch "
     "thêm ecloader.c.",
     "Cao", "Đã xử lý", "AOI_PLAN mục 14"),

    ("E10", "Phase 3 - M6", "Công cụ",
     "Build headless của CubeIDE ghi vào thư mục Debug của project",
     "Kết quả build không nằm trong workspace được chỉ định.",
     "Cách CubeIDE xử lý tuỳ chọn -import.",
     "Chấp nhận và ghi nhớ: tiện để chữa trạng thái build hỏng, nhưng hai phiên build song song "
     "cùng một project sẽ giẫm lên nhau.",
     "Thấp", "Đã hiểu rõ", "AOI_PLAN mục 14"),

    ("E11", "Phase 3 - M6", "USB",
     "Đường truyền ảnh PC sang board bị nghẽn",
     "Luồng preview chạy một lúc rồi chậm dần tới đứng hẳn, kể cả ở 1 khung/giây.",
     "Không xác định được. Giả thuyết: rò rỉ bộ nhớ trong máy trạng thái đọc/ghi của USBX bản "
     "standalone.",
     "Không sửa. Mốc M7 bỏ hẳn máy tính khỏi hệ thống nên vấn đề không còn tồn tại trong sản phẩm.",
     "Cao", "Hết hiệu lực", "AOI_PLAN mục 14"),

    ("E12", "Phase 2 - camera", "Phần cứng",
     "Camera không dùng được giao tiếp CSI của board",
     "Board có sẵn MIPI-CSI-2 nhưng không cắm camera vào được.",
     "HY-6110 là webcam USB UVC, chỉ có ngõ ra USB.",
     "Tự làm đường USB Host + lớp UVC trên board. Đây là khối công việc lớn nhất của dự án chứ "
     "không phải một lỗi sửa được.",
     "Cao", "Ràng buộc", "AOI_PLAN mục 2"),

    ("E13", "Phase 2 - camera", "Ảnh",
     "Chế độ 4K của camera không mang thêm chi tiết",
     "Ảnh 4K nhìn không nét hơn ảnh 1080p phóng to.",
     "Phân tích 387 ảnh: thu 4K xuống 1920 rồi phóng ngược lại cho SSIM ~0,97, phần chênh chỉ là "
     "nhiễu nén. Nút thắt nằm ở ống kính và bộ nén của mạch camera.",
     "Chốt 1920x1080 làm mục tiêu, tiết kiệm băng thông USB và thời gian giải mã.",
     "Trung bình", "Đã xử lý", "AOI_PLAN mục 1"),

    ("E14", "Phase 2 - camera", "LCD",
     "Ảnh trên LCD sai màu hoàn toàn",
     "Màu hiển thị lệch hẳn so với ảnh gốc.",
     "Hằng số chỉ định dạng điểm ảnh của lớp BSP và lớp HAL trùng giá trị số nhưng khác ý nghĩa; "
     "truyền nhầm hằng số HAL vào hàm của BSP thì LTDC nạp sai định dạng mà không báo lỗi.",
     "Dùng đúng hằng số của BSP khi gọi BSP_LCD_ConfigLayer.",
     "Trung bình", "Đã xử lý", "PHASE4_PLAN"),

    ("E15", "Phase 2 - camera", "Ảnh",
     "Ảnh preview bị ám xanh lá",
     "Toàn bộ ảnh ngả xanh.",
     "Là màu của chính camera, xác nhận bằng cách so từng điểm ảnh với kết quả giải mã cùng khung "
     "trên máy tính.",
     "Thêm cân bằng trắng theo điểm sáng nhất, chỉ cho preview; đường đưa vào AI giữ màu gốc vì màu "
     "của gỉ là dấu hiệu Model 2 cần.",
     "Thấp", "Đã xử lý", "PHASE4_PLAN"),

    ("E16", "Phase 2/4 - camera", "USB",
     "Camera treo sau vài lần nạp lại firmware",
     "Mọi lệnh UVC bị STALL mã 0x92, gói isochronous về rỗng.",
     "Nạp firmware khi camera đang truyền làm reset MCU nhưng không reset camera, bridge của camera "
     "giữ trạng thái cũ và hỏng dần.",
     "Thêm lệnh 'q' trên console: dừng luồng và đưa camera về alt 0 trước khi nạp.",
     "Cao", "Đã xử lý", "PHASE4_FIRMWARE mục 7"),

    ("E17", "Phase 2/4 - camera", "USB",
     "Không khung hình nào hoàn chỉnh dù có hàng nghìn gói mỗi giây",
     "Log hiện frames=0 trong khi payloads khoảng 8000/giây, mọi gói tối đa 1024 byte.",
     "Endpoint camera khai báo wMaxPacketSize 0x0C00 tức 1024 byte x 2 giao dịch mỗi microframe. "
     "Phần USBX đã được vá nhưng phần HAL thì chưa.",
     "Vá HAL: giải mã số giao dịch từ bit 12:11 nạp vào HCCHAR.MC, chọn đúng PID DATA0/1/2.",
     "Cao", "Đã xử lý", "PHASE4_FIRMWARE mục 10"),

    ("E18", "Phase 2/4 - camera", "JPEG",
     "Bộ giải mã JPEG phần cứng treo cứng",
     "Bộ giải mã đứng với cờ EOCF=0/COF=1, màn hình đóng băng.",
     "Camera cắt cụt dữ liệu của khoảng 2/3 số khung (ghi EOI sớm) nên bộ giải mã hết dữ liệu giữa "
     "chừng.",
     "Nạp cả khung trong một khối DMA; đặt hạn chờ; quá hạn thì ép bộ giải mã về trạng thái sẵn "
     "sàng và dựng lại kênh DMA nếu kênh kẹt cờ lỗi; nếu đã giải mã trên 64 KB thì hiển thị phần "
     "ảnh hợp lệ. Lưu ý: gọi HAL_JPEG_DeInit/Init để phục hồi là SAI, làm hỏng vĩnh viễn handle DMA.",
     "Cao", "Đã xử lý", "PHASE4_FIRMWARE mục 4"),

    ("E19", "Phase 4 - camera", "Nguồn",
     "CN18 không có điện 5 V nên camera không kết nối",
     "HPRT báo đường tín hiệu mức SE0, không thấy thiết bị.",
     "Chân VBUS của CN18 do chip TCPP03 đóng mở; Phase 2 được cấp điện nhờ bộ USB-PD mà Phase 4 "
     "không có.",
     "Gọi trực tiếp trình điều khiển TCPP03: Init, LOWPOWER, SOURCE, NORMAL, VBUSOn.",
     "Cao", "Đã xử lý", "PHASE4_FIRMWARE mục 2"),

    ("E20", "Phase 4 - camera", "Nguồn",
     "Gọi BSP_USBPD_PWR_VBUSInit làm chương trình dừng",
     "Trông giống một lỗi HardFault.",
     "Hàm đó truyền cho HAL một cấu trúc có trường AdcDivider chưa khởi tạo, làm assert_param dừng "
     "chương trình; thực chất là lệnh __BKPT trong assert_failed.",
     "Không gọi hàm đó; chỉ đặt chip về chế độ NORMAL rồi bật VBUS.",
     "Trung bình", "Đã xử lý", "PHASE4_FIRMWARE mục 2"),

    ("E21", "Phase 2/4 - camera", "Bộ nhớ",
     "Rò rỉ bộ nhớ mỗi lần đổi chế độ camera",
     "Pool bộ nhớ của USBX hụt dần 2056 byte mỗi lần đổi độ phân giải.",
     "Lớp HCD cấp một bộ đệm căn chỉnh cho mỗi endpoint isochronous nhưng không bao giờ giải phóng.",
     "Giải phóng bộ đệm đó trong endpoint_destroy.",
     "Trung bình", "Đã xử lý", "PHASE4_FIRMWARE mục 10"),

    ("E22", "Phase 4 - camera", "Bộ nhớ",
     "Lỗi USBX 0x19 mỗi lần chụp ảnh",
     "Mỗi lần chuyển sang 1080p đều in 'memory error 0x19'.",
     "Giải phóng trùng thật: bộ lập lịch đánh dấu mọi transfer isochronous là PENDING_FREE, nhưng "
     "HCD chỉ thay bằng bộ đệm riêng khi bộ đệm ứng dụng lệch căn chỉnh. Buffer của lớp video vốn "
     "đã căn chỉnh nên HCD trả về pool chính bộ nhớ ứng dụng đang dùng.",
     "Chỉ giải phóng bộ đệm isochronous khi nó đúng là bộ đệm của HCD.",
     "Cao", "Đã xử lý", "PHASE4_FIRMWARE mục 10"),

    ("E23", "Phase 4 - camera", "Bộ nhớ",
     "Lỗi USBX 0x19 khi rút camera, sau đó host kẹt hẳn",
     "Sau khi camera bị gỡ giữa lúc truyền, board không hoàn tất giao dịch isochronous nào nữa "
     "(payloads=0) dù camera cắm lại vẫn enumerate; phải reset MCU.",
     "_ux_host_class_video_deactivate giải phóng bộ mô tả cấu hình mà nó chỉ mượn của thiết bị, và "
     "lớp gỡ thiết bị giải phóng lần nữa.",
     "Trả lại lượt mượn thay vì giải phóng. Cách tìm ra: ghi lại con trỏ bị từ chối cùng địa chỉ "
     "hàm gọi, tra ngược bằng addr2line.",
     "Cao", "Đã xử lý", "PHASE4_FIRMWARE mục 10"),

    ("E24", "Phase 4 - camera", "Phần cứng",
     "Camera treo mà firmware không tự cứu được",
     "Camera enumerate bình thường, trả lời mọi lệnh điều khiển, nhưng không gửi dữ liệu.",
     "Camera tự cấp nguồn từ adapter 12 V riêng, nên cắt VBUS của CN18 chỉ reset máy trạng thái USB "
     "chứ không reset firmware bên trong nó. Đã thử cắt tới 9,6 giây.",
     "Giới hạn 4 lần thử tự động rồi in hướng dẫn: rút CN18 và tắt nguồn 12 V khoảng 10 giây.",
     "Cao", "Giới hạn vật lý", "PHASE4_FIRMWARE mục 11"),

    ("E25", "Phase 4 - LCD", "Hiệu năng",
     "Preview giật khoảng 0,6 giây mỗi lần",
     "Hình đứng lại theo chu kỳ, nhiều hơn khi di chuyển mẫu nhanh.",
     "Preview dùng chung hạn chờ giải mã 300 ms với ảnh chụp 1080p; mỗi khung bị camera cắt cụt làm "
     "màn hình đứng 300 ms cộng thời gian phục hồi.",
     "Tách hai hạn chờ: preview 60 ms, ảnh chụp 300 ms. Đo lại: lần khựng dài nhất còn 111-117 ms.",
     "Trung bình", "Đã xử lý", "PHASE4_FIRMWARE mục 12"),

    ("E26", "Phase 4 - nhúng", "Clock",
     "Board im lặng hoàn toàn sau khi hợp nhất firmware",
     "Không một dòng log nào.",
     "HAL_TIM_PeriodElapsedCallback là hàm __weak rỗng nên uwTick đứng ở 0, lời gọi HAL_Delay() đầu "
     "tiên không bao giờ trả về.",
     "Tự viết callback đó trong hal_timebase_tim6.c.",
     "Cao", "Đã xử lý", "PHASE4_FIRMWARE mục 4"),

    ("E27", "Phase 4 - nhúng", "Clock",
     "Đồng hồ hệ thống nhanh gấp đôi",
     "Mọi hạn chờ tính bằng HAL_GetTick đều sai một nửa.",
     "Mẫu của CubeMX tính bộ chia từ PCLK1, trong khi STM32N6 cấp xung cho timer từ TIMG.",
     "Lấy tần số bằng HAL_RCCEx_GetTIMGFreq().",
     "Trung bình", "Đã xử lý", "PHASE4_FIRMWARE mục 4"),

    ("E28", "Phase 4 - nhúng", "RTOS",
     "Đồng hồ hệ thống chậm 10 lần",
     "Tick chạy 100 Hz thay vì 1 kHz.",
     "TICK_INT_PRIORITY để mức 15, trùng mức PendSV, mà ThreadX nằm chờ bên trong PendSV nên ngắt "
     "tick bị bỏ đói và cờ chờ bị gộp.",
     "Đặt mức ưu tiên tick về 0.",
     "Cao", "Đã xử lý", "PHASE4_FIRMWARE mục 4"),

    ("E29", "Phase 4 - nhúng", "Clock",
     "PHY của USB không có xung nhịp",
     "Board treo ngay trong HAL_HCD_Init, không log gì.",
     "PHY lấy xung từ HSE, còn cây clock của Phase 3 chạy hoàn toàn bằng HSI và không bật HSE.",
     "Bật HSE như bộ dao động thứ hai trong HAL_HCD_MspInit, không đụng tới các PLL đang dùng.",
     "Cao", "Đã xử lý", "PHASE4_FIRMWARE mục 2"),

    ("E30", "Phase 4 - nhúng", "Cache",
     "Camera enumerate thất bại vì cache",
     "Quá trình enumerate hỏng giữa chừng, lặp lại nhiều lần.",
     "Bộ điều khiển USB ghi thẳng vào vùng nhớ của USBX bằng DMA trong khi CPU bật D-cache.",
     "Khai báo vùng đó non-cacheable qua MPU.",
     "Cao", "Đã xử lý", "PHASE4_FIRMWARE mục 4"),

    ("E31", "Phase 4 - nhúng", "Hiệu năng",
     "Bộ thu nhỏ ảnh của preview chậm đi 4-6 lần",
     "Thời gian xử lý một khung tăng từ 15,6 ms lên 100 ms.",
     "Bản sửa đầu của E30 khai báo cả một bank SRAM là non-cacheable, trong khi bộ đệm của bộ thu "
     "nhỏ ảnh cũng nằm trong bank đó.",
     "Thu hẹp vùng non-cacheable đúng bằng pool và handle của USB, xác định bằng ký hiệu linker.",
     "Trung bình", "Đã xử lý", "PHASE4_FIRMWARE mục 4"),

    ("E32", "Phase 4 - nhúng", "Bộ nhớ",
     "Bộ đệm 640 KB làm tràn AXISRAM1 507 KB",
     "Liên kết thất bại.",
     "Bộ đệm ghép khung JPEG của Phase 2 vốn nằm trong SRAM nội, nhưng firmware AOI đã dùng gần hết "
     "SRAM cho model.",
     "Chuyển bộ đệm sang PSRAM. Đo lại tốc độ vẫn đạt 29 khung/giây như khi ở SRAM.",
     "Trung bình", "Đã xử lý", "PHASE4_PLAN"),

    ("E33", "Phase 4 - ảnh", "JPEG",
     "Giải mã ảnh 1080p luôn thất bại với mã -230",
     "Mọi lần chụp đều hỏng ở bước giải mã.",
     "Bộ đệm YCbCr được tính vừa khít theo định dạng 4:2:0, trong khi luồng 1080p là 4:2:2 và bộ "
     "giải mã còn ghi theo khối 32 KB.",
     "Cấp bộ đệm theo công thức (1920 x 1088 x 2) + 2 x 32768, tức 4,24 MB.",
     "Cao", "Đã xử lý", "PHASE4_PLAN"),

    ("E34", "Phase 4 - ứng dụng", "Logic",
     "Chụp lỗi phải chờ 30 giây mới báo",
     "Người dùng nhấn nút, màn hình không phản hồi rồi mới báo thất bại.",
     "Luồng AOI chỉ theo dõi bộ đếm chụp thành công, trong khi đường camera đã bỏ cuộc sau 0,65 s.",
     "Thêm bộ đếm số lần thử kết thúc và cờ kết quả lần cuối, luồng AOI chờ theo bộ đếm đó.",
     "Trung bình", "Đã xử lý", "PHASE4_PLAN"),

    ("E35", "Phase 4 - AI", "Hình học",
     "Box của pad lệch tại các đường nối tile",
     "Một pad ở x=640 được vẽ box rộng 22 px trong khi pad rộng 45 px.",
     "Pad nằm vắt qua mép trong của tile bị cắt đôi; khi ghép, box cụt đôi khi có điểm cao hơn box "
     "đầy đủ của tile bên cạnh.",
     "Hạ điểm những box chạm mép trong của tile. Vùng chồng 94 px rộng hơn một pad nên tile bên "
     "cạnh luôn thấy pad trọn vẹn.",
     "Trung bình", "Đã xử lý", "PHASE4_FIRMWARE mục 5.2"),

    ("E36", "Phase 4 - AI", "Hình học",
     "Box trong vùng chồng tile bị lệch lên khoảng 10 px",
     "Một số box cao hơn các box còn lại.",
     "Cả hai tile đều thấy pad, nhưng box lấy từ tile mà pad nằm sát biên kém chính xác hơn, và NMS "
     "chọn theo điểm tin cậy chứ không theo vị trí.",
     "Ưu tiên box từ tile mà pad nằm gần tâm hơn, bằng cách nhân điểm theo khoảng cách tới biên.",
     "Thấp", "Đã xử lý", "PHASE4_FIRMWARE mục 5.2"),

    ("E37", "Phase 4 - AI", "Hiển thị",
     "Mọi box lệch lên trên và sang trái vài pixel",
     "Sai lệch đều nhau ở mọi box.",
     "Phép đổi toạ độ từ ảnh sang màn hình cắt bỏ phần lẻ, mà 1 px màn hình bằng 2,2 px ảnh.",
     "Làm tròn cả hai góc thay vì cắt phần lẻ.",
     "Thấp", "Đã xử lý", "PHASE4_PLAN"),

    ("E38", "Phase 4 - AI", "Lượng tử hoá",
     "INT8 phá độ chính xác toạ độ của Model 1",
     "Tâm box sai trung bình 2,84 px so với 0,77 px của bản float; bề rộng sai 4,37 px so với 1,36 px.",
     "YOLOv8 tính mỗi cạnh box bằng kỳ vọng của một softmax 16 mức (DFL); int8 làm phẳng phân bố "
     "này nên kỳ vọng trôi. Bước kiểm định cũ không phát hiện vì chỉ hỏi 'có tìm thấy pad không'.",
     "Giữ riêng phần giải mã DFL ở float, mọi lớp tích chập vẫn int8 trên NPU. Kết quả 0,78 px, "
     "bằng bản float; trên board sai số giảm từ 2,96 px xuống 0,91 px, chậm thêm 34 ms.",
     "Cao", "Đã xử lý", "AOI_PLAN mục 7"),

    ("E39", "Phase 4 - AI", "Hình học",
     "Đánh số pad lệch 3 vị trí",
     "Cùng con chip, chụp cách nhau vài giây, một lần đúng và một lần gán pad thứ 4 thành pad 1.",
     "Mốc neo dựa vào bước quét dây bond, mà dây của pad 1-3 ở FOV 1 bị bẻ ngang ngay dưới pad nên "
     "lúc thấy lúc không.",
     "Neo theo dấu in trên die: tâm pad 1 cách dấu 'L' đúng 0,797 pitch, dấu '+' cách tâm pad 53 "
     "đúng 0,807 pitch, đo trên 387 ảnh. Quét dây thành phương án dự phòng.",
     "Cao", "Đã xử lý", "AOI_PLAN mục 15"),

    ("E40", "Phase 4 - AI", "Tiền xử lý",
     "Model 2 thu nhỏ ảnh khác với lúc huấn luyện",
     "Cùng một pad, P(NG) chênh nhau tới 0,46 giữa hai cách thu nhỏ.",
     "Firmware lấy điểm gần nhất, lúc huấn luyện dùng nội suy tuyến tính; với ảnh cắt 69x179 thì "
     "cách cũ vứt bỏ phần lớn điểm ảnh.",
     "Đổi sang nội suy tuyến tính trong aoi_m2_preprocess. Model 2 chậm thêm 56 ms cho 21 pad.",
     "Cao", "Đã xử lý", "AOI_PLAN mục 8"),

    ("E41", "Phase 4 - AI", "Chất lượng model",
     "Model 2 báo NG cho pad sạch",
     "Trên chip mẫu sạch, 5-6 trong 21 pad bị gán NG; điểm số phần lớn nằm trong khoảng 0,2-0,5 "
     "quanh ngưỡng 0,5.",
     "Chất lượng nhãn huấn luyện: 2567 nhãn GOOD gán tự động cộng 580 nhãn bị lật tự động, so với "
     "749 nhãn gán tay. Hai nguyên nhân phía firmware (E38, E40) đã loại trừ.",
     "Chưa xử lý. Cần gán nhãn lại, huấn luyện lại, dò lại ngưỡng, và dựng tập kiểm tra chụp từ "
     "chính board bằng board_pad_crops.py.",
     "Cao", "Chưa xử lý", "AOI_PLAN mục 8"),

    ("E42", "Phase 4 - vận hành", "Thiết bị",
     "Board mất nguồn nhiều lần trong lúc làm việc",
     "Log dừng hẳn, trông giống firmware bị treo.",
     "Tiếp xúc nguồn chập chờn. Ảnh firmware nằm trong SRAM nên mất theo.",
     "Phân biệt bằng điện áp đích do STM32_Programmer_CLI in ra: 0,00 V là mất điện chứ không phải "
     "phần mềm chết. Hướng xử lý triệt để là khởi động XIP từ NOR, chưa làm.",
     "Trung bình", "Còn tồn đọng", "PHASE4_FIRMWARE mục 9"),

    ("E43", "Phase 4 - vận hành", "Chẩn đoán",
     "Cổng COM ảo trả lại log cũ trong bộ đệm",
     "Khi mở cổng, hàng chục dòng log của lần chạy trước đổ ra cùng lúc, từng làm kết luận sai rằng "
     "camera không kết nối.",
     "Bộ đệm của cổng COM ảo trên ST-LINK.",
     "Đóng dấu thời gian từ phía máy tính cho từng dòng, bỏ qua mọi dòng trong 100 ms đầu sau khi "
     "mở cổng.",
     "Trung bình", "Đã xử lý", "PHASE4_FIRMWARE mục 8"),

    ("E44", "Phase 4 - vận hành", "Giao diện",
     "Mở cổng COM làm board tự chụp ảnh",
     "Hai lần chụp ngoài ý muốn chỉ vì mở cổng để đọc log.",
     "Firmware nhận mọi ký tự khác 'q' là lệnh chụp, mà thao tác mở cổng sinh ra một ký tự rác.",
     "Chỉ nhận đúng các phím có nghĩa: c, q, v, 0, 1, 2; mọi ký tự khác bị bỏ qua.",
     "Thấp", "Đã xử lý", "PHASE4_FIRMWARE mục 7"),

    ("E45", "Phase 4 - vận hành", "Thiết bị",
     "Ghi trọng số vào NOR sai một bit",
     "Bước kiểm tra báo lệch một byte tại địa chỉ 0x70633C72.",
     "Lỗi ghi flash ngoài, không lặp lại.",
     "Ghi lại lần hai thì khớp toàn bộ. Quy tắc: luôn dùng tuỳ chọn kiểm tra khi ghi NOR, và tắt "
     "nguồn board hoàn toàn 15 giây sau mỗi lần ghi, nếu không NPU lỗi bus ở lần suy luận kế tiếp.",
     "Trung bình", "Đã xử lý", "PHASE4_FIRMWARE mục 6"),
]

SEVERITY_ORDER = {"Cao": 0, "Trung bình": 1, "Thấp": 2}


def summary_content() -> list:
    done = sum(1 for e in E if e[8] == "Đã xử lý")
    by_phase: dict[str, list] = {}
    for e in E:
        by_phase.setdefault(e[1], []).append(e)

    c: list = [
        ("title", "AOI bond-pad – Tóm tắt lỗi toàn dự án"),
        ("meta", REV),
        ("p", "Bảng tra nhanh mọi lỗi đã gặp, từ khâu dữ liệu tới lúc trạm chạy độc lập trên board. "
              "Mỗi lỗi có một mã cố định; bản chi tiết "
              "(BaoCao_Loi_ChiTiet.docx) dùng đúng mã đó và nêu đầy đủ hiện tượng, nguyên nhân, cách "
              "khắc phục.", "ink2"),
        ("h1", 1, "Thống kê"),
        ("table", ["Chỉ số", "Giá trị"], [
            ["Tổng số lỗi ghi nhận", str(len(E))],
            ["Đã xử lý", str(done)],
            ["Chưa xử lý / còn tồn đọng", str(sum(1 for e in E if e[8] in ("Chưa xử lý", "Còn tồn đọng")))],
            ["Hết hiệu lực do đổi kiến trúc", str(sum(1 for e in E if e[8] == "Hết hiệu lực"))],
            ["Ràng buộc / giới hạn vật lý, không sửa được", str(sum(1 for e in E if e[8] in ("Ràng buộc", "Giới hạn vật lý", "Đã hiểu rõ")))],
            ["Mức độ Cao", str(sum(1 for e in E if e[7] == "Cao"))],
            ["Lỗi nằm trong thư viện của nhà cung cấp", "4  (E17, E21, E22, E23)"],
        ]),
        ("p", "Điểm chung đáng lưu ý: phần lớn lỗi mức Cao đều không báo lỗi. Chúng biểu hiện thành "
              "board im lặng, camera enumerate bình thường nhưng không có dữ liệu, hoặc kết quả "
              "trông hợp lý mà sai. Vì vậy cách hiệu quả nhất là đo chứ không đoán: đọc thanh ghi "
              "qua SWD, đọc thẳng bộ nhớ màn hình, in thêm số liệu vào log.", "ink2"),
    ]
    n = 2
    for phase, items in by_phase.items():
        c.append(("h1", n, f"{phase}  ({len(items)} lỗi)"))
        rows = [[e[0], e[3], e[7], e[8]] for e in sorted(items, key=lambda x: SEVERITY_ORDER[x[7]])]
        c.append(("table", ["Mã", "Lỗi", "Mức độ", "Trạng thái"], rows))
        n += 1
    c.append(("h1", n, "Việc còn phải làm"))
    c.append(("table", ["Mã", "Vấn đề", "Hướng xử lý"], [
        [e[0], e[3], e[6].split(". ")[-1] if e[8] in ("Chưa xử lý", "Còn tồn đọng") else e[6]]
        for e in E if e[8] in ("Chưa xử lý", "Còn tồn đọng", "Giới hạn vật lý")
    ]))
    return c


def detail_content() -> list:
    by_phase: dict[str, list] = {}
    for e in E:
        by_phase.setdefault(e[1], []).append(e)

    c: list = [
        ("title", "AOI bond-pad – Chi tiết lỗi toàn dự án"),
        ("meta", REV),
        ("p", "Từng lỗi một, theo thứ tự xuất hiện trong dự án. Mã lỗi khớp với bản tóm tắt "
              "(BaoCao_Loi_TomTat.docx). Cột tham chiếu chỉ tới tài liệu có mô tả kỹ hơn: AOI_PLAN "
              "là báo cáo tổng (AOI_Plan_updated.docx), PHASE4_FIRMWARE và PHASE4_PLAN nằm trong "
              "Phase4_OnBoardCam_AOI.", "ink2"),
    ]
    n = 1
    for phase, items in by_phase.items():
        c.append(("h1", n, phase))
        for e in items:
            c.append(("h2", f"{e[0]} – {e[3]}"))
            c.append(("lead", "Hiện tượng", e[4]))
            c.append(("lead", "Nguyên nhân", e[5]))
            c.append(("lead", "Cách khắc phục", e[6]))
            c.append(("lead", "Mức độ / trạng thái", f"{e[7]} / {e[8]}   – nhóm: {e[2]}, tham chiếu: {e[9]}"))
        n += 1
    return c


def emit_md(content: list, name: str) -> Path:
    lines: list[str] = []
    for b in content:
        k = b[0]
        if k == "title":
            lines += [f"# {b[1]}", ""]
        elif k == "meta":
            lines += [f"*{b[1]}*", ""]
        elif k == "h1":
            lines += [f"## {b[1]}. {b[2]}", ""]
        elif k == "h2":
            lines += [f"### {b[1]}", ""]
        elif k == "p":
            lines += [b[1], ""]
        elif k == "lead":
            lines += [f"**{b[1]}.** {b[2]}", ""]
        elif k == "table":
            hdr, rows = b[1], b[2]
            lines += ["| " + " | ".join(hdr) + " |",
                      "| " + " | ".join("---" for _ in hdr) + " |"]
            lines += ["| " + " | ".join(str(x).replace("\n", " ") for x in r) + " |" for r in rows] + [""]
    out = HERE / name
    out.write_text("\n".join(lines), encoding="utf-8")
    return out


def save_guarded(doc, name: str) -> Path:
    """Never overwrite a .docx the user edits in Word - see docs/README.md."""
    out = HERE / name
    if out.exists():
        gen = HERE / "generated"
        gen.mkdir(exist_ok=True)
        out = gen / f"{datetime.date.today():%Y%m%d}_{name}"
        print(f"  ! {name} exists and is the master (hand-edited in Word) - not touched.")
        print(f"    fresh render written to {out.relative_to(HERE)} instead.")
    doc.save(out)
    return out


def emit_docx(content: list, name: str) -> Path:
    from docx import Document
    from docx.enum.table import WD_TABLE_ALIGNMENT
    from docx.enum.text import WD_ALIGN_PARAGRAPH
    from docx.shared import Pt, RGBColor

    accent = RGBColor(0x0A, 0x5B, 0x66)
    ink2 = RGBColor(0x46, 0x52, 0x5D)
    doc = Document()
    st = doc.styles["Normal"]
    st.font.name = "Calibri"
    st.font.size = Pt(10.5)
    for sname, size in (("Heading 1", 15), ("Heading 2", 11.5), ("Title", 26)):
        s = doc.styles[sname]
        s.font.name = "Calibri"
        s.font.size = Pt(size)
        s.font.color.rgb = accent if sname != "Title" else RGBColor(0x13, 0x17, 0x1C)

    for block in content:
        k = block[0]
        if k == "title":
            doc.add_paragraph(block[1], style="Title").alignment = WD_ALIGN_PARAGRAPH.LEFT
        elif k == "meta":
            par = doc.add_paragraph()
            r = par.add_run(block[1])
            r.italic = True
            r.font.size = Pt(9)
            r.font.color.rgb = ink2
        elif k == "h1":
            doc.add_heading(f"{block[1]}.  {block[2]}", level=1)
        elif k == "h2":
            doc.add_heading(block[1], level=2)
        elif k == "p":
            par = doc.add_paragraph()
            r = par.add_run(block[1])
            if len(block) > 2:
                r.font.size = Pt(9)
                r.font.color.rgb = ink2
        elif k == "lead":
            par = doc.add_paragraph()
            par.add_run(block[1] + ":  ").bold = True
            par.add_run(block[2]).font.color.rgb = ink2
            par.paragraph_format.space_after = Pt(3)
        elif k == "table":
            headers, rows = block[1], block[2]
            tb = doc.add_table(rows=1, cols=len(headers))
            tb.style = "Light Grid Accent 1"
            tb.alignment = WD_TABLE_ALIGNMENT.LEFT
            for i, h in enumerate(headers):
                cell = tb.rows[0].cells[i]
                cell.text = h
                for r in cell.paragraphs[0].runs:
                    r.bold = True
            for row in rows:
                cells = tb.add_row().cells
                for i, val in enumerate(row):
                    cells[i].text = str(val)
                    for par2 in cells[i].paragraphs:
                        for r in par2.runs:
                            r.font.size = Pt(9)
            doc.add_paragraph().paragraph_format.space_after = Pt(2)

    return save_guarded(doc, name)


if __name__ == "__main__":
    print("wrote", emit_docx(summary_content(), "BaoCao_Loi_TomTat.docx"))
    print("wrote", emit_md(summary_content(), "BaoCao_Loi_TomTat.md"))
    print("wrote", emit_docx(detail_content(), "BaoCao_Loi_ChiTiet.docx"))
    print("wrote", emit_md(detail_content(), "BaoCao_Loi_ChiTiet.md"))
