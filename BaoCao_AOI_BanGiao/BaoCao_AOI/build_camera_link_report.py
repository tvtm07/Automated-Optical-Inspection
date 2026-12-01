# -*- coding: utf-8 -*-
"""Build docs/BaoCao_KetNoi_Camera_Board.docx - bao cao ky thuat (tieng Viet) ve
duong ket noi camera<->board, nguyen nhan crash, va vi sao truyen anh 1080p tu PC
sang board lai cham.

Cung phong cach trinh bay voi build_docs.py (Calibri / accent #0A5B66 / bang Light Grid).

  E:\\app\\python.exe docs/build_camera_link_report.py      (base env: python-docx 1.2.0)
"""
from __future__ import annotations

from pathlib import Path

HERE = Path(__file__).resolve().parent
REV = ("STM32N6570-DK \u2013 AOI kiểm tra bond-pad \u2013 báo cáo kỹ thuật ngày 2026-09-10 \u2013 "
       "trích từ AOI_Plan_updated.docx mục 2 (Hardware) và mục 14 (M6 firmware bring-up)")

CONTENT: list = [
    ("title", "Kết nối Camera \u2013 Board và vấn đề đường truyền ảnh"),
    ("meta", REV),
    ("p", "Báo cáo này giải thích: (1) camera và board đang giao tiếp bằng kết nối gì và tại sao "
          "đường này đang lỗi trên firmware AOI; (2) phương án dự phòng \u2013 PC truyền ảnh sang "
          "board \u2013 đang dùng phương thức gì và tại sao truyền ảnh 1080p lại chậm. "
          "Nguồn: tài liệu AOI_Plan_updated.docx, mục 2 và mục 14.",
     "ink2"),

    ("h1", 1, "Tóm tắt"),
    ("ul", [
        "Camera HY-6110 là webcam USB UVC \u2013 nó CHỈ xuất tín hiệu qua USB, không có ngõ ra "
        "CSI/MIPI hay parallel. Board STM32N6570-DK thì CÓ sẵn giao tiếp CSI/MIPI-CSI-2, nhưng "
        "camera này không dùng được. Vì vậy bắt buộc phải đi qua USB Host + UVC (MJPEG, 1080p).",
        "Đường camera \u2192 board trực tiếp (USB Host + UVC) ĐÃ CHẠY trong repo Phase 2 "
        "(Phase2_cam_connect_board), nhưng firmware AOI ở Phase 3 (Phase3_ObjectDetection_Pad) "
        "CHƯA có driver USB-Host UVC cho HY-6110 \u2013 việc port sang là một hạng mục tích hợp "
        "riêng, chưa làm.",
        "Trong lúc chờ, laptop đóng giả làm camera: PC lấy hình webcam rồi truyền sang board qua "
        "cổng COM ảo USB CDC-ACM (Tools/pc_send_webcam.py). Đây là đường dev tạm thời.",
        "Đường CDC-ACM này đang có bug chưa xử lý ('live-preview USB stall'): stream bắt đầu chạy "
        "rồi tụt xuống gần như đứng hẳn, khiến Model 2 chưa được chạy thử trên board. Đã xác định "
        "đây KHÔNG phải trần băng thông.",
    ]),

    ("h1", 2, "Phương án 1 \u2013 Camera nối trực tiếp vào board"),
    ("h2", "Kết nối gì"),
    ("table", ["Thuộc tính", "Giá trị"], [
        ["Chuẩn vật lý", "USB 2.0 High-Speed (480 Mbps). Camera HY-6110 KHÔNG có ngõ ra CSI/MIPI "
         "\u2013 board thì có CSI/MIPI-CSI-2, nhưng camera này không dùng được, nên buộc phải đi USB."],
        ["Class giao tiếp", "USB Video Class (UVC). Board đóng vai USB Host, camera là USB Device."],
        ["Định dạng ảnh", "MJPEG, 1080p (1920x1080). Mỗi lần bấm CAPTURE lấy 1 khung tĩnh."],
        ["Giải nén trên board", "Bộ giải mã JPEG phần cứng (HW JPEG decoder) \u2192 khung RGB nằm ở "
         "PSRAM \u2192 freeze lên LCD 800x480."],
        ["Camera", "HY-6110, VID:PID 0AC8:3420, MJPEG."],
    ]),
    ("p", "Vì sao không dùng CSI/MIPI: giao tiếp CSI/MIPI-CSI-2 là của BOARD (STM32N6570-DK hỗ trợ "
          "đầy đủ camera sensor nối thẳng). Nhưng HY-6110 là một webcam USB hoàn chỉnh, chỉ có ngõ "
          "USB. Nếu sau này thay bằng một image sensor có ngõ CSI (ví dụ các module OV/IMX) thì có "
          "thể nối thẳng vào cổng CSI và bỏ toàn bộ lớp USB \u2013 còn với HY-6110 hiện tại thì bắt "
          "buộc USB Host + UVC."),

    ("h2", "Tình trạng hiện tại"),
    ("p", "Firmware AOI (Phase3_ObjectDetection_Pad) chưa có driver USB-Host + UVC cho HY-6110. "
          "Repo Phase2_cam_connect_board đã có sẵn đường USB-host MJPEG capture chạy được; kế hoạch "
          "là một đợt sau sẽ port đường này vào firmware AOI để bỏ hẳn PC."),

    ("h2", "Các lỗi 'crash' đã gặp khi đưa firmware lên board (mục 14)"),
    ("p", "Các lỗi dưới đây gặp trong quá trình bring-up firmware M6 trên phần cứng thật. Đáng chú ý "
          "nhất là lỗi tràn stack làm bus-fault con NPU \u2013 không crash 'sạch' mà chỉ phá hỏng đủ "
          "trạng thái để lỗi ở lần inference kế tiếp.", "ink2"),
    ("table", ["Triệu chứng", "Nguyên nhân gốc", "Cách khắc phục"], [
        ["NPU bus-fault ở lần inference kế tiếp (BUSIF0/1 ERR, ATON IRQ assert). Không phải crash sạch.",
         "Tràn stack 16 KB: mảng detection-box theo tile + buffer geometry khai báo là biến local "
         "trong main(), cộng chuỗi gọi hàm sâu vài KB của aoi_geometry.c (aoi_fit_lattice).",
         "Đổi các buffer thành 'static'; nâng _Min_Stack_Size lên 24 KB."],
        ["Build tràn SRAM nội khoảng 584 KB; lỗi liên kết ec_copy_blob/ec_reloc.",
         "Blob trọng số Model 2 (network_cls_atonbuf.xSPI2.c, ~700 KB) build ở chế độ relative_mode "
         "mặc định \u2192 nhét vào .rodata (SRAM nội chỉ ~1 MB) thay vì NOR. Thiếu link "
         "Middlewares/stedgeai-lib/Npu/ll_aton/ecloader.c.",
         "Regenerate với .mpool thứ 2 trỏ absolute_mode NOR @ 0x70700000 (giống pattern của Model 1)."],
        ["App treo ngay từ đầu, không có ký tự UART nào.",
         "USB1 HS PHY cần HSE làm nguồn clock, nhưng project chạy hoàn toàn bằng HSI và chưa bật "
         "HSE \u2013 HAL_RCCEx_PeriphCLKConfig cho PHY âm thầm không tạo ra clock hợp lệ.",
         "Bật HSE làm oscillator thứ 2 (PLLState = NONE), không đụng đến system clock HSI đang có."],
        ["Thiết bị enumerate (Windows hiện cổng COM) nhưng không hoạt động.",
         "PCD init của USB1_OTG_HS chép từ code tham khảo nhưng không gọi HAL_PCD_Start() \u2013 "
         "thiết bị không bao giờ thực sự bắt đầu báo hiệu với host.",
         "Gọi HAL_PCD_Start() sau khi init."],
        ["Enumerate thành công nhưng USBD_CDC_ACM_Activate() không bao giờ chạy.",
         "ux_user.h thiếu UX_DEVICE_BIDIRECTIONAL_ENDPOINT_SUPPORT. Bulk IN (0x81) và bulk OUT (0x01) "
         "của CDC-ACM dùng chung endpoint NUMBER 1; thiếu define này thì USBX port gộp IN và OUT vào "
         "cùng một slot, tạo endpoint thứ hai âm thầm thất bại.",
         "Thêm define UX_DEVICE_BIDIRECTIONAL_ENDPOINT_SUPPORT vào ux_user.h."],
    ]),

    ("h1", 3, "Phương án 2 \u2013 PC truyền ảnh sang board (đường dev tạm thời)"),
    ("h2", "Truyền bằng phương thức gì"),
    ("code",
     "HY-6110  --(USB UVC)-->  PC  --(Tools/pc_send_webcam.py)-->  BOARD\n"
     "                                     qua USB CDC-ACM (cong COM ao)\n"
     "\n"
     "  - Board dong vai USB Device, tao 1 cong COM ao CDC-ACM (mot link duy nhat).\n"
     "  - PC lay hinh HY-6110 qua USB UVC roi day frame sang board qua cong COM ao do.\n"
     "  - Anh truyen o dang RGB THO, KHONG nen."),
    ("h2", "Giao thức wire (2 loại frame chung 1 link, phân biệt bằng 4-byte magic)"),
    ("table", ["Loại frame", "Kích thước", "Mục đích / luồng"], [
        ["Live preview", "640x360 RGB (~691 KB / frame)",
         "Stream liên tục, để vẽ khung căn chỉnh trên LCD."],
        ["Hi-res still", "1920x1080 RGB (~6.2 MB / frame)",
         "Gửi 1 lần mỗi khi bấm CAPTURE: board gửi 1 byte request ngược lại \u2192 PC dừng stream "
         "live, gửi 1 still, rồi chạy lại. Board tự crop ROI 1732x256 của riêng nó từ khung hi-res."],
    ]),

    ("h2", "Tại sao truyền 1080p lại chậm"),
    ("lead", "a) Bản thân dữ liệu quá lớn vì không nén",
     "1 khung 1920x1080 RGB = ~6.2 MB, so với MJPEG của phương án 1 chỉ ~200\u2013600 KB (nén ~10:1). "
     "CDC-ACM là class mô phỏng cổng serial, không phải đường tối ưu cho truyền ảnh \u2013 overhead "
     "theo từng packet bulk. Lần đo tốt nhất: ~0.78 s cho 1 still 1080p, đã chậm hơn nhiều so với "
     "đường UVC/MJPEG + giải nén phần cứng."),
    ("lead", "b) Bug chính (chưa fix) \u2013 'live-preview USB stall'",
     "Tài liệu ghi rõ đây KHÔNG phải trần băng thông: stream bắt đầu chạy (đôi khi capture "
     "round-trip thành công), rồi tụt xuống gần như đứng hẳn, và write() phía PC cuối cùng timeout "
     "KỂ CẢ khi hạ xuống 1 fps. Tức là có gì đó ngừng rút dữ liệu khỏi endpoint OUT."),
    ("table", ["Mục", "Nội dung"], [
        ["Giả thuyết đang test", "USBX chạy ở chế độ standalone (không RTOS); các máy trạng thái "
         "'_run' cho read/write ít được kiểm thử; memory pool usbx_mem_pool bị rò rỉ một ít sau mỗi "
         "transfer."],
        ["Cách kiểm chứng", "Đã nâng pool từ 24 KB \u2192 256 KB và chuyển sang PSRAM. Nếu việc này "
         "chỉ làm CHẬM thời điểm stall chứ không ngăn được \u2192 xác nhận là leak, và vẫn phải tìm "
         "đúng chỗ rò."],
        ["Hệ quả", "Model 2 chưa được chạy thử trên board (mục 10, M6): link PC\u2192board chưa đủ "
         "ổn định để chạy toàn bộ pipeline."],
    ]),

    ("h1", 4, "So sánh hai phương án"),
    ("table", ["", "Phương án 1 (camera \u2192 board)", "Phương án 2 (PC \u2192 board)"], [
        ["Link", "USB Host + UVC", "USB Device + CDC-ACM (cổng COM ảo)"],
        ["Dữ liệu truyền", "MJPEG nén, board giải nén bằng phần cứng", "RGB thô ~6.2 MB / khung 1080p"],
        ["Tốc độ 1 still 1080p", "Nhanh (đường video chuyên dụng + HW decode)", "~0.78 s lúc tốt nhất, rồi stall"],
        ["Trạng thái", "Chạy ở Phase 2; CHƯA port sang firmware AOI Phase 3", "Đang dùng tạm để dev; có bug stall chưa fix"],
        ["Lý do chậm / lỗi", "Chưa có driver ở Phase 3; các bug stack/SRAM/clock đã fix",
         "Ảnh không nén + nghi rò rỉ memory pool USBX standalone làm nghẽn endpoint OUT"],
    ]),

    ("h1", 5, "Kết luận và hướng đi"),
    ("ol", [
        "Kết nối đúng chính thức: camera HY-6110 \u2194 board qua USB Host + UVC (MJPEG 1080p), board "
        "giải nén JPEG bằng phần cứng. Không dùng CSI/MIPI vì camera không có ngõ đó.",
        "Đường PC \u2192 board (CDC-ACM) chỉ là giả lập camera để test 2 model trong khi chờ driver "
        "USB-host. Nó chậm vì truyền RGB không nén và đang bị nghẽn endpoint OUT (nghi rò rỉ memory "
        "pool USBX standalone) \u2013 cần tìm đúng chỗ rò rồi vá.",
        "Hướng đi cuối cùng: port đường USB-host MJPEG của repo Phase2_cam_connect_board vào "
        "firmware AOI, bỏ hẳn PC. Trước đó cần làm xong boot XIP-from-NOR cho bản thân app.",
    ]),
]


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
            par.paragraph_format.space_before = Pt(4)
            par.paragraph_format.space_after = Pt(10)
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

    out = HERE / "BaoCao_KetNoi_Camera_Board.docx"
    doc.save(out)
    return out


if __name__ == "__main__":
    print("wrote", emit_docx(CONTENT))
