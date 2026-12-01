# AOI bond-pad – Chi tiết lỗi toàn dự án

*STM32N6570-DK – AOI kiểm tra bond-pad – danh mục lỗi toàn dự án – ngày 2026-09-21 – 45 lỗi, 39 đã xử lý*

Từng lỗi một, theo thứ tự xuất hiện trong dự án. Mã lỗi khớp với bản tóm tắt (BaoCao_Loi_TomTat.docx). Cột tham chiếu chỉ tới tài liệu có mô tả kỹ hơn: AOI_PLAN là báo cáo tổng (AOI_Plan_updated.docx), PHASE4_FIRMWARE và PHASE4_PLAN nằm trong Phase4_OnBoardCam_AOI.

## 1. Phase 3 - dữ liệu

### E01 – Ảnh chụp tay nên hàng pad không cố định

**Hiện tượng.** Hàng pad nằm lệch, nghiêng tới 5 độ, có khi chạy ra ngoài mép ảnh; màu ảnh đổi theo buổi chụp.

**Nguyên nhân.** Không có bàn máy, thao tác cầm tay.

**Cách khắc phục.** Bỏ ý định dùng vùng cắt cố định để tìm pad. Dùng AI tìm mọi pad rồi khớp một lưới đều khoảng cách lên các phát hiện; Model 1 chạy trên ảnh xám để loại ảnh hưởng của màu.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: Dữ liệu, tham chiếu: AOI_PLAN mục 1, 9

### E02 – Không phân biệt được pad thật và pad giả bằng hình dáng

**Hiện tượng.** Pad có dây bond và pad giả trông giống hệt nhau trên ảnh.

**Nguyên nhân.** Hai loại pad chỉ khác nhau ở chức năng, không khác ở bề ngoài.

**Cách khắc phục.** Định nghĩa lại bài toán: 21 pad cần kiểm tra là 21 pad đầu tiên tính từ số in trên die, tức là bài toán vị trí. Model 1 tìm mọi pad, bước hình học giữ đúng 21 ô từ mốc neo.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: Dữ liệu, tham chiếu: AOI_PLAN mục 3, 9

### E03 – Quy tắc đếm pad từ trái sang cho kết quả sai

**Hiện tượng.** Số thứ tự pad lệch trên phần lớn ảnh.

**Nguyên nhân.** Ảnh strip thường chứa 1-3 pad giả bên trái pad 1; nếu pad 1 bị thiếu thì mọi số lệch theo.

**Cách khắc phục.** Neo theo dấu '+' in trên die bằng so khớp mẫu NCC, tức neo từ phía pad 21, độc lập với pad 1.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: Hình học, tham chiếu: AOI_PLAN mục 9

## 2. Phase 3 - huấn luyện

### E04 – Model 2 sụp đổ ở lần huấn luyện đầu tiên

**Hiện tượng.** Model dự đoán NG cho mọi ảnh đầu vào.

**Nguyên nhân.** Nhiều ảnh được gán NG bằng tay lại là pad trông sạch, giống hệt ảnh GOOD, nên không có ranh giới nào để học.

**Cách khắc phục.** Chấm lại ảnh NG bằng điểm số bất biến với ám màu: chuyển 580 ảnh rõ ràng sạch sang GOOD, tách 846 ảnh mập mờ khỏi tập huấn luyện, giữ 2983 ảnh NG. Sau đó đạt AUC 0,94 trên tập test.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: AI, tham chiếu: AOI_PLAN mục 8

### E05 – Lượng tử hoá INT8 làm lớp Sigmoid cuối của Model 1 sụp về 0

**Hiện tượng.** Sau khi nén, độ tin cậy của mọi ô đúng bằng 0,0 trong khi toạ độ box vẫn bình thường.

**Nguyên nhân.** Lớp kích hoạt cuối quá nhạy với dải giá trị int8.

**Cách khắc phục.** Loại ba node cuối (Sigmoid và hai Concat cạnh nó) khỏi việc lượng tử hoá, giữ ở float; thân mạng vẫn int8 chạy trên NPU.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: AI, tham chiếu: AOI_PLAN mục 7

## 3. Phase 3 - M6

### E06 – Cổng USB device enumerate được nhưng không truyền gì

**Hiện tượng.** Windows nhìn thấy cổng COM, nhưng không có dữ liệu nào qua lại.

**Nguyên nhân.** Đoạn khởi tạo USB chép từ dự án mẫu thiếu lời gọi HAL_PCD_Start().

**Cách khắc phục.** Gọi HAL_PCD_Start() sau khi khởi tạo.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: USB, tham chiếu: AOI_PLAN mục 14

### E07 – Lớp CDC không bao giờ được kích hoạt

**Hiện tượng.** Thiết bị enumerate thành công, nhưng hàm kích hoạt CDC không chạy. Nhìn từ máy tính giống hệt một thiết bị bình thường.

**Nguyên nhân.** Thiếu định nghĩa UX_DEVICE_BIDIRECTIONAL_ENDPOINT_SUPPORT. CDC-ACM dùng chung số endpoint 1 cho hai chiều; không có định nghĩa này USBX gộp hai chiều vào một ô theo dõi và tạo endpoint thứ hai thất bại âm thầm.

**Cách khắc phục.** Thêm định nghĩa vào ux_user.h.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: USB, tham chiếu: AOI_PLAN mục 14

### E08 – Tràn stack làm NPU báo lỗi bus

**Hiện tượng.** NPU báo BUSIF0/1 ERR ở lần suy luận kế tiếp, không phải một cú sập rõ ràng.

**Nguyên nhân.** Các mảng box và bộ đệm hình học khai báo cục bộ trong main(), cộng chuỗi gọi sâu vài KB của aoi_fit_lattice, vượt stack 16 KB.

**Cách khắc phục.** Chuyển các bộ đệm thành static, nâng _Min_Stack_Size lên 24 KB.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: Bộ nhớ, tham chiếu: AOI_PLAN mục 14

### E09 – Trọng số Model 2 làm tràn SRAM nội 584 KB

**Hiện tượng.** Liên kết thất bại vì vùng nhớ nội tràn.

**Nguyên nhân.** ST Edge AI mặc định sinh trọng số ở chế độ relative_mode, khối ~700 KB biên dịch thẳng vào .rodata tức SRAM nội. Kèm theo là lỗi thiếu ec_copy_blob/ec_reloc do quên biên dịch ecloader.c.

**Cách khắc phục.** Sinh lại với .mpool thứ hai trỏ vào NOR ở chế độ absolute_mode, địa chỉ 0x70700000; biên dịch thêm ecloader.c.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: Bộ nhớ, tham chiếu: AOI_PLAN mục 14

### E10 – Build headless của CubeIDE ghi vào thư mục Debug của project

**Hiện tượng.** Kết quả build không nằm trong workspace được chỉ định.

**Nguyên nhân.** Cách CubeIDE xử lý tuỳ chọn -import.

**Cách khắc phục.** Chấp nhận và ghi nhớ: tiện để chữa trạng thái build hỏng, nhưng hai phiên build song song cùng một project sẽ giẫm lên nhau.

**Mức độ / trạng thái.** Thấp / Đã hiểu rõ   – nhóm: Công cụ, tham chiếu: AOI_PLAN mục 14

### E11 – Đường truyền ảnh PC sang board bị nghẽn

**Hiện tượng.** Luồng preview chạy một lúc rồi chậm dần tới đứng hẳn, kể cả ở 1 khung/giây.

**Nguyên nhân.** Không xác định được. Giả thuyết: rò rỉ bộ nhớ trong máy trạng thái đọc/ghi của USBX bản standalone.

**Cách khắc phục.** Không sửa. Mốc M7 bỏ hẳn máy tính khỏi hệ thống nên vấn đề không còn tồn tại trong sản phẩm.

**Mức độ / trạng thái.** Cao / Hết hiệu lực   – nhóm: USB, tham chiếu: AOI_PLAN mục 14

## 4. Phase 2 - camera

### E12 – Camera không dùng được giao tiếp CSI của board

**Hiện tượng.** Board có sẵn MIPI-CSI-2 nhưng không cắm camera vào được.

**Nguyên nhân.** HY-6110 là webcam USB UVC, chỉ có ngõ ra USB.

**Cách khắc phục.** Tự làm đường USB Host + lớp UVC trên board. Đây là khối công việc lớn nhất của dự án chứ không phải một lỗi sửa được.

**Mức độ / trạng thái.** Cao / Ràng buộc   – nhóm: Phần cứng, tham chiếu: AOI_PLAN mục 2

### E13 – Chế độ 4K của camera không mang thêm chi tiết

**Hiện tượng.** Ảnh 4K nhìn không nét hơn ảnh 1080p phóng to.

**Nguyên nhân.** Phân tích 387 ảnh: thu 4K xuống 1920 rồi phóng ngược lại cho SSIM ~0,97, phần chênh chỉ là nhiễu nén. Nút thắt nằm ở ống kính và bộ nén của mạch camera.

**Cách khắc phục.** Chốt 1920x1080 làm mục tiêu, tiết kiệm băng thông USB và thời gian giải mã.

**Mức độ / trạng thái.** Trung bình / Đã xử lý   – nhóm: Ảnh, tham chiếu: AOI_PLAN mục 1

### E14 – Ảnh trên LCD sai màu hoàn toàn

**Hiện tượng.** Màu hiển thị lệch hẳn so với ảnh gốc.

**Nguyên nhân.** Hằng số chỉ định dạng điểm ảnh của lớp BSP và lớp HAL trùng giá trị số nhưng khác ý nghĩa; truyền nhầm hằng số HAL vào hàm của BSP thì LTDC nạp sai định dạng mà không báo lỗi.

**Cách khắc phục.** Dùng đúng hằng số của BSP khi gọi BSP_LCD_ConfigLayer.

**Mức độ / trạng thái.** Trung bình / Đã xử lý   – nhóm: LCD, tham chiếu: PHASE4_PLAN

### E15 – Ảnh preview bị ám xanh lá

**Hiện tượng.** Toàn bộ ảnh ngả xanh.

**Nguyên nhân.** Là màu của chính camera, xác nhận bằng cách so từng điểm ảnh với kết quả giải mã cùng khung trên máy tính.

**Cách khắc phục.** Thêm cân bằng trắng theo điểm sáng nhất, chỉ cho preview; đường đưa vào AI giữ màu gốc vì màu của gỉ là dấu hiệu Model 2 cần.

**Mức độ / trạng thái.** Thấp / Đã xử lý   – nhóm: Ảnh, tham chiếu: PHASE4_PLAN

## 5. Phase 2/4 - camera

### E16 – Camera treo sau vài lần nạp lại firmware

**Hiện tượng.** Mọi lệnh UVC bị STALL mã 0x92, gói isochronous về rỗng.

**Nguyên nhân.** Nạp firmware khi camera đang truyền làm reset MCU nhưng không reset camera, bridge của camera giữ trạng thái cũ và hỏng dần.

**Cách khắc phục.** Thêm lệnh 'q' trên console: dừng luồng và đưa camera về alt 0 trước khi nạp.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: USB, tham chiếu: PHASE4_FIRMWARE mục 7

### E17 – Không khung hình nào hoàn chỉnh dù có hàng nghìn gói mỗi giây

**Hiện tượng.** Log hiện frames=0 trong khi payloads khoảng 8000/giây, mọi gói tối đa 1024 byte.

**Nguyên nhân.** Endpoint camera khai báo wMaxPacketSize 0x0C00 tức 1024 byte x 2 giao dịch mỗi microframe. Phần USBX đã được vá nhưng phần HAL thì chưa.

**Cách khắc phục.** Vá HAL: giải mã số giao dịch từ bit 12:11 nạp vào HCCHAR.MC, chọn đúng PID DATA0/1/2.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: USB, tham chiếu: PHASE4_FIRMWARE mục 10

### E18 – Bộ giải mã JPEG phần cứng treo cứng

**Hiện tượng.** Bộ giải mã đứng với cờ EOCF=0/COF=1, màn hình đóng băng.

**Nguyên nhân.** Camera cắt cụt dữ liệu của khoảng 2/3 số khung (ghi EOI sớm) nên bộ giải mã hết dữ liệu giữa chừng.

**Cách khắc phục.** Nạp cả khung trong một khối DMA; đặt hạn chờ; quá hạn thì ép bộ giải mã về trạng thái sẵn sàng và dựng lại kênh DMA nếu kênh kẹt cờ lỗi; nếu đã giải mã trên 64 KB thì hiển thị phần ảnh hợp lệ. Lưu ý: gọi HAL_JPEG_DeInit/Init để phục hồi là SAI, làm hỏng vĩnh viễn handle DMA.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: JPEG, tham chiếu: PHASE4_FIRMWARE mục 4

### E21 – Rò rỉ bộ nhớ mỗi lần đổi chế độ camera

**Hiện tượng.** Pool bộ nhớ của USBX hụt dần 2056 byte mỗi lần đổi độ phân giải.

**Nguyên nhân.** Lớp HCD cấp một bộ đệm căn chỉnh cho mỗi endpoint isochronous nhưng không bao giờ giải phóng.

**Cách khắc phục.** Giải phóng bộ đệm đó trong endpoint_destroy.

**Mức độ / trạng thái.** Trung bình / Đã xử lý   – nhóm: Bộ nhớ, tham chiếu: PHASE4_FIRMWARE mục 10

## 6. Phase 4 - camera

### E19 – CN18 không có điện 5 V nên camera không kết nối

**Hiện tượng.** HPRT báo đường tín hiệu mức SE0, không thấy thiết bị.

**Nguyên nhân.** Chân VBUS của CN18 do chip TCPP03 đóng mở; Phase 2 được cấp điện nhờ bộ USB-PD mà Phase 4 không có.

**Cách khắc phục.** Gọi trực tiếp trình điều khiển TCPP03: Init, LOWPOWER, SOURCE, NORMAL, VBUSOn.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: Nguồn, tham chiếu: PHASE4_FIRMWARE mục 2

### E20 – Gọi BSP_USBPD_PWR_VBUSInit làm chương trình dừng

**Hiện tượng.** Trông giống một lỗi HardFault.

**Nguyên nhân.** Hàm đó truyền cho HAL một cấu trúc có trường AdcDivider chưa khởi tạo, làm assert_param dừng chương trình; thực chất là lệnh __BKPT trong assert_failed.

**Cách khắc phục.** Không gọi hàm đó; chỉ đặt chip về chế độ NORMAL rồi bật VBUS.

**Mức độ / trạng thái.** Trung bình / Đã xử lý   – nhóm: Nguồn, tham chiếu: PHASE4_FIRMWARE mục 2

### E22 – Lỗi USBX 0x19 mỗi lần chụp ảnh

**Hiện tượng.** Mỗi lần chuyển sang 1080p đều in 'memory error 0x19'.

**Nguyên nhân.** Giải phóng trùng thật: bộ lập lịch đánh dấu mọi transfer isochronous là PENDING_FREE, nhưng HCD chỉ thay bằng bộ đệm riêng khi bộ đệm ứng dụng lệch căn chỉnh. Buffer của lớp video vốn đã căn chỉnh nên HCD trả về pool chính bộ nhớ ứng dụng đang dùng.

**Cách khắc phục.** Chỉ giải phóng bộ đệm isochronous khi nó đúng là bộ đệm của HCD.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: Bộ nhớ, tham chiếu: PHASE4_FIRMWARE mục 10

### E23 – Lỗi USBX 0x19 khi rút camera, sau đó host kẹt hẳn

**Hiện tượng.** Sau khi camera bị gỡ giữa lúc truyền, board không hoàn tất giao dịch isochronous nào nữa (payloads=0) dù camera cắm lại vẫn enumerate; phải reset MCU.

**Nguyên nhân.** _ux_host_class_video_deactivate giải phóng bộ mô tả cấu hình mà nó chỉ mượn của thiết bị, và lớp gỡ thiết bị giải phóng lần nữa.

**Cách khắc phục.** Trả lại lượt mượn thay vì giải phóng. Cách tìm ra: ghi lại con trỏ bị từ chối cùng địa chỉ hàm gọi, tra ngược bằng addr2line.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: Bộ nhớ, tham chiếu: PHASE4_FIRMWARE mục 10

### E24 – Camera treo mà firmware không tự cứu được

**Hiện tượng.** Camera enumerate bình thường, trả lời mọi lệnh điều khiển, nhưng không gửi dữ liệu.

**Nguyên nhân.** Camera tự cấp nguồn từ adapter 12 V riêng, nên cắt VBUS của CN18 chỉ reset máy trạng thái USB chứ không reset firmware bên trong nó. Đã thử cắt tới 9,6 giây.

**Cách khắc phục.** Giới hạn 4 lần thử tự động rồi in hướng dẫn: rút CN18 và tắt nguồn 12 V khoảng 10 giây.

**Mức độ / trạng thái.** Cao / Giới hạn vật lý   – nhóm: Phần cứng, tham chiếu: PHASE4_FIRMWARE mục 11

## 7. Phase 4 - LCD

### E25 – Preview giật khoảng 0,6 giây mỗi lần

**Hiện tượng.** Hình đứng lại theo chu kỳ, nhiều hơn khi di chuyển mẫu nhanh.

**Nguyên nhân.** Preview dùng chung hạn chờ giải mã 300 ms với ảnh chụp 1080p; mỗi khung bị camera cắt cụt làm màn hình đứng 300 ms cộng thời gian phục hồi.

**Cách khắc phục.** Tách hai hạn chờ: preview 60 ms, ảnh chụp 300 ms. Đo lại: lần khựng dài nhất còn 111-117 ms.

**Mức độ / trạng thái.** Trung bình / Đã xử lý   – nhóm: Hiệu năng, tham chiếu: PHASE4_FIRMWARE mục 12

## 8. Phase 4 - nhúng

### E26 – Board im lặng hoàn toàn sau khi hợp nhất firmware

**Hiện tượng.** Không một dòng log nào.

**Nguyên nhân.** HAL_TIM_PeriodElapsedCallback là hàm __weak rỗng nên uwTick đứng ở 0, lời gọi HAL_Delay() đầu tiên không bao giờ trả về.

**Cách khắc phục.** Tự viết callback đó trong hal_timebase_tim6.c.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: Clock, tham chiếu: PHASE4_FIRMWARE mục 4

### E27 – Đồng hồ hệ thống nhanh gấp đôi

**Hiện tượng.** Mọi hạn chờ tính bằng HAL_GetTick đều sai một nửa.

**Nguyên nhân.** Mẫu của CubeMX tính bộ chia từ PCLK1, trong khi STM32N6 cấp xung cho timer từ TIMG.

**Cách khắc phục.** Lấy tần số bằng HAL_RCCEx_GetTIMGFreq().

**Mức độ / trạng thái.** Trung bình / Đã xử lý   – nhóm: Clock, tham chiếu: PHASE4_FIRMWARE mục 4

### E28 – Đồng hồ hệ thống chậm 10 lần

**Hiện tượng.** Tick chạy 100 Hz thay vì 1 kHz.

**Nguyên nhân.** TICK_INT_PRIORITY để mức 15, trùng mức PendSV, mà ThreadX nằm chờ bên trong PendSV nên ngắt tick bị bỏ đói và cờ chờ bị gộp.

**Cách khắc phục.** Đặt mức ưu tiên tick về 0.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: RTOS, tham chiếu: PHASE4_FIRMWARE mục 4

### E29 – PHY của USB không có xung nhịp

**Hiện tượng.** Board treo ngay trong HAL_HCD_Init, không log gì.

**Nguyên nhân.** PHY lấy xung từ HSE, còn cây clock của Phase 3 chạy hoàn toàn bằng HSI và không bật HSE.

**Cách khắc phục.** Bật HSE như bộ dao động thứ hai trong HAL_HCD_MspInit, không đụng tới các PLL đang dùng.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: Clock, tham chiếu: PHASE4_FIRMWARE mục 2

### E30 – Camera enumerate thất bại vì cache

**Hiện tượng.** Quá trình enumerate hỏng giữa chừng, lặp lại nhiều lần.

**Nguyên nhân.** Bộ điều khiển USB ghi thẳng vào vùng nhớ của USBX bằng DMA trong khi CPU bật D-cache.

**Cách khắc phục.** Khai báo vùng đó non-cacheable qua MPU.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: Cache, tham chiếu: PHASE4_FIRMWARE mục 4

### E31 – Bộ thu nhỏ ảnh của preview chậm đi 4-6 lần

**Hiện tượng.** Thời gian xử lý một khung tăng từ 15,6 ms lên 100 ms.

**Nguyên nhân.** Bản sửa đầu của E30 khai báo cả một bank SRAM là non-cacheable, trong khi bộ đệm của bộ thu nhỏ ảnh cũng nằm trong bank đó.

**Cách khắc phục.** Thu hẹp vùng non-cacheable đúng bằng pool và handle của USB, xác định bằng ký hiệu linker.

**Mức độ / trạng thái.** Trung bình / Đã xử lý   – nhóm: Hiệu năng, tham chiếu: PHASE4_FIRMWARE mục 4

### E32 – Bộ đệm 640 KB làm tràn AXISRAM1 507 KB

**Hiện tượng.** Liên kết thất bại.

**Nguyên nhân.** Bộ đệm ghép khung JPEG của Phase 2 vốn nằm trong SRAM nội, nhưng firmware AOI đã dùng gần hết SRAM cho model.

**Cách khắc phục.** Chuyển bộ đệm sang PSRAM. Đo lại tốc độ vẫn đạt 29 khung/giây như khi ở SRAM.

**Mức độ / trạng thái.** Trung bình / Đã xử lý   – nhóm: Bộ nhớ, tham chiếu: PHASE4_PLAN

## 9. Phase 4 - ảnh

### E33 – Giải mã ảnh 1080p luôn thất bại với mã -230

**Hiện tượng.** Mọi lần chụp đều hỏng ở bước giải mã.

**Nguyên nhân.** Bộ đệm YCbCr được tính vừa khít theo định dạng 4:2:0, trong khi luồng 1080p là 4:2:2 và bộ giải mã còn ghi theo khối 32 KB.

**Cách khắc phục.** Cấp bộ đệm theo công thức (1920 x 1088 x 2) + 2 x 32768, tức 4,24 MB.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: JPEG, tham chiếu: PHASE4_PLAN

## 10. Phase 4 - ứng dụng

### E34 – Chụp lỗi phải chờ 30 giây mới báo

**Hiện tượng.** Người dùng nhấn nút, màn hình không phản hồi rồi mới báo thất bại.

**Nguyên nhân.** Luồng AOI chỉ theo dõi bộ đếm chụp thành công, trong khi đường camera đã bỏ cuộc sau 0,65 s.

**Cách khắc phục.** Thêm bộ đếm số lần thử kết thúc và cờ kết quả lần cuối, luồng AOI chờ theo bộ đếm đó.

**Mức độ / trạng thái.** Trung bình / Đã xử lý   – nhóm: Logic, tham chiếu: PHASE4_PLAN

## 11. Phase 4 - AI

### E35 – Box của pad lệch tại các đường nối tile

**Hiện tượng.** Một pad ở x=640 được vẽ box rộng 22 px trong khi pad rộng 45 px.

**Nguyên nhân.** Pad nằm vắt qua mép trong của tile bị cắt đôi; khi ghép, box cụt đôi khi có điểm cao hơn box đầy đủ của tile bên cạnh.

**Cách khắc phục.** Hạ điểm những box chạm mép trong của tile. Vùng chồng 94 px rộng hơn một pad nên tile bên cạnh luôn thấy pad trọn vẹn.

**Mức độ / trạng thái.** Trung bình / Đã xử lý   – nhóm: Hình học, tham chiếu: PHASE4_FIRMWARE mục 5.2

### E36 – Box trong vùng chồng tile bị lệch lên khoảng 10 px

**Hiện tượng.** Một số box cao hơn các box còn lại.

**Nguyên nhân.** Cả hai tile đều thấy pad, nhưng box lấy từ tile mà pad nằm sát biên kém chính xác hơn, và NMS chọn theo điểm tin cậy chứ không theo vị trí.

**Cách khắc phục.** Ưu tiên box từ tile mà pad nằm gần tâm hơn, bằng cách nhân điểm theo khoảng cách tới biên.

**Mức độ / trạng thái.** Thấp / Đã xử lý   – nhóm: Hình học, tham chiếu: PHASE4_FIRMWARE mục 5.2

### E37 – Mọi box lệch lên trên và sang trái vài pixel

**Hiện tượng.** Sai lệch đều nhau ở mọi box.

**Nguyên nhân.** Phép đổi toạ độ từ ảnh sang màn hình cắt bỏ phần lẻ, mà 1 px màn hình bằng 2,2 px ảnh.

**Cách khắc phục.** Làm tròn cả hai góc thay vì cắt phần lẻ.

**Mức độ / trạng thái.** Thấp / Đã xử lý   – nhóm: Hiển thị, tham chiếu: PHASE4_PLAN

### E38 – INT8 phá độ chính xác toạ độ của Model 1

**Hiện tượng.** Tâm box sai trung bình 2,84 px so với 0,77 px của bản float; bề rộng sai 4,37 px so với 1,36 px.

**Nguyên nhân.** YOLOv8 tính mỗi cạnh box bằng kỳ vọng của một softmax 16 mức (DFL); int8 làm phẳng phân bố này nên kỳ vọng trôi. Bước kiểm định cũ không phát hiện vì chỉ hỏi 'có tìm thấy pad không'.

**Cách khắc phục.** Giữ riêng phần giải mã DFL ở float, mọi lớp tích chập vẫn int8 trên NPU. Kết quả 0,78 px, bằng bản float; trên board sai số giảm từ 2,96 px xuống 0,91 px, chậm thêm 34 ms.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: Lượng tử hoá, tham chiếu: AOI_PLAN mục 7

### E39 – Đánh số pad lệch 3 vị trí

**Hiện tượng.** Cùng con chip, chụp cách nhau vài giây, một lần đúng và một lần gán pad thứ 4 thành pad 1.

**Nguyên nhân.** Mốc neo dựa vào bước quét dây bond, mà dây của pad 1-3 ở FOV 1 bị bẻ ngang ngay dưới pad nên lúc thấy lúc không.

**Cách khắc phục.** Neo theo dấu in trên die: tâm pad 1 cách dấu 'L' đúng 0,797 pitch, dấu '+' cách tâm pad 53 đúng 0,807 pitch, đo trên 387 ảnh. Quét dây thành phương án dự phòng.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: Hình học, tham chiếu: AOI_PLAN mục 15

### E40 – Model 2 thu nhỏ ảnh khác với lúc huấn luyện

**Hiện tượng.** Cùng một pad, P(NG) chênh nhau tới 0,46 giữa hai cách thu nhỏ.

**Nguyên nhân.** Firmware lấy điểm gần nhất, lúc huấn luyện dùng nội suy tuyến tính; với ảnh cắt 69x179 thì cách cũ vứt bỏ phần lớn điểm ảnh.

**Cách khắc phục.** Đổi sang nội suy tuyến tính trong aoi_m2_preprocess. Model 2 chậm thêm 56 ms cho 21 pad.

**Mức độ / trạng thái.** Cao / Đã xử lý   – nhóm: Tiền xử lý, tham chiếu: AOI_PLAN mục 8

### E41 – Model 2 báo NG cho pad sạch

**Hiện tượng.** Trên chip mẫu sạch, 5-6 trong 21 pad bị gán NG; điểm số phần lớn nằm trong khoảng 0,2-0,5 quanh ngưỡng 0,5.

**Nguyên nhân.** Chất lượng nhãn huấn luyện: 2567 nhãn GOOD gán tự động cộng 580 nhãn bị lật tự động, so với 749 nhãn gán tay. Hai nguyên nhân phía firmware (E38, E40) đã loại trừ.

**Cách khắc phục.** Chưa xử lý. Cần gán nhãn lại, huấn luyện lại, dò lại ngưỡng, và dựng tập kiểm tra chụp từ chính board bằng board_pad_crops.py.

**Mức độ / trạng thái.** Cao / Chưa xử lý   – nhóm: Chất lượng model, tham chiếu: AOI_PLAN mục 8

## 12. Phase 4 - vận hành

### E42 – Board mất nguồn nhiều lần trong lúc làm việc

**Hiện tượng.** Log dừng hẳn, trông giống firmware bị treo.

**Nguyên nhân.** Tiếp xúc nguồn chập chờn. Ảnh firmware nằm trong SRAM nên mất theo.

**Cách khắc phục.** Phân biệt bằng điện áp đích do STM32_Programmer_CLI in ra: 0,00 V là mất điện chứ không phải phần mềm chết. Hướng xử lý triệt để là khởi động XIP từ NOR, chưa làm.

**Mức độ / trạng thái.** Trung bình / Còn tồn đọng   – nhóm: Thiết bị, tham chiếu: PHASE4_FIRMWARE mục 9

### E43 – Cổng COM ảo trả lại log cũ trong bộ đệm

**Hiện tượng.** Khi mở cổng, hàng chục dòng log của lần chạy trước đổ ra cùng lúc, từng làm kết luận sai rằng camera không kết nối.

**Nguyên nhân.** Bộ đệm của cổng COM ảo trên ST-LINK.

**Cách khắc phục.** Đóng dấu thời gian từ phía máy tính cho từng dòng, bỏ qua mọi dòng trong 100 ms đầu sau khi mở cổng.

**Mức độ / trạng thái.** Trung bình / Đã xử lý   – nhóm: Chẩn đoán, tham chiếu: PHASE4_FIRMWARE mục 8

### E44 – Mở cổng COM làm board tự chụp ảnh

**Hiện tượng.** Hai lần chụp ngoài ý muốn chỉ vì mở cổng để đọc log.

**Nguyên nhân.** Firmware nhận mọi ký tự khác 'q' là lệnh chụp, mà thao tác mở cổng sinh ra một ký tự rác.

**Cách khắc phục.** Chỉ nhận đúng các phím có nghĩa: c, q, v, 0, 1, 2; mọi ký tự khác bị bỏ qua.

**Mức độ / trạng thái.** Thấp / Đã xử lý   – nhóm: Giao diện, tham chiếu: PHASE4_FIRMWARE mục 7

### E45 – Ghi trọng số vào NOR sai một bit

**Hiện tượng.** Bước kiểm tra báo lệch một byte tại địa chỉ 0x70633C72.

**Nguyên nhân.** Lỗi ghi flash ngoài, không lặp lại.

**Cách khắc phục.** Ghi lại lần hai thì khớp toàn bộ. Quy tắc: luôn dùng tuỳ chọn kiểm tra khi ghi NOR, và tắt nguồn board hoàn toàn 15 giây sau mỗi lần ghi, nếu không NPU lỗi bus ở lần suy luận kế tiếp.

**Mức độ / trạng thái.** Trung bình / Đã xử lý   – nhóm: Thiết bị, tham chiếu: PHASE4_FIRMWARE mục 6
