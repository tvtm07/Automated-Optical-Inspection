# AOI bond-pad – Tóm tắt lỗi toàn dự án

*STM32N6570-DK – AOI kiểm tra bond-pad – danh mục lỗi toàn dự án – ngày 2026-09-21 – 45 lỗi, 39 đã xử lý*

Bảng tra nhanh mọi lỗi đã gặp, từ khâu dữ liệu tới lúc trạm chạy độc lập trên board. Mỗi lỗi có một mã cố định; bản chi tiết (BaoCao_Loi_ChiTiet.docx) dùng đúng mã đó và nêu đầy đủ hiện tượng, nguyên nhân, cách khắc phục.

## 1. Thống kê

| Chỉ số | Giá trị |
| --- | --- |
| Tổng số lỗi ghi nhận | 45 |
| Đã xử lý | 39 |
| Chưa xử lý / còn tồn đọng | 2 |
| Hết hiệu lực do đổi kiến trúc | 1 |
| Ràng buộc / giới hạn vật lý, không sửa được | 3 |
| Mức độ Cao | 27 |
| Lỗi nằm trong thư viện của nhà cung cấp | 4  (E17, E21, E22, E23) |

Điểm chung đáng lưu ý: phần lớn lỗi mức Cao đều không báo lỗi. Chúng biểu hiện thành board im lặng, camera enumerate bình thường nhưng không có dữ liệu, hoặc kết quả trông hợp lý mà sai. Vì vậy cách hiệu quả nhất là đo chứ không đoán: đọc thanh ghi qua SWD, đọc thẳng bộ nhớ màn hình, in thêm số liệu vào log.

## 2. Phase 3 - dữ liệu  (3 lỗi)

| Mã | Lỗi | Mức độ | Trạng thái |
| --- | --- | --- | --- |
| E01 | Ảnh chụp tay nên hàng pad không cố định | Cao | Đã xử lý |
| E02 | Không phân biệt được pad thật và pad giả bằng hình dáng | Cao | Đã xử lý |
| E03 | Quy tắc đếm pad từ trái sang cho kết quả sai | Cao | Đã xử lý |

## 3. Phase 3 - huấn luyện  (2 lỗi)

| Mã | Lỗi | Mức độ | Trạng thái |
| --- | --- | --- | --- |
| E04 | Model 2 sụp đổ ở lần huấn luyện đầu tiên | Cao | Đã xử lý |
| E05 | Lượng tử hoá INT8 làm lớp Sigmoid cuối của Model 1 sụp về 0 | Cao | Đã xử lý |

## 4. Phase 3 - M6  (6 lỗi)

| Mã | Lỗi | Mức độ | Trạng thái |
| --- | --- | --- | --- |
| E06 | Cổng USB device enumerate được nhưng không truyền gì | Cao | Đã xử lý |
| E07 | Lớp CDC không bao giờ được kích hoạt | Cao | Đã xử lý |
| E08 | Tràn stack làm NPU báo lỗi bus | Cao | Đã xử lý |
| E09 | Trọng số Model 2 làm tràn SRAM nội 584 KB | Cao | Đã xử lý |
| E11 | Đường truyền ảnh PC sang board bị nghẽn | Cao | Hết hiệu lực |
| E10 | Build headless của CubeIDE ghi vào thư mục Debug của project | Thấp | Đã hiểu rõ |

## 5. Phase 2 - camera  (4 lỗi)

| Mã | Lỗi | Mức độ | Trạng thái |
| --- | --- | --- | --- |
| E12 | Camera không dùng được giao tiếp CSI của board | Cao | Ràng buộc |
| E13 | Chế độ 4K của camera không mang thêm chi tiết | Trung bình | Đã xử lý |
| E14 | Ảnh trên LCD sai màu hoàn toàn | Trung bình | Đã xử lý |
| E15 | Ảnh preview bị ám xanh lá | Thấp | Đã xử lý |

## 6. Phase 2/4 - camera  (4 lỗi)

| Mã | Lỗi | Mức độ | Trạng thái |
| --- | --- | --- | --- |
| E16 | Camera treo sau vài lần nạp lại firmware | Cao | Đã xử lý |
| E17 | Không khung hình nào hoàn chỉnh dù có hàng nghìn gói mỗi giây | Cao | Đã xử lý |
| E18 | Bộ giải mã JPEG phần cứng treo cứng | Cao | Đã xử lý |
| E21 | Rò rỉ bộ nhớ mỗi lần đổi chế độ camera | Trung bình | Đã xử lý |

## 7. Phase 4 - camera  (5 lỗi)

| Mã | Lỗi | Mức độ | Trạng thái |
| --- | --- | --- | --- |
| E19 | CN18 không có điện 5 V nên camera không kết nối | Cao | Đã xử lý |
| E22 | Lỗi USBX 0x19 mỗi lần chụp ảnh | Cao | Đã xử lý |
| E23 | Lỗi USBX 0x19 khi rút camera, sau đó host kẹt hẳn | Cao | Đã xử lý |
| E24 | Camera treo mà firmware không tự cứu được | Cao | Giới hạn vật lý |
| E20 | Gọi BSP_USBPD_PWR_VBUSInit làm chương trình dừng | Trung bình | Đã xử lý |

## 8. Phase 4 - LCD  (1 lỗi)

| Mã | Lỗi | Mức độ | Trạng thái |
| --- | --- | --- | --- |
| E25 | Preview giật khoảng 0,6 giây mỗi lần | Trung bình | Đã xử lý |

## 9. Phase 4 - nhúng  (7 lỗi)

| Mã | Lỗi | Mức độ | Trạng thái |
| --- | --- | --- | --- |
| E26 | Board im lặng hoàn toàn sau khi hợp nhất firmware | Cao | Đã xử lý |
| E28 | Đồng hồ hệ thống chậm 10 lần | Cao | Đã xử lý |
| E29 | PHY của USB không có xung nhịp | Cao | Đã xử lý |
| E30 | Camera enumerate thất bại vì cache | Cao | Đã xử lý |
| E27 | Đồng hồ hệ thống nhanh gấp đôi | Trung bình | Đã xử lý |
| E31 | Bộ thu nhỏ ảnh của preview chậm đi 4-6 lần | Trung bình | Đã xử lý |
| E32 | Bộ đệm 640 KB làm tràn AXISRAM1 507 KB | Trung bình | Đã xử lý |

## 10. Phase 4 - ảnh  (1 lỗi)

| Mã | Lỗi | Mức độ | Trạng thái |
| --- | --- | --- | --- |
| E33 | Giải mã ảnh 1080p luôn thất bại với mã -230 | Cao | Đã xử lý |

## 11. Phase 4 - ứng dụng  (1 lỗi)

| Mã | Lỗi | Mức độ | Trạng thái |
| --- | --- | --- | --- |
| E34 | Chụp lỗi phải chờ 30 giây mới báo | Trung bình | Đã xử lý |

## 12. Phase 4 - AI  (7 lỗi)

| Mã | Lỗi | Mức độ | Trạng thái |
| --- | --- | --- | --- |
| E38 | INT8 phá độ chính xác toạ độ của Model 1 | Cao | Đã xử lý |
| E39 | Đánh số pad lệch 3 vị trí | Cao | Đã xử lý |
| E40 | Model 2 thu nhỏ ảnh khác với lúc huấn luyện | Cao | Đã xử lý |
| E41 | Model 2 báo NG cho pad sạch | Cao | Chưa xử lý |
| E35 | Box của pad lệch tại các đường nối tile | Trung bình | Đã xử lý |
| E36 | Box trong vùng chồng tile bị lệch lên khoảng 10 px | Thấp | Đã xử lý |
| E37 | Mọi box lệch lên trên và sang trái vài pixel | Thấp | Đã xử lý |

## 13. Phase 4 - vận hành  (4 lỗi)

| Mã | Lỗi | Mức độ | Trạng thái |
| --- | --- | --- | --- |
| E42 | Board mất nguồn nhiều lần trong lúc làm việc | Trung bình | Còn tồn đọng |
| E43 | Cổng COM ảo trả lại log cũ trong bộ đệm | Trung bình | Đã xử lý |
| E45 | Ghi trọng số vào NOR sai một bit | Trung bình | Đã xử lý |
| E44 | Mở cổng COM làm board tự chụp ảnh | Thấp | Đã xử lý |

## 14. Việc còn phải làm

| Mã | Vấn đề | Hướng xử lý |
| --- | --- | --- |
| E24 | Camera treo mà firmware không tự cứu được | Giới hạn 4 lần thử tự động rồi in hướng dẫn: rút CN18 và tắt nguồn 12 V khoảng 10 giây. |
| E41 | Model 2 báo NG cho pad sạch | Cần gán nhãn lại, huấn luyện lại, dò lại ngưỡng, và dựng tập kiểm tra chụp từ chính board bằng board_pad_crops.py. |
| E42 | Board mất nguồn nhiều lần trong lúc làm việc | Hướng xử lý triệt để là khởi động XIP từ NOR, chưa làm. |
