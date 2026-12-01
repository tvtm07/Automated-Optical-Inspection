# Nạp ảnh PC vào STM32N6570-DK qua USART1

**Cập nhật ROI/khung pad:** xem [PAD_OVERLAY_FIX.md](PAD_OVERLAY_FIX.md).
Bản mới chọn tâm ROI theo dải pad trong ảnh và hiển thị toàn ảnh trên LCD;
Model 2 vẽ GOOD xanh lá, NG đỏ. Phần weights Model 1 bị lệch đã được sao lưu
và sửa tại NOR; các ghi nhận "NOR không ghi" dưới đây thuộc lượt kiểm tra cũ.

Firmware nhận một ảnh RGB888 1920 × 1080, đúng **6,220,800 byte**. Khi người
dùng bấm USER1, `Capture_Hires()` dừng preview, hiển thị `WAITING FOR PC IMAGE...`,
nhận ảnh rồi trả con trỏ cho `Inspect_Frame()`. Các bước crop strip → YOLOv8
3 tiles → `aoi_solve()` → classifier GOOD/NG vẫn đi theo pipeline hiện có.

## Mã nguồn

- `Application/STM32N6570-DK/Src/main.c`: toàn bộ `PC_*`, `Capture_Hires()`,
  quyền sở hữu UART, chặn log trong `_write()`, cấu hình FIFO USART1.
- `Application/STM32N6570-DK/Camera/aoi_lcd.c`: mảng ảnh PSRAM duy nhất.
- `Application/STM32N6570-DK/Camera/aoi_lcd.h`: tên tương thích cho camera.
- `Application/STM32N6570-DK/Camera/ux_host_video.c`: ngăn thread console
  đọc mất byte UART khi capture sở hữu cổng.
- `send_image.py`: script PC hoàn chỉnh; dùng pyserial và Pillow.

Không chỉ chép riêng thân `Capture_Hires()`: các helper `PC_*`, biến sở hữu
UART và thay đổi `_write()`/console RX cũng cần được giữ cùng nhau.

## Chạy trên PC

Mở terminal trong thư mục `SourceCode`:

```powershell
python -m pip install pyserial Pillow
python send_image.py --list-ports
python send_image.py anh_test.jpg --port COM4
```

Đóng PuTTY/TeraTerm hoặc terminal khác đang mở COM4 trước khi chạy. Script chờ
bắt tay tối đa 60 giây; bấm USER1 trong thời gian đó. Firmware cũng chờ SYNC tối
đa 60 giây sau USER1. Không cần camera HY-6110 để chạy nhận ảnh và AI.

Có thể bỏ `--port` nếu chỉ có một cổng được nhận diện là ST-LINK, hoặc đặt
`COM_PORT = "COM4"` trong script. Không tự chọn một cổng COM không rõ thiết bị.

Kích hoạt từ xa, khi board đang ở chế độ live:

```powershell
python send_image.py anh_test.jpg --port COM4 --trigger
```

`--trigger` gửi đúng một ký tự thường `c`, tương đương một lần bấm USER1.
USER1/c là nút chuyển trạng thái: nếu LCD đang giữ kết quả, lần bấm tiếp theo
chỉ trở về live; bấm thêm lần nữa mới bắt đầu nhận ảnh. Script không tự gửi
lặp `c`. Console chỉ nhận `c` thường để ký tự `C` trong `SYNC` không kích
hoạt nhầm nút. Nếu transfer lỗi hoặc bị Ctrl+C, đợi board thoát timeout rồi
chạy script và bấm USER1 lại; không tiếp tục một session dở dang.

Pillow áp dụng EXIF orientation, chuyển RGB rồi resize trực tiếp 1920 × 1080
bằng LANCZOS; ảnh khác tỷ lệ sẽ bị kéo giãn. Nên dùng ảnh gốc 16:9 để giữ đúng
hình học pad. Dữ liệu gửi là R,G,B xen kẽ, từng hàng từ góc trái trên; không
gửi header JPEG/BMP/PNG hoặc thứ tự BGR. Progress chỉ tăng sau ACK hợp lệ.

## Giao thức AOI1

UART: **921600 bps, 8 data bits, no parity, 1 stop bit**, không RTS/CTS và
không XON/XOFF. UART không có cơ chế tự sửa lỗi; ACK đơn thuần không chứng
minh nội dung đúng. Giao thức dùng CRC32 và số thứ tự để phát hiện lỗi và
không ghi lặp chunk khi mất ACK.

1. PC gửi 4 byte ASCII `SYNC` (không newline).
2. Board trả `ACK AOI1 6220800 4096\n`. PC chỉ khớp nguyên dòng này.
3. PC gửi từng packet có header 16 byte như dưới đây.
4. Board kiểm tra length/sequence/CRC32, copy payload đã hợp lệ vào PSRAM,
   rồi trả `ACK <seq>\n`. Nếu lỗi, drain có giới hạn rồi trả
   `ERR <expected_seq>\n`; PC gửi lại packet. Packet ngay trước đó được
   ACK lại nếu hợp lệ, không append lần thứ hai.
5. Sau đủ ảnh, PC gửi packet END, cùng header, `seq=1519`, `len=0`,
   `crc32=CRC32 toàn ảnh`. Board so sánh CRC, clean/invalidate D-cache rồi
   trả `DONE 1519\n`. Lúc đó ảnh đã được xác nhận; kết quả AI đến sau.

| Offset | Kích thước | Nội dung |
| --- | --- | --- |
| 0 | 4 | ASCII `AOI1` |
| 4 | 4 | Sequence uint32 little-endian, bắt đầu 0 |
| 8 | 4 | Payload length uint32 little-endian, tối đa 4096 |
| 12 | 4 | CRC32 payload uint32 little-endian |
| 16 | length | Raw RGB888 bytes |

CRC dùng CRC-32/ISO-HDLC: polynomial phản chiếu `0xEDB88320`, init/final XOR
`0xFFFFFFFF`, tương thích `zlib.crc32()`. Có 1518 chunk 4096 byte và chunk
cuối 3072 byte, tổng 1519 chunk. CRC toàn ảnh được tích lũy chỉ trên các
chunk mới được chấp nhận, theo đúng thứ tự.

Timeout payload board là 2 giây cho cả block; 4096 byte ở 8N1 mất khoảng
44.4 ms. PC chờ ACK tối đa 5 giây, mỗi packet tối đa 5 lần gửi. Board giới
hạn 20 lỗi liên tiếp, 15 giây chờ packet mới, và khoảng 300 giây cho session
(kiểm tra giữa các packet). SYNC lặp trước chunk đầu được trả lời lại nếu
mất ACK bắt tay. Sau DONE board dành cửa sổ 3 giây để trả lời lại END nếu
mất DONE; PC dùng timeout END 0.5 giây. Hết cửa sổ này mới chạy AI.

Không dùng `"ACK" in reply`, không chèn log vào dòng protocol, không xóa
buffer serial giữa các lần retry. Hết retry/timeout hoặc CRC toàn ảnh sai
thì hủy session; firmware trả NULL, bỏ qua AI và phục hồi LCD/UART.
Giao thức bảo đảm không đưa ảnh chưa hoàn tất vào AI; nhiễu kéo dài vẫn có
thể khiến phiên truyền thất bại. Script cũ gửi raw chunk không có header sẽ
không tương thích với AOI1.

Chỉ tính 8N1, thời gian lý thuyết cho payload là
`6220800 × 10 / 921600 = 67.5 giây`. Thực tế lâu hơn do header, ACK, USB VCP,
xử lý CRC và retry; đây không phải luồng video realtime.

## PSRAM, cache và phòng tránh HardFault

Mảng duy nhất trong `aoi_lcd.c`:

```c
uint8_t pc_hires_frame[1920U * 1080U * 3U]
    __attribute__((section(".psram_bss"), aligned(32)));
```

`aligned(32)` là căn **32 byte** cho cache line, cũng thỏa căn 32-bit.
Không đặt mảng 6.22 MB trên stack, không malloc từ heap nội nhỏ, và không
cấp thêm một buffer PC cùng kích thước khi buffer camera vẫn còn. Macro
`aoi_capture_rgb888` trong `aoi_lcd.h` trỏ tới cùng mảng để camera dùng lại
khi đổi nguồn ảnh sau này. Trong chế độ hiện tại không gọi camera hires
đồng thời với UART; pause preview không thay thế khóa quyền ghi cho mọi
producer tùy ý nếu sau này thêm đường capture khác.

Linker hiện có:

```ld
PSRAM (xrw) : ORIGIN = 0x91000000, LENGTH = 16M
/* Trong SECTIONS */
.psram_section (NOLOAD) :
{
  . = ALIGN(32);
  *(.psram_bss)
  /* Giữ các input .capture_bss có sẵn của project. */
  . = ALIGN(32);
} >PSRAM
```

Đây là đoạn giải thích vị trí, không thay toàn bộ linker bằng snippet này.
Board có 32 MiB PSRAM vật lý, nhưng project dành vùng `0x90000000` cho NPU;
ứng dụng chỉ được dùng cửa sổ `0x91000000..0x91FFFFFF`. Không tăng LENGTH hoặc
đặt địa chỉ cứng chồng vùng NPU để chữa lỗi tràn.

Map của lần kiểm tra liên kết:

| Thành phần | Giá trị |
| --- | --- |
| `pc_hires_frame` | `0x911E3400`, 6,220,800 byte, căn 32 byte |
| `.psram_section` | `0x91000000..0x91E3FFFF`, `0xE40000` = 14.25 MiB |
| Dư trong cửa sổ ứng dụng | `0x1C0000` = 1.75 MiB |
| Staging chunk nội | 4096 byte tĩnh, không trên stack AOI |

Section NOLOAD không được startup zero-fill trước khi khởi tạo XSPI.
Firmware chỉ đọc frame sau khi đã ghi đủ. `BSP_XSPI_RAM_Init(0)` và
`BSP_XSPI_RAM_EnableMemoryMappedMode(0)` phải thành công trước khi thread
capture/LCD/NPU đụng PSRAM; code đã kiểm tra hai giá trị trả về và dừng ở
`Error_Handler()` nếu lỗi. Kiểm tra MPU/RIF/quyền secure privileged phù hợp
với cửa sổ PSRAM đang dùng; không copy cấu hình MPU của board khác.

`HAL_UART_Receive()` polling ghi bằng CPU. Vì vậy cần clean các cache line
dirty để thiết bị khác đọc được, không chỉ invalidate. Sau xác nhận toàn
ảnh code gọi:

```c
SCB_CleanInvalidateDCache_by_Addr(pc_hires_frame, 6220800);
__DSB();
```

Địa chỉ và độ dài đều chia hết cho 32. Các buffer input/output và NPU cache
của hai model vẫn phải theo cơ chế cache của runtime hiện có; thao tác trên
frame không thay thế cache maintenance cho tensor trung gian. Nếu đổi sang
UART DMA, phải xem lại invalidate trước/sau DMA RX, vùng chia sẻ cache line
và quyền truy cập DMA tới PSRAM; không áp dụng máy móc quy tắc CPU ghi ở đây.

## ThreadX và UART

- `Capture_Hires()` chỉ chạy trong thread AOI, không trong ISR/callback USER1.
  Giữ ngắt timer HAL/ThreadX hoạt động để timeout và scheduler còn chạy.
- Chỉ tắt IRQ USART1 trong phiên, lưu rồi khôi phục trạng thái NVIC trước đó;
  không tắt toàn bộ ngắt suốt hơn một phút nhận ảnh.
- Dừng/cancel receive HAL đang hoạt động trước polling. Project hiện dùng
  console polling, không có UART RX DMA/IT cần tự rearm. Nếu thêm RX IT/DMA
  về sau, phải quản lý khởi động lại chúng sau khi capture nhả cổng.
- Tắt IRQ không ngăn một thread khác đọc `RDR`. Cờ
  `aoi_uart_injection_active` ngăn `video_uart_trigger_poll()` đọc mất byte;
  kiểm tra cờ và đọc RDR nằm trong critical section ngắn. Chỉ USART1 RX có
  một chủ sở hữu tại một thời điểm.
- `_write()` dùng mutex chờ log đang gửi xong, rồi bỏ log trong thời gian
  truyền. Protocol gọi `HAL_UART_Transmit()` trực tiếp với timeout hữu hạn.
  Mọi TX/RX bổ sung dùng USART1 cũng phải tôn trọng quyền sở hữu này.
- Đã bật FIFO qua `HAL_UARTEx_EnableFifoMode()`. `.project` có thêm linked
  source `stm32n6xx_hal_uart_ex.c`; refresh/rebuild trong CubeIDE để lấy file.
  Không chỉ bật RXNE interrupt khi chưa có handler tương ứng.
- Polling 921600 vẫn có thể overrun khi ISR ưu tiên cao chiếm CPU quá lâu;
  CRC/retry phát hiện hoặc hủy phiên. Nếu đo trên board thấy retry liên tục,
  đo latency ISR/USB host, kiểm tra đường VCP/baud thực tế, rồi cân nhắc DMA
  hoặc giảm baud đồng thời hai phía. Không tắt timer để ép polling chạy nhanh.

ST-LINK VCP dùng **CN6**, USART1 **PE5/PE6**; CN18 là USB host cho camera.
Nguồn đối chiếu: [ST UM3300](https://www.st.com/resource/en/user_manual/um3300-discovery-kit-with-stm32n657x0-mcu-stmicroelectronics.pdf),
[ST board data brief](https://www.st.com/resource/en/data_brief/stm32n6570-dk.pdf),
[CMSIS cache API](https://arm-software.github.io/CMSIS_6/latest/Core/group__Dcache__functions__m7.html).
Chữ ký API thực tế được kiểm tra bằng CMSIS/HAL đi kèm project Cortex-M55.

## Kiểm tra và giới hạn

```powershell
python -m unittest discover -s tests -v
python tools/build_uart_firmware.py
```

8 test host đã đạt: resize/chuyển RGB, trả lời bị chia nhỏ, chunk cuối ngắn,
CRC lỗi rồi retry, mất ACK không ghi lặp, mất DONE, ABORT, retry hữu hạn, và
truyền nguyên ảnh 6,220,800 byte. Các test này dùng board simulator Python,
không chạy HAL STM32 hoặc đo timing UART thật.

`build_uart_firmware.py` đã biên dịch sạch toàn bộ 493 đơn vị nguồn bằng GCC
13.3 Cortex-M55 và liên kết thành công. ELF/bin/map nằm trong
`.uart_validation/full/`. Script lấy cờ biên dịch từ cấu hình CubeIDE, sửa
đường dẫn source theo checkout hiện tại và không dùng object Debug cũ.
Có warning sẵn có trong AOI geometry, HAL DCMIPP và tiện ích PCI của USBX;
xem `full/compiler.log`. `validate_uart_build.py` vẫn là lựa chọn kiểm tra
incremental, không thay thế clean build khi đổi model/middleware.

Thử nghiệm trên board phát hiện source model không khớp pipeline. Đã khôi
phục nguyên bộ generated C/header YOLO 640×256 và classifier 128×128 từ ZIP
bàn giao gốc; xem [RESTORED_MODELS.md](../Model/RESTORED_MODELS.md). Firmware
kiểm tra kích thước và CHW flag trước khi ghi tile, bỏ qua AI nếu không khớp.

- Log lỗi USBX tham chiếu ba symbol debug không có trong allocator upstream:
  phần log mở rộng chỉ bật với `AOI_USBX_ALLOCATOR_DIAGNOSTICS`; log lỗi chuẩn
  vẫn còn. Chỉ bật macro đó khi allocator thực sự cung cấp các symbol.

Hàm kiểm tra fuse hiện mặc định chỉ đọc OTP
(`AOI_ALLOW_OTP_PROGRAMMING=0`), không tự ghi fuse khi chạy thử. Cả khởi tạo
NOR và PSRAM đều được kiểm tra giá trị trả về.

Đã thử trên STM32N6570-DK qua COM5 ngày 2026-10-30. Ảnh RGB888 6,220,800
byte truyền trong khoảng 70 giây. Board trả ERR khi cố ý gửi CRC sai và vẫn
nhận được ảnh khi gửi lại. Sau cold power cycle và nạp bản clean build,
Model 1 chạy 3 tile thành công trong 208 ms; ảnh gốc bị REJECTED vì không đủ
detections. Xem [biên bản phần cứng](UART_HARDWARE_TEST.md) cho các bước thử
và kết quả cuối. Firmware được nạp SRAM; NOR/weights và OTP không được ghi.
Mất nguồn thì cần nạp lại SRAM, hoặc build/sign/flash thường trú theo quy
trình bàn giao khi triển khai sau.
