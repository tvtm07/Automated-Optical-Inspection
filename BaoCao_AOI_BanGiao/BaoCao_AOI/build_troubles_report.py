"""Build docs/BaoCao_KhoKhan_VaCachKhacPhuc.docx + .md from one content model.

    python docs/build_troubles_report.py      (base env: python-docx 1.2.0)

Mọi khó khăn gặp phải trong dự án AOI bond-pad, từ khâu dữ liệu tới lúc trạm
chạy độc lập trên board, kèm cách khắc phục. Nguồn: AOI_Plan_updated.docx (mục
7, 8, 14, 15), Phase4_OnBoardCam_AOI/PHASE4_PLAN.md và docs/PHASE4_FIRMWARE.md,
lịch sử commit của ba repo.
"""
from __future__ import annotations

import html as _html
from pathlib import Path

HERE = Path(__file__).resolve().parent
REV = ("STM32N6570-DK – AOI kiểm tra bond-pad – báo cáo khó khăn và cách khắc phục – "
       "ngày 2026-09-21 – tổng hợp từ Phase 2, Phase 3 và Phase 4")

CONTENT: list = [
    ("title", "AOI bond-pad – Khó khăn và cách khắc phục"),
    ("meta", REV),
    ("p", "Báo cáo này liệt kê những khó khăn thực sự đã gặp trong dự án, theo thứ tự xuất hiện, "
          "kèm hiện tượng quan sát được, nguyên nhân tìm ra và cách xử lý. Mục đích là để người "
          "tiếp nhận không mất thời gian gặp lại cùng một vấn đề, và để thấy chỗ nào còn rủi ro. "
          "Tài liệu đi kèm: AOI_Plan_updated.docx (báo cáo tổng), "
          "Phase4_OnBoardCam_AOI/docs/PHASE4_FIRMWARE.md (tài liệu firmware).", "ink2"),

    ("h1", 1, "Tổng quan"),
    ("table", ["Nhóm khó khăn", "Số vấn đề đáng kể", "Ảnh hưởng nặng nhất"], [
        ["Dữ liệu và huấn luyện", "5", "Model 2 sụp đổ ở lần huấn luyện đầu; nhãn tự động vẫn còn ảnh hưởng tới hôm nay"],
        ["Đưa model lên board (M6)", "6", "Tràn SRAM 584 KB; tràn stack làm NPU lỗi bus"],
        ["Chọn đường kết nối camera", "4", "Camera không có ngõ CSI – phải tự làm USB Host, là khối việc lớn nhất dự án"],
        ["Camera USB trên board", "9", "Camera treo phải rút nguồn tay; không có khung hình nào hoàn chỉnh"],
        ["Hệ thống nhúng (clock, cache, bộ nhớ)", "6", "Board im lặng hoàn toàn, không một dòng log"],
        ["Độ chính xác của AI", "4", "Box lệch tới 13 px; Model 2 báo NG cho pad sạch"],
        ["Quy trình và thiết bị", "6", "Board mất nguồn nhiều lần; log cũ trong bộ đệm gây chẩn đoán sai"],
    ]),
    ("p", "Một đặc điểm chung: phần lớn các lỗi nặng đều KHÔNG báo lỗi. Chúng biểu hiện thành "
          "board im lặng, camera enumerate bình thường nhưng không có dữ liệu, hoặc kết quả trông "
          "hợp lý nhưng sai. Vì vậy cách làm hiệu quả nhất trong dự án này là đo, không đoán: đọc "
          "thanh ghi qua SWD, đọc thẳng bộ nhớ màn hình, in thêm số liệu vào log.", "ink2"),

    ("h1", 2, "Dữ liệu và huấn luyện"),
    ("lead", "Ảnh chụp tay, mỗi khung một kiểu",
     "Không có bàn máy, nên hàng pad nằm lệch, nghiêng tới 5 độ, có khi chạy ra ngoài mép ảnh; "
     "màu sắc đổi theo buổi chụp (tím, xanh, đỏ). Khắc phục: không dùng ROI cố định để tìm pad mà "
     "để AI tìm, rồi khớp một lưới đều khoảng cách (RANSAC) lên các phát hiện; màu bị loại khỏi "
     "bài toán định vị bằng cách cho Model 1 chạy trên ảnh xám."),
    ("lead", "Không thể phân biệt pad thật và pad giả bằng hình dáng",
     "Pad có dây bond và pad giả trông giống hệt nhau. Khắc phục: định nghĩa lại bài toán – 21 "
     "pad cần kiểm tra là 21 pad ĐẦU TIÊN tính từ số in trên die, tức là vấn đề vị trí chứ không "
     "phải vấn đề thị giác. Model 1 tìm mọi pad, bước hình học giữ đúng 21 ô từ mốc neo."),
    ("lead", "Quy tắc “đếm từ trái” để tìm pad số 1 sai trên phần lớn ảnh",
     "Ảnh strip thường chứa 1–3 pad giả nằm bên trái pad 1, và nếu pad 1 bị thiếu thì mọi số "
     "thứ tự lệch theo. Khắc phục: neo theo dấu “+” in trên die bằng so khớp mẫu (NCC), "
     "tức neo từ phía pad 21, độc lập với pad 1. Sau này Phase 4 mở rộng thành neo hai phía cho cả "
     "hai vùng FOV."),
    ("lead", "Model 2 sụp đổ ngay lần huấn luyện đầu",
     "Model dự đoán NG cho mọi ảnh. Nguyên nhân: nhiều ảnh được gán NG bằng tay lại là pad trông "
     "sạch, giống hệt ảnh GOOD, nên model không học được ranh giới nào. Khắc phục (Plan A): chấm "
     "lại các ảnh NG bằng một điểm số bất biến với ám màu – chuyển 580 ảnh rõ ràng sạch sang "
     "GOOD, tách 846 ảnh mập mờ ra khỏi tập huấn luyện, giữ 2983 ảnh NG. Sau đó model đạt AUC 0,94 "
     "trên tập test."),
    ("lead", "Lượng tử hoá INT8 làm lớp Sigmoid cuối của Model 1 sụp về 0",
     "Sau khi nén, độ tin cậy của MỌI ô đều đúng bằng 0,0 trong khi toạ độ box vẫn bình thường. "
     "Khắc phục: loại ba node cuối (Sigmoid và hai Concat cạnh nó) khỏi việc lượng tử hoá, giữ "
     "chúng ở float; phần thân mạng – nơi chiếm gần hết khối lượng tính toán – vẫn chạy "
     "int8 trên NPU."),

    ("h1", 3, "Đưa model lên board (mốc M6)"),
    ("lead", "Cổng USB device enumerate được nhưng không hoạt động",
     "Windows nhìn thấy cổng COM, nhưng board không hề truyền gì. Nguyên nhân: đoạn khởi tạo USB "
     "chép từ một dự án mẫu thiếu lời gọi HAL_PCD_Start(). Khắc phục: gọi đúng hàm đó."),
    ("lead", "Lớp CDC không bao giờ được kích hoạt, dù enumerate thành công",
     "Thiếu định nghĩa UX_DEVICE_BIDIRECTIONAL_ENDPOINT_SUPPORT trong ux_user.h. CDC-ACM dùng "
     "chung số endpoint 1 cho cả chiều vào và ra; không có định nghĩa này thì USBX gộp hai chiều "
     "vào một ô theo dõi, tạo endpoint thứ hai thất bại âm thầm. Nhìn từ phía máy tính thì thiết "
     "bị vẫn giống hệt một thiết bị chạy tốt."),
    ("lead", "Tràn stack làm NPU lỗi bus",
     "Triệu chứng là NPU báo BUSIF0/1 ERR ở lần suy luận kế tiếp, không phải một cú sập rõ ràng. "
     "Nguyên nhân: các mảng box và bộ đệm hình học khai báo cục bộ trong main(), cộng với chuỗi "
     "gọi sâu vài KB của aoi_fit_lattice, vượt stack 16 KB. Khắc phục: chuyển các bộ đệm đó thành "
     "static và nâng stack lên 24 KB."),
    ("lead", "Trọng số Model 2 làm tràn SRAM nội 584 KB",
     "ST Edge AI mặc định sinh trọng số ở chế độ relative_mode, và khối ~700 KB đó biên dịch thẳng "
     "vào .rodata tức SRAM nội (chỉ ~1 MB). Kèm theo là lỗi thiếu ec_copy_blob/ec_reloc do quên "
     "biên dịch ecloader.c – dễ bỏ sót vì Model 1 không cần. Khắc phục: sinh lại với một "
     ".mpool thứ hai trỏ vào NOR ở chế độ absolute_mode, địa chỉ 0x70700000, giống cách Model 1 "
     "đang làm."),
    ("lead", "Build headless của CubeIDE ghi vào thư mục Debug của chính project",
     "Không phụ thuộc workspace truyền vào. Vừa tiện (một lệnh build sạch có thể chữa trạng thái "
     "build hỏng mà không cần mở IDE), vừa là bẫy khi hai phiên cùng build một project."),
    ("lead", "Đường truyền ảnh PC → board bị nghẽn, không tìm ra nguyên nhân",
     "Luồng preview chạy được một lúc rồi chậm dần tới đứng hẳn, kể cả khi hạ xuống 1 khung/giây, "
     "nên không phải giới hạn băng thông. Giả thuyết là rò rỉ bộ nhớ trong máy trạng thái đọc/ghi "
     "của USBX bản standalone. Kết cục: KHÔNG sửa được, nhưng mốc M7 bỏ hẳn máy tính khỏi hệ "
     "thống nên vấn đề tự hết. Đây là lần duy nhất trong dự án một lỗi được xử lý bằng cách loại "
     "bỏ thành phần chứa nó."),

    ("h1", 4, "Chọn đường kết nối camera và độ phân giải"),
    ("lead", "Camera chỉ có ngõ ra USB, không dùng được giao tiếp CSI của board",
     "Board STM32N6570-DK có sẵn MIPI-CSI-2, nhưng HY-6110 là webcam USB UVC nên không cắm vào đó "
     "được. Hệ quả là bắt buộc phải tự làm đường USB Host + lớp UVC trên board, tức toàn bộ khối "
     "công việc của Phase 2 và Phase 4 – đây là ràng buộc lớn nhất của dự án về mặt khối "
     "lượng, không phải một lỗi có thể sửa."),
    ("lead", "Chế độ 4K của camera không mang thêm chi tiết nào",
     "Ban đầu dự án nhắm 3840x2160 để nhìn rõ pad. Phân tích 387 ảnh chụp thật: thu ảnh 4K xuống "
     "1920 rồi phóng ngược lại cho ra ảnh gần như không khác bản gốc (SSIM ~0,97), phần chênh lệch "
     "chỉ là nhiễu nén JPEG. Kết luận: ảnh 4K là nội suy, không thêm thông tin quang học. Khắc "
     "phục: chốt 1920x1080 làm mục tiêu, tiết kiệm băng thông USB và thời gian giải mã. Ghi chú "
     "sau đó: cảm biến thật sự là loại 4K, nút thắt nằm ở ống kính và bộ nén của mạch camera – "
     "kết luận thực tế không đổi, chỉ lý do là khác."),
    ("lead", "Ảnh trên LCD sai màu hoàn toàn",
     "Nguyên nhân: hằng số chỉ định dạng điểm ảnh của lớp BSP và của lớp HAL trùng giá trị số "
     "nhưng khác ý nghĩa. Truyền nhầm hằng số của HAL vào hàm cấu hình của BSP thì LTDC được nạp "
     "sai định dạng mà không báo lỗi gì. Khắc phục: dùng đúng hằng số của BSP."),
    ("lead", "Ảnh preview bị ám xanh lá",
     "Đã kiểm chứng đây là màu của chính camera, bằng cách so từng điểm ảnh với kết quả giải mã "
     "cùng khung hình trên máy tính. Khắc phục: thêm cân bằng trắng theo điểm sáng nhất, chỉ áp "
     "dụng cho preview; đường đưa vào AI giữ nguyên màu gốc vì màu của gỉ đồng là dấu hiệu thật "
     "mà Model 2 cần."),

    ("h1", 5, "Camera USB trên board"),
    ("lead", "Camera treo sau vài lần nạp lại firmware",
     "Sau 2–3 lần nạp khi camera đang truyền, mọi lệnh UVC bị STALL với mã 0x92 và các gói "
     "isochronous về rỗng. Khắc phục: thêm lệnh “q” trên console – dừng luồng và "
     "đưa camera về alt 0 trước khi nạp. Có lệnh này thì camera sống sót qua hầu hết các lần nạp."),
    ("lead", "Không khung hình nào hoàn chỉnh, dù có hàng nghìn gói mỗi giây",
     "Log hiện frames=0 trong khi payloads ~8000/giây. Nguyên nhân: endpoint của camera khai báo "
     "wMaxPacketSize 0x0C00, tức 1024 byte x 2 giao dịch mỗi microframe. Phần USBX đã được vá "
     "nhưng phần HAL thì chưa, nên mọi gói về tối đa 1024 byte. Khắc phục: vá HAL – giải mã "
     "số giao dịch từ bit 12:11 để nạp vào HCCHAR.MC, và chọn đúng PID DATA0/1/2."),
    ("lead", "Bộ giải mã JPEG phần cứng treo cứng",
     "Camera cắt cụt dữ liệu của khoảng 2/3 số khung (ghi EOI sớm), bộ giải mã hết dữ liệu giữa "
     "chừng và đứng với cờ EOCF=0/COF=1. Khắc phục: nạp cả khung trong một khối DMA, đặt hạn chờ, "
     "khi quá hạn thì ép bộ giải mã về trạng thái sẵn sàng (xoá START, Abort, xả FIFO, dựng lại "
     "kênh DMA nếu kênh đã kẹt cờ lỗi), và nếu đã giải mã được trên 64 KB thì vẫn hiển thị phần "
     "ảnh hợp lệ. Lưu ý ngược đời: gọi HAL_JPEG_DeInit/Init để phục hồi là SAI, nó làm hỏng vĩnh "
     "viễn các handle DMA."),
    ("lead", "CN18 không có điện 5 V nên camera không kết nối",
     "HPRT báo đường tín hiệu ở mức SE0, không có thiết bị. Nguyên nhân: chân VBUS của CN18 do "
     "chip bảo vệ TCPP03 đóng/mở, Phase 2 được cấp điện nhờ bộ USB-PD mà Phase 4 không có. Khắc "
     "phục: gọi trực tiếp trình điều khiển TCPP03 theo trình tự Init → LOWPOWER → SOURCE "
     "→ NORMAL → VBUSOn. Bẫy kèm theo: KHÔNG được gọi BSP_USBPD_PWR_VBUSInit(), vì hàm "
     "đó truyền một cấu trúc có trường AdcDivider chưa khởi tạo và làm chương trình dừng ở "
     "assert – nhìn giống hệt một lỗi HardFault."),
    ("lead", "Rò rỉ bộ nhớ mỗi lần đổi chế độ camera",
     "Lớp HCD cấp một bộ đệm căn chỉnh cho mỗi endpoint isochronous nhưng không bao giờ giải "
     "phóng: mất 2056 byte mỗi lần đổi độ phân giải. Khắc phục: giải phóng nó trong "
     "endpoint_destroy."),
    ("lead", "Lỗi USBX 0x19 mỗi lần chụp ảnh",
     "Mỗi lần chuyển sang 1080p đều in ra “memory error 0x19”. Đây là giải phóng trùng "
     "thật, không phải nhiễu log: bộ lập lịch đánh dấu mọi transfer isochronous là "
     "PENDING_FREE, nhưng HCD chỉ thay bằng bộ đệm riêng khi bộ đệm ứng dụng lệch căn chỉnh. "
     "Buffer của lớp video vốn đã căn chỉnh, nên khi dừng luồng, HCD trả về pool chính bộ nhớ mà "
     "ứng dụng đang dùng. Khắc phục: chỉ giải phóng bộ đệm isochronous khi nó đúng là bộ đệm của "
     "HCD."),
    ("lead", "Lỗi USBX 0x19 mỗi lần rút camera, và sau đó host kẹt hẳn",
     "Sau khi camera bị gỡ giữa lúc đang truyền, board không hoàn tất một giao dịch isochronous "
     "nào nữa (payloads=0) dù camera cắm lại vẫn enumerate; phải reset MCU mới chạy tiếp. Cách tìm "
     "ra: thêm đoạn ghi lại con trỏ bị từ chối, địa chỉ hàm gọi và loại kiểm tra thất bại, rồi tra "
     "ngược bằng addr2line. Kết quả chỉ thẳng vào _ux_host_class_video_deactivate: nó giải phóng "
     "bộ mô tả cấu hình mà nó chỉ MƯỢN của thiết bị (thiết bị đếm số lượt mượn), và lớp gỡ thiết "
     "bị giải phóng lần nữa. Khắc phục: trả lại lượt mượn thay vì giải phóng. Sau khi sửa, rút "
     "và cắm lại camera thì luồng chạy lại ngay, không cần reset."),
    ("lead", "Camera treo mà firmware không tự cứu được",
     "Đã thử cắt nguồn VBUS của CN18 rồi cấp lại, với thời gian tăng dần 1,2 / 2,4 / 4,8 / 9,6 "
     "giây. Cơ chế chạy đúng (công tắc TCPP03 mở, camera enumerate lại) nhưng không cứu được, vì "
     "camera tự cấp nguồn từ adapter 12 V riêng: mất VBUS chỉ reset máy trạng thái USB chứ không "
     "reset firmware bên trong nó. Khắc phục: giới hạn 4 lần thử rồi in đúng hướng dẫn cho người "
     "vận hành – rút CN18 và tắt nguồn 12 V khoảng 10 giây. Đây là giới hạn vật lý, chấp nhận."),
    ("lead", "Preview giật khoảng 0,6 giây mỗi lần",
     "Xảy ra nhiều hơn khi di chuyển mẫu nhanh. Nguyên nhân: preview dùng chung hạn chờ giải mã "
     "300 ms với ảnh chụp 1080p, nên mỗi khung bị camera cắt cụt làm màn hình đứng 300 ms cộng "
     "thời gian phục hồi; khung càng lớn thì càng hay bị cắt. Khắc phục: tách hai hạn chờ – "
     "preview 60 ms (một khung 720p bình thường chỉ mất 7 ms), ảnh chụp giữ 300 ms. Đo lại trên "
     "board: lần khựng dài nhất còn 111–117 ms."),

    ("h1", 6, "Hệ thống nhúng: clock, cache, bộ nhớ"),
    ("lead", "Board im lặng hoàn toàn sau khi hợp nhất firmware",
     "Không một dòng log. Nguyên nhân: HAL_TIM_PeriodElapsedCallback là hàm __weak rỗng, nên dù "
     "TIM6 chạy và ngắt được phục vụ thì bộ đếm uwTick vẫn đứng ở 0, và lời gọi HAL_Delay() đầu "
     "tiên không bao giờ trả về. Khắc phục: tự viết callback đó."),
    ("lead", "Đồng hồ hệ thống chạy sai nhịp hai lần liên tiếp",
     "Lần đầu nhanh gấp đôi: mẫu của CubeMX tính bộ chia từ PCLK1, trong khi STM32N6 cấp xung cho "
     "timer từ TIMG. Lần sau chậm 10 lần: TICK_INT_PRIORITY để ở mức 15, trùng mức của PendSV, mà "
     "ThreadX lại nằm chờ bên trong PendSV nên ngắt tick bị bỏ đói. Khắc phục: lấy tần số bằng "
     "HAL_RCCEx_GetTIMGFreq() và đặt mức ưu tiên tick về 0."),
    ("lead", "PHY của USB không có xung nhịp",
     "Board treo ngay trong HAL_HCD_Init. Nguyên nhân: PHY lấy xung từ HSE, còn cây clock của "
     "Phase 3 chạy hoàn toàn bằng HSI và không bao giờ bật HSE. Khắc phục: bật HSE như một bộ dao "
     "động thứ hai, không đụng tới các PLL đang dùng."),
    ("lead", "Camera enumerate thất bại vì bộ nhớ đệm và cache",
     "Bộ điều khiển USB ghi thẳng vào vùng nhớ của USBX bằng DMA, trong khi CPU bật D-cache. Khắc "
     "phục: khai báo vùng đó là non-cacheable qua MPU. Bẫy kèm theo: bản đầu khai báo cả một bank "
     "SRAM làm non-cacheable khiến bộ thu nhỏ ảnh của preview chậm đi 4–6 lần; phải thu hẹp "
     "vùng đúng bằng pool và handle, xác định bằng ký hiệu của linker."),
    ("lead", "Bộ đệm 640 KB làm tràn AXISRAM1 507 KB",
     "Bộ đệm ghép khung JPEG của Phase 2 vốn nằm trong SRAM nội, nhưng firmware AOI đã dùng gần "
     "hết SRAM cho model. Khắc phục: chuyển sang PSRAM. Có ghi chú lại rằng con số 29 khung/giây "
     "của Phase 2 đo khi bộ đệm còn nằm trong SRAM – may mắn là đo lại trên PSRAM vẫn đạt "
     "29 khung/giây."),
    ("lead", "Giải mã ảnh 1080p luôn thất bại với mã −230",
     "Nguyên nhân: bộ đệm YCbCr được tính “vừa khít” theo định dạng 4:2:0, trong khi "
     "luồng 1080p của camera là 4:2:2 và bộ giải mã còn ghi theo khối 32 KB. Khắc phục: cấp bộ đệm "
     "theo công thức (1920 x 1088 x 2) + 2 x 32768, tức 4,24 MB."),

    ("h1", 7, "Độ chính xác của AI trên board"),
    ("lead", "Box của pad lệch, người vận hành nhìn ra trước mọi chỉ số",
     "Cách tìm nguyên nhân: đọc ngược hai lớp bộ nhớ màn hình LCD qua SWD, ghép lại đúng như "
     "những gì hiển thị, rồi đo từng box so với mép pad thật trong ảnh chụp. Ba nguyên nhân tách "
     "bạch. Một, pad nằm vắt qua đường nối giữa hai tile bị cắt đôi, và box cụt đôi khi thắng khi "
     "ghép – khắc phục bằng cách hạ điểm box chạm mép trong của tile. Hai, pad nằm trong vùng "
     "hai tile chồng nhau thì box lấy từ tile mà pad ở sát biên bị lệch lên khoảng 10 px – "
     "khắc phục bằng cách ưu tiên bản sao từ tile mà pad nằm gần tâm hơn. Ba, phép đổi toạ độ khi "
     "vẽ bị cắt phần lẻ – khắc phục bằng làm tròn cả hai góc."),
    ("lead", "Lượng tử hoá INT8 làm hỏng độ chính xác toạ độ của Model 1",
     "Đây là vấn đề lớn nhất về AI trong dự án, và nó không lộ ra ở bước kiểm định cũ vì bước đó "
     "chỉ hỏi “có tìm thấy pad không”. Đo lại trên 177 tile test có nhãn tay và trên "
     "chính ảnh board chụp: bản float đặt tâm box sai 0,77 px, bản INT8 đang chạy sai 2,84 px. "
     "Nguyên nhân: YOLOv8 tính mỗi cạnh box bằng kỳ vọng của một softmax 16 mức (DFL), phép này "
     "rất nhạy với int8. Khắc phục: giữ riêng phần giải mã DFL ở float, mọi lớp tích chập vẫn "
     "int8 trên NPU. Kết quả đo lại: 0,78 px, tức bằng bản float; trên board sai số giảm từ 2,96 "
     "px xuống 0,91 px, đổi lại chậm thêm 34 ms."),
    ("lead", "Đánh số pad lệch 3 vị trí",
     "Cùng một con chip, chụp cách nhau vài giây, một lần gán đúng và một lần gán pad thứ 4 thành "
     "pad 1. Nguyên nhân: mốc neo dựa vào bước quét dây bond, mà dây của pad 1–3 ở vùng FOV 1 "
     "bị bẻ ngang ngay dưới pad nên lúc thấy lúc không. Khắc phục: neo theo dấu in trên die. Đo "
     "trên 387 ảnh: tâm pad 1 luôn cách dấu “L” đúng 0,797 pitch (dao động 0,774–"
     "0,814) và dấu “+” cách tâm pad 53 đúng 0,807 pitch. Ngưỡng nhầm sang pad bên cạnh "
     "là 0,5 pitch, nên biên an toàn rất rộng. Quét dây trở thành phương án dự phòng."),
    ("lead", "Model 2 báo NG cho pad sạch",
     "Tìm được hai nguyên nhân phía firmware và một nguyên nhân gốc. Firmware: ảnh cắt được thu "
     "nhỏ về 128x128 bằng cách lấy điểm gần nhất, trong khi lúc huấn luyện dùng nội suy tuyến "
     "tính – với ảnh cắt 69x179 thì cách cũ vứt bỏ phần lớn điểm ảnh và đủ để đảo kết luận; "
     "và ảnh được cắt từ box vốn đã lệch tới 8 px. Đã sửa cả hai, sau đó điểm số trên board bám "
     "sát điểm số tính trên PC. Nguyên nhân gốc chưa xử lý: nhãn huấn luyện – 2567 nhãn GOOD "
     "gán tự động cộng 580 nhãn bị lật tự động, so với 749 nhãn gán tay. Việc cần làm là gán nhãn "
     "lại rồi huấn luyện lại; đã chuẩn bị sẵn công cụ cắt ảnh pad từ chính ảnh board chụp."),

    ("h1", 8, "Quy trình, thiết bị và chẩn đoán"),
    ("lead", "Ảnh firmware nằm trong SRAM nên mất mỗi khi board mất điện",
     "Trong một buổi làm việc board mất nguồn ba lần, mỗi lần đều trông giống firmware bị treo vì "
     "log dừng hẳn. Cách phân biệt: bất kỳ lệnh nào của STM32_Programmer_CLI cũng in ra điện áp "
     "đích; 0,00 V nghĩa là board mất điện chứ không phải phần mềm chết. Hướng xử lý triệt để là "
     "cho ứng dụng khởi động XIP từ NOR – vẫn còn tồn đọng."),
    ("lead", "Cổng COM ảo của ST-LINK trả lại log cũ trong bộ đệm",
     "Khi mở cổng, vài chục dòng log của lần chạy trước đổ ra cùng lúc. Việc này từng làm tôi kết "
     "luận sai rằng camera không kết nối, trong khi nó đang chạy bình thường. Khắc phục: đóng dấu "
     "thời gian ở phía máy tính cho từng dòng, và không tin bất cứ dòng nào trong khoảng 100 ms "
     "đầu sau khi mở cổng."),
    ("lead", "Mở cổng COM làm phát sinh một ký tự rác",
     "Firmware nhận mọi ký tự khác “q” là lệnh chụp, nên chỉ mở cổng để đọc log cũng "
     "kích hoạt hai lần chụp ngoài ý muốn. Khắc phục: chỉ nhận đúng các phím có nghĩa (c, q, v, "
     "0, 1, 2), mọi ký tự khác bị bỏ qua."),
    ("lead", "Người và máy cùng điều khiển board thì giẫm lên nhau",
     "Người vận hành nhấn USER1 trong lúc máy gửi lệnh “c”, kết quả là màn hình kết quả "
     "bị chuyển về preview trước khi đọc kịp. Khắc phục: quy ước trong lúc đo thì chỉ một bên điều "
     "khiển, và script kiểm tra trạng thái trước khi gửi lệnh."),
    ("lead", "Ghi NOR sai một bit",
     "Lần ghi trọng số đầu tiên báo lệch một byte tại 0x70633C72 khi kiểm tra lại. Ghi lại lần hai "
     "thì khớp toàn bộ. Bài học: luôn dùng tuỳ chọn kiểm tra – nếu bỏ qua thì trọng số hỏng "
     "một bit sẽ đi thẳng vào sản phẩm. Kèm theo đó là quy tắc bắt buộc: sau mỗi lần ghi NOR phải "
     "tắt nguồn board hoàn toàn khoảng 15 giây, nếu không NPU sẽ lỗi bus ở lần suy luận kế tiếp."),
    ("lead", "Không có trình biên dịch C cho máy tính để chạy kiểm thử offline",
     "Phase 3 từng có bộ kiểm thử hình học chạy trên PC, nhưng máy hiện tại chỉ có trình biên dịch "
     "cho ARM. Hệ quả: toàn bộ phần nhận diện FOV, neo pad và khớp box của Phase 4 được kiểm bằng "
     "các script Python viết riêng, đối chiếu trên 387 ảnh thật, chứ không có bộ kiểm thử tự động. "
     "Đây là một khoản nợ kỹ thuật đã ghi nhận."),
    ("lead", "Thay đổi độ phóng đại của kính làm cả hệ thống từ chối ảnh",
     "Sau khi chỉnh kính lên 1,5x, mọi lần chụp đều bị từ chối với lý do pitch ngoài khoảng cho "
     "phép: khoảng cách pad đo được là 87 px thay vì 66 px, chỉ 20 pad lọt khung, pad giả nằm "
     "ngoài, dấu neo to hơn mẫu. Hệ thống báo “chưa xác định” thay vì đoán bừa, đúng như "
     "thiết kế. Khắc phục: đưa kính về 1x. Bài học: toàn bộ chuỗi xử lý được hiệu chuẩn ở một độ "
     "phóng đại; nếu muốn đổi thì phải chuẩn hoá tỉ lệ ảnh trước khi đưa vào model."),

    ("h1", 9, "Bài học rút ra"),
    ("ul", [
        "Kiểm định model theo đúng đại lượng mà ứng dụng sử dụng. Model 1 đạt mọi chỉ số phát "
        "hiện nhưng toạ độ box lại sai gấp ba sau khi nén – mà thứ hệ thống dùng chính là "
        "toạ độ, vì Model 2 cắt ảnh từ đó.",
        "Khi nghi ngờ, hãy đo. Gần như mọi lỗi nặng trong dự án đều được tìm ra bằng cách đọc "
        "thanh ghi qua SWD, đọc thẳng bộ nhớ màn hình, hoặc in thêm số vào log – không phải "
        "bằng suy luận từ mã nguồn.",
        "Thà báo “không xác định” còn hơn đoán. Nguyên tắc này áp dụng cho nhận diện "
        "FOV, cho đánh số pad và cho ảnh bị từ chối, và nó đã nhiều lần ngăn một kết quả sai trông "
        "rất hợp lý.",
        "Phân biệt hằng số mô tả thực tế với hằng số quy định thực tế. Có lần tôi dịch vùng cắt "
        "ảnh theo vị trí die đặt lệch; người dùng chỉ ra rằng vùng cắt là mốc để căn die vào, nên "
        "phải sửa cách đặt die chứ không phải sửa hằng số.",
        "Lỗi trong thư viện của nhà cung cấp là chuyện có thật. Dự án này phải vá HAL cho USB băng "
        "thông cao, vá hai chỗ trong lớp HCD của USBX và một chỗ trong lớp video. Các bản vá đó "
        "nằm trong cây mã của ST và sẽ mất nếu nâng cấp middleware kiểu đè lên – đã liệt kê "
        "riêng trong tài liệu firmware.",
        "Chất lượng nhãn quyết định chất lượng model. Model 2 đã qua hai vòng dọn nhãn mà vẫn còn "
        "phần lớn nhãn GOOD do máy gán; đó là lý do nó chưa đáng tin, chứ không phải do kiến trúc "
        "mạng hay do lượng tử hoá.",
    ]),

    ("h1", 10, "Còn tồn đọng"),
    ("table", ["Vấn đề", "Trạng thái", "Hướng xử lý"], [
        ["Model 2 báo NG cho pad sạch", "chưa xử lý", "Gán nhãn lại các nhãn tự động, huấn luyện lại, dò lại ngưỡng"],
        ["Chưa có tập kiểm tra chụp từ board", "chưa làm", "Dùng board_pad_crops.py, gán nhãn tay 20–30 ảnh chụp"],
        ["Chụp mất ~510 ms, phần lớn là camera đổi chế độ", "đã đo, chưa quyết", "Cho camera chạy 1080p liên tục, đổi lại preview còn ~10 khung/giây"],
        ["Ứng dụng chạy từ SRAM, mất khi tắt nguồn", "chưa làm", "Khởi động XIP từ NOR"],
        ["Camera treo cần rút nguồn tay", "giới hạn vật lý", "Firmware thử 4 lần rồi hướng dẫn người vận hành"],
        ["Hai lần enumerate thất bại lúc khởi động", "chưa rõ nguyên nhân", "Vô hại, chưa điều tra"],
        ["main.c dài 1388 dòng, gộp nhiều việc", "nợ kỹ thuật", "Tách khối kiểm tra thành module riêng để test được trên PC"],
        ["Không có bộ kiểm thử hình học chạy trên PC", "nợ kỹ thuật", "Dựng lại như Phase 3 từng có"],
    ]),
]


def emit_md(content: list) -> Path:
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
        elif k == "ul":
            lines += [f"- {it}" for it in b[1]] + [""]
        elif k == "ol":
            lines += [f"{i+1}. {it}" for i, it in enumerate(b[1])] + [""]
        elif k == "code":
            lines += ["```", b[1], "```", ""]
        elif k == "table":
            hdr, rows = b[1], b[2]
            lines += ["| " + " | ".join(hdr) + " |",
                      "| " + " | ".join("---" for _ in hdr) + " |"]
            lines += ["| " + " | ".join(str(c) for c in r) + " |" for r in rows] + [""]
    out = HERE / "BaoCao_KhoKhan_VaCachKhacPhuc.md"
    out.write_text("\n".join(lines), encoding="utf-8")
    return out


def save_guarded(doc, name: str) -> Path:
    """Never overwrite the .docx the user edits in Word - see build_docs.py."""
    import datetime

    out = HERE / name
    if out.exists():
        gen = HERE / "generated"
        gen.mkdir(exist_ok=True)
        stamp = datetime.date.today().strftime("%Y%m%d")
        out = gen / f"{stamp}_{name}"
        print(f"  ! {name} exists and is the master (hand-edited in Word) - not touched.")
        print(f"    fresh render written to {out.relative_to(HERE)} instead.")
    doc.save(out)
    return out


def emit_docx(content: list) -> Path:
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
    for name, size in (("Heading 1", 15), ("Heading 2", 12), ("Title", 26)):
        s = doc.styles[name]
        s.font.name = "Calibri"
        s.font.size = Pt(size)
        s.font.color.rgb = accent if name != "Title" else RGBColor(0x13, 0x17, 0x1C)

    def p(text, *, italic=False, size=None, color=None, after=6):
        par = doc.add_paragraph()
        r = par.add_run(text)
        r.italic = italic
        if size:
            r.font.size = Pt(size)
        if color:
            r.font.color.rgb = color
        par.paragraph_format.space_after = Pt(after)

    for block in content:
        k = block[0]
        if k == "title":
            t = doc.add_paragraph(block[1], style="Title")
            t.alignment = WD_ALIGN_PARAGRAPH.LEFT
        elif k == "meta":
            p(block[1], italic=True, size=9, color=ink2)
        elif k == "h1":
            doc.add_heading(f"{block[1]}.  {block[2]}", level=1)
        elif k == "h2":
            doc.add_heading(block[1], level=2)
        elif k == "p":
            p(block[1], size=9 if len(block) > 2 else None, color=ink2 if len(block) > 2 else None)
        elif k == "lead":
            par = doc.add_paragraph()
            par.add_run(block[1] + "  ").bold = True
            par.add_run(block[2]).font.color.rgb = ink2
        elif k == "ul":
            for it in block[1]:
                doc.add_paragraph(it, style="List Bullet")
        elif k == "ol":
            for it in block[1]:
                doc.add_paragraph(it, style="List Number")
        elif k == "code":
            par = doc.add_paragraph()
            r = par.add_run(block[1])
            r.font.name = "Consolas"
            r.font.size = Pt(8.5)
        elif k == "table":
            headers, rows = block[1], block[2]
            tb = doc.add_table(rows=1, cols=len(headers))
            tb.style = "Light Grid Accent 1"
            tb.alignment = WD_TABLE_ALIGNMENT.LEFT
            for i, h in enumerate(headers):
                c = tb.rows[0].cells[i]
                c.text = h
                for r in c.paragraphs[0].runs:
                    r.bold = True
            for row in rows:
                cells = tb.add_row().cells
                for i, val in enumerate(row):
                    cells[i].text = str(val)
                    for par2 in cells[i].paragraphs:
                        for r in par2.runs:
                            r.font.size = Pt(9)
            doc.add_paragraph().paragraph_format.space_after = Pt(2)

    return save_guarded(doc, "BaoCao_KhoKhan_VaCachKhacPhuc.docx")


if __name__ == "__main__":
    print("wrote", emit_docx(CONTENT))
    print("wrote", emit_md(CONTENT))
