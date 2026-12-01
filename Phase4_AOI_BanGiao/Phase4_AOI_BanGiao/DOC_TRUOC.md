# AOI kiểm tra bond pad trên STM32N6570-DK — hướng dẫn nạp và chạy

**Cập nhật phần cứng 20/11/2026:** gói `Binary_AOI_Model2_20261102` đã được nạp/verify, tự boot từ NOR sau rút/cắm nguồn và chạy qua ảnh UART thử. CRC Model2=701CA5D3, ngưỡng72%, tìm21/21pad; model báo18GOOD/3NG trên ảnh đó. Giữ cả hai boot switch L. Xem `Binary_AOI_Model2_20261102/installation_record_20261120.json` và README gói để biết phạm vi kiểm thử; chưa phải đánh giá accuracy đầy đủ trên board.

**Cập nhật Model 2 ngày 02/11/2026:** source đã thay classifier mới và build offline. Dùng gói `Binary_AOI_Model2_20261102/README.md` và entry `NAP_AOI_MODEL2_MOI.bat` khi có board. Cần nạp cả application lẫn weights Model 2 mới tại 0x70700000. Xem `SourceCode/docs/MODEL2_INTEGRATION_20261102.md`. Bản mới **chưa kiểm chứng phần cứng**; các kết quả board cũ bên dưới không áp dụng tự động cho model mới.

**Bản UART mới:** xem `Binary_UART_ImageInjection/README.md` và
`SourceCode/docs/PAD_OVERLAY_FIX.md`. Gói mới có ROI tự căn hàng pad, khung
GOOD xanh/NG đỏ và application thường trú tại NOR 0x70100000. Khi chạy từ
flash, đặt **cả SW1/BOOT1 và SW2/BOOT0 ở L**. Các lệnh `NAP_VAO_NOR.bat`
dưới đây dùng gói cũ; bản UART mới dùng `NAP_UART_VAO_NOR.bat`.

Gói này chứa firmware đã build sẵn + toàn bộ mã nguồn. Nạp vào board là chạy được ngay, không cần build.

**Đã kiểm chứng trên phần cứng ngày 2026-09-25**: chụp 1080p 510 ms, Model 1 định vị 21/21 pad trong 254 ms, tự nhận field of view, Model 2 chạy 234 ms — tổng dưới 1 giây từ lúc bấm nút đến khi có kết quả.

---

## 1. Hệ thống này làm gì

Soi hàng bond pad trên die IC driver màn hình và chấm từng pad **đạt (GOOD)** hay **lỗi (NG)**.

Toàn bộ chạy trên board, không cần PC:

```
camera USB (HY-6110) trên cổng CN18
   → stream 1280×720 lên màn LCD để canh chỉnh
   → bấm USER1: chuyển sang 1920×1080, lấy một khung
   → giải mã JPEG bằng phần cứng → RGB888 trong PSRAM
   → cắt dải 1732×256 → xám → 3 tile
   → Model 1 (YOLOv8n INT8) ×3 trên NPU: tìm pad
   → hình học: dựng lưới, nhận FOV, đánh số 21 pad
   → Model 2 (MobileNetV2) trên NPU: chấm GOOD/NG từng pad
   → vẽ khung xanh/đỏ lên màn hình
```

Một die có hai field of view: **pad 1–21** và **pad 33–53**. Firmware tự nhận biết đang nhìn FOV nào dựa vào các pad giả và dấu in trên die.

## 2. Cần những gì

**Phần cứng**

- Board **STM32N6570-DK**
- Camera **HY-6110** USB UVC (VID:PID `0AC8:3420`) cắm vào **CN18**, kèm nguồn 12 V riêng của nó
- Cáp USB-C vào cổng **ST-LINK (CN6)** để nạp
- Kính hiển vi / ống kính đang gá camera

> Gói này chỉ chạy với **HY-6110**. Camera UVC khác sẽ không stream. Xem mục 8.

**Phần mềm** — chỉ cần một trong hai:

- [STM32CubeProgrammer](https://www.st.com/en/development-tools/stm32cubeprog.html) (nhẹ, đủ để nạp)
- hoặc **STM32CubeIDE** (đã bao gồm sẵn, cần nếu muốn build lại nguồn)

Script tự đi tìm công cụ, không cần thêm gì vào PATH.

## 3. Công tắc boot — đọc kỹ chỗ này

Trên STM32N6570-DK, **SW1 (BOOT1, công tắc DƯỚI)** chọn development khi ở H.
Để boot từ NOR, phải đặt **cả SW1/BOOT1 = L và SW2/BOOT0 = L**. Nếu SW1 ở L
nhưng SW2 ở H, board chọn serial boot thay vì chạy firmware trong NOR.

| SW1 | Chế độ | Dùng khi |
|---|---|---|
| **PHẢI** (phía chữ H) | development | Nạp NOR, hoặc nạp thẳng vào RAM |
| **TRÁI** (phía chữ L), đồng thời SW2 = L | boot from flash | Chạy cái đã ghi trong NOR |

> **Cập nhật 2026-10-07:** Đã kiểm chứng trực tiếp 2 lần riêng biệt bằng
> `STM32_Programmer_CLI -r32 0x70000000 64` trên board thật: gạt **PHẢI** thì
> đọc/ghi NOR qua ST-LINK thành công; gạt **TRÁI** báo lỗi
> "failed to read the requested memory content" cả 2 lần. Bảng trên đã sửa
> lại theo kết quả này — **ngược với bản ghi trước đó**. Nếu nghi ngờ, cứ
> đối chiếu lại bằng lệnh `-r32` ở trên trước khi tin theo ảnh
> `SourceCode/_htmresc/STM32N6570-DK_Dev_mode.png` /
> `..._Boot_from_flash.png`, vì ảnh có thể ứng với lô board khác.

Gạt sai chiều không hỏng gì cả, chỉ là board trông như chết. Xem mục 7.

## 4. Chạy thử nhanh nhất — nạp vào RAM

Cách này an toàn nhất để thử lần đầu: không đụng vào NOR, không rủi ro, 10 giây.

1. **SW1 sang PHẢI** (development)
2. Cắm cáp USB-C vào cổng ST-LINK, cắm camera vào CN18 và bật nguồn 12 V của nó
3. Nhấp đôi **`NAP_VAO_RAM.bat`**

Sau vài giây màn LCD sẽ hiện hình từ camera.

Firmware nằm trong SRAM nên **mất khi tắt nguồn**. Chạy lại file .bat là có lại.

## 5. Nạp thường trú — ghi vào NOR

Khi đã chắc board chạy tốt, ghi vào NOR để nó tự chạy mỗi lần cấp điện, không cần laptop.

1. **SW1 vẫn ở PHẢI** (chỉ ở chế độ này mới ghi được NOR)
2. Nhấp đôi **`NAP_VAO_NOR.bat`** — mất khoảng 40 giây, ghi 4 vùng:

   | Địa chỉ | Nội dung |
   |---|---|
   | `0x70000000` | FSBL của ST |
   | `0x70100000` | Firmware đã ký |
   | `0x70380000` | Trọng số Model 1 |
   | `0x70700000` | Trọng số Model 2 |

3. Cả 4 bước phải báo **"Download verified successfully"**. Thiếu một cái là chạy lại script.
4. **Gạt cả SW1 và SW2 sang TRÁI (L)**
5. **Rút cả hai cáp USB-C, chờ 15 giây, cắm lại**

> Bước 5 bắt buộc phải rút hẳn nguồn. Chỉ reset thôi thì **NPU sẽ treo ở lần suy luận đầu tiên** — preview vẫn chạy bình thường nhưng bấm USER1 là đứng. Đây là lỗi thật đã gặp, không phải cẩn thận thừa.

## 6. Dùng thế nào

**Trên board:** bấm **USER1** để chụp và giám định. Bấm lần nữa để về preview.

**Trên console** (COM của ST-LINK, **921600 8N1**):

| Phím | Tác dụng |
|---|---|
| `c` | Tương đương bấm USER1 |
| `1` / `2` | Ép FOV 1 (pad 1–21) hoặc FOV 2 (pad 33–53) |
| `0` | Quay lại tự động nhận FOV |
| `q` | Dừng stream — **gõ trước khi nạp lại** nếu camera đang chạy |
| `v` | Ngắt cấp nguồn CN18 rồi cấp lại, để hồi camera bị treo |

**Canh chỉnh quang học.** Firmware cắt một vùng ROI **cố định** giữa khung hình và vẽ khung vàng hướng dẫn lên preview. Việc của người vận hành là **xê dịch die cho hàng pad nằm gọn trong khung vàng đó** — không phải chỉnh firmware theo die. Zoom của kính phải để **1×**; zoom khác thì pad pitch sai và phần hình học sẽ không dựng được lưới.

**Đọc kết quả trên console:**

```
AOI: M1 dets/tile=8/10/10 merged=24 | lattice OK pitch=66 | present=21/21
AOI: FOV 1 = pads 1-21 (auto) | mark L=84 R=-100 -> 1
AOI: [FOV 1 pads 1-21] 21/21 located, Model 2 -> 0 NG   [M1 254ms + M2 234ms]
     M2 P(NG) % per pad (1..21): 18 28 11 18 24 46 ...  [thr 50%]
```

- `present=21/21` — Model 1 tìm đủ 21 pad. Ít hơn nghĩa là có pad thiếu, hoặc die đặt lệch khỏi ROI.
- `lattice OK` — dựng được lưới đều. `FAIL` thường là do zoom sai hoặc die nghiêng nhiều.
- Dòng `M2 P(NG) %` cho xác suất lỗi từng pad. Trên 50 % là NG. Đây là con số đáng nhìn hơn kết luận GOOD/NG, vì nó cho biết pad nào đang ở gần ranh giới.

## 7. Khi gặp sự cố

**Màn đen, console không in gì, nhưng nạp NOR báo verify thành công.**
Gần như chắc chắn là **SW1 sai chiều**. Boot ROM đang chạy và không thèm đọc NOR. Gạt SW1 sang phía ngược lại rồi rút điện cắm lại. Không hỏng gì, không phải ghi lại NOR.

**Preview chạy tốt nhưng bấm USER1 là đứng, console im.**
NPU treo. Nguyên nhân: sau khi CubeProgrammer đụng vào NOR mà chưa **cắt nguồn hoàn toàn**. Rút cả hai cáp USB-C 15 giây rồi cắm lại. Nếu đang chạy chế độ RAM thì nạp lại bằng `NAP_VAO_RAM.bat`.

**`Khong thay ST-LINK nao`.**
Cáp USB-C cắm nhầm cổng camera thay vì cổng ST-LINK (CN6); hoặc STM32CubeIDE / PuTTY đang giữ ST-LINK — đóng chúng lại.

**Script không tìm ra STM32_Programmer_CLI.exe.**
Chỉ đường dẫn tay:
```
powershell -ExecutionPolicy Bypass -File nap.ps1 -Mode ram -ProgrammerPath "C:\...\STM32_Programmer_CLI.exe"
```

**Camera enumerate rồi nhưng không ra hình.**
Gõ `v` trên console để ngắt/cấp lại nguồn CN18. Camera này tự cấp nguồn 12 V riêng, nên nếu vẫn không được thì phải **rút CN18 và tắt nguồn 12 V của camera** khoảng 10 giây — cắt VBUS từ board không reset được chip bridge của nó.

**Console phát lại mấy dòng cũ khi vừa mở cổng.** Bình thường, đó là bộ đệm của ST-LINK VCP. Bỏ qua ~100 ms đầu.

## 8. Giới hạn cần biết

**Chỉ chạy với camera HY-6110.** Độ phân giải, băng thông endpoint và ID của camera terminal đều là hằng số cố định trong mã. Cắm camera UVC khác sẽ không stream.

Có một bản khác (**Phase 5**) đã gỡ hết các hằng số đó và tự dò từ descriptor của camera, nhưng **chưa từng chạy trên phần cứng** nên không đưa vào gói này. Cần bản đó thì hỏi người gửi gói.

**Firmware chạy 100 % từ SRAM.** Kể cả khi boot from flash, FSBL cũng chỉ chép ảnh từ NOR vào SRAM rồi nhảy vào. Không có phần nào thực thi tại chỗ trên NOR.

**Firmware và trọng số phải khớp nhau.** Nếu build lại từ nguồn mà đổi model thì phải ghi lại cả trọng số, nếu không Model 1 sẽ trả về 0 detection mà không báo lỗi gì.

## 9. Build lại từ nguồn

Mã nguồn đầy đủ nằm trong **`SourceCode/`**.

Mở **`SourceCode/Application/STM32N6570-DK/STM32CubeIDE/.project`** bằng STM32CubeIDE, rồi build. Dự án dùng `-O2`, build sạch không cảnh báo nào ngoài vài cái sẵn có trong HAL của ST.

> Gói này **cố ý không kèm thư mục `Debug/`**. Makefile do CubeIDE sinh ra chứa **đường dẫn tuyệt đối**, nên chép sang máy khác là nó lặng lẽ biên dịch mã ở máy cũ. Cứ để CubeIDE tự sinh lại khi import.

Build xong, dùng `SourceCode/Tools/flash_app_to_nor.bat` để ký và nạp — nhưng **sửa đường dẫn công cụ ở đầu file trước**, nó đang trỏ vào máy của người build gói này.

Tài liệu kỹ thuật:

| File | Nội dung |
|---|---|
| `SourceCode/docs/PHASE4_FIRMWARE.md` | Kiến trúc, đường dữ liệu, chẩn đoán, các bản vá nằm trong mã của ST |
| `SourceCode/PHASE4_PLAN.md` | Nhật ký theo ngày: vì sao có từng thay đổi |
| `SourceCode/Application/STM32N6570-DK/AOI/HANDOFF.md` | Bàn giao chi tiết phần pipeline AOI |
| `SourceCode/Tools/README.md` | Các script phía máy tính |

## 10. Trong gói có gì

```
DOC_TRUOC.md          file này
NAP_VAO_RAM.bat       nạp vào SRAM, tạm thời — dùng cái này trước
NAP_VAO_NOR.bat       ghi vào NOR, thường trú
nap.ps1               phần việc thật của hai file .bat ở trên
Binary_DaBuild/       firmware đã build + trọng số NN + THONG_TIN.txt
SourceCode/           toàn bộ mã nguồn, mở bằng CubeIDE là build được
```
