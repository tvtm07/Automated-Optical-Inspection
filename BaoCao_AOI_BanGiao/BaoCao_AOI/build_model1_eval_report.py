"""Báo cáo Word: đánh giá Model 1 (YOLOv8n phát hiện pad).

    python docs/build_model1_eval_report.py
    -> docs/BaoCao_DanhGia_Model1.docx

Số liệu và hình đọc thẳng từ evaluation/results/model1/ (do
evaluation/run_model1_eval.py sinh ra). Cùng chốt an toàn như các báo cáo khác:
nếu file .docx đã tồn tại (bản chính, có thể đã sửa tay trong Word) thì không
ghi đè mà ghi vào docs/generated/.
"""
from __future__ import annotations

import datetime
import json
import re
from pathlib import Path

import numpy as np
import pandas as pd
from docx import Document
from docx.enum.table import WD_TABLE_ALIGNMENT
from docx.enum.text import WD_ALIGN_PARAGRAPH
from docx.oxml import OxmlElement
from docx.oxml.ns import qn
from docx.shared import Cm, Pt, RGBColor

HERE = Path(__file__).resolve().parent
M1 = HERE.parent / "evaluation" / "results" / "model1"
NAME = "BaoCao_DanhGia_Model1.docx"

ACCENT = RGBColor(0x0A, 0x5B, 0x66)
INK2 = RGBColor(0x46, 0x52, 0x5D)
HL = "E2EFF0"
CODE_BG = "F2F4F3"
BOARD = "INT8 + DFL float"


# ---------------------------------------------------------------------------
# dữ liệu
# ---------------------------------------------------------------------------
def csv(name):
    return pd.read_csv(M1 / f"{name}.csv", index_col=0, encoding="utf-8-sig")


met = json.loads((M1 / "metrics.json").read_text(encoding="utf-8"))
var, vt, groups = csv("summary_variants"), csv("val_vs_test"), csv("groups")
sw, loc, sep, calib = csv("threshold_sweep"), csv("localization"), csv("separability"), csv("calibration")
hs = met["history"]
b, f, q = var.loc[BOARD], var.loc["float"], var.loc["INT8"]
n_tiles, n_pads = met["n_test_tiles"], met["n_test_pads"]
knn, sil = float(sep.iloc[1, 0]), float(sep.iloc[0, 0])
fp_edge = int(groups.loc["pad bị cắt ở mép tile", "FP"])


def vn(x: float, d: int = 3) -> str:
    return f"{x:.{d}f}".replace(".", ",")


# ---------------------------------------------------------------------------
# helpers định dạng (giống build_model2_eval_report.py)
# ---------------------------------------------------------------------------
def add_runs(par, text: str, size=None, color=None, italic=False):
    for i, chunk in enumerate(re.split(r"\*\*(.+?)\*\*", text)):
        if not chunk:
            continue
        r = par.add_run(chunk)
        r.bold = i % 2 == 1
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


def shade(el, hex_fill):
    pr = el.get_or_add_tcPr() if el.tag.endswith("}tc") else el.get_or_add_pPr()
    shd = OxmlElement("w:shd")
    shd.set(qn("w:val"), "clear")
    shd.set(qn("w:color"), "auto")
    shd.set(qn("w:fill"), hex_fill)
    pr.append(shd)


def is_num(v) -> bool:
    return isinstance(v, (int, float, np.integer, np.floating)) and not isinstance(v, bool)


def fmt(v, digits=3):
    if isinstance(v, (int, np.integer)):
        return f"{int(v):,}".replace(",", ".")
    if isinstance(v, (float, np.floating)):
        return "" if pd.isna(v) else vn(float(v), digits)
    return str(v)


def table(doc, df: pd.DataFrame, digits=3, hl_rows=(), first_col="", widths=None, col_digits=None):
    cols = list(df.columns)
    tb = doc.add_table(rows=1, cols=len(cols) + 1)
    tb.style = "Light Grid Accent 1"
    tb.alignment = WD_TABLE_ALIGNMENT.CENTER
    trpr = tb.rows[0]._tr.get_or_add_trPr()
    th = OxmlElement("w:tblHeader")
    th.set(qn("w:val"), "true")
    trpr.append(th)
    for i, h in enumerate([first_col or (df.index.name or "")] + cols):
        c = tb.rows[0].cells[i]
        c.text = ""
        r = c.paragraphs[0].add_run(str(h))
        r.bold = True
        r.font.size = Pt(9)
    for k, idx in enumerate(df.index):
        cells = tb.add_row().cells
        vals = [idx] + [df[c].iloc[k] for c in cols]            # theo cột: giữ kiểu số nguyên
        for i, v in enumerate(vals):
            p = cells[i].paragraphs[0]
            d = (col_digits or {}).get(cols[i - 1], digits) if i > 0 else digits
            r = p.add_run(fmt(v, d))
            r.font.size = Pt(9)
            if i > 0 and is_num(v):
                p.alignment = WD_ALIGN_PARAGRAPH.RIGHT
            if idx in hl_rows:
                shade(cells[i]._tc, HL)
                r.bold = True
    if widths:
        for row in tb.rows:
            for c, w in zip(row.cells, widths):
                c.width = Cm(w)
    # giữ cả bảng trên một trang (bảng ở đây đều ngắn): mọi hàng trừ hàng cuối "dính" hàng sau
    for row in tb.rows[:-1]:
        for c in row.cells:
            for p in c.paragraphs:
                p.paragraph_format.keep_with_next = True
    doc.add_paragraph().paragraph_format.space_after = Pt(2)


def figure(doc, name, caption, width_cm=16.5):
    p = doc.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p.paragraph_format.keep_with_next = True
    p.paragraph_format.space_after = Pt(2)
    p.add_run().add_picture(str(M1 / name), width=Cm(width_cm))
    para(doc, caption, size=9, color=INK2, after=10)


def code(doc, lines):
    for line in lines:
        p = doc.add_paragraph()
        r = p.add_run(line if line else " ")
        r.font.name = "Consolas"
        r._element.get_or_add_rPr().get_or_add_rFonts().set(qn("w:eastAsia"), "Consolas")
        r.font.size = Pt(8.5)
        pf = p.paragraph_format
        pf.space_after = pf.space_before = Pt(0)
        pf.left_indent = Cm(0.3)
        shade(p._p, CODE_BG)
    doc.add_paragraph().paragraph_format.space_after = Pt(2)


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
    page_number_footer(sec, "Đánh giá Model 1")
    st = doc.styles["Normal"]
    st.font.name = "Calibri"
    st.font.size = Pt(10.5)
    for sname, size in (("Heading 1", 15), ("Heading 2", 12), ("Title", 24)):
        s = doc.styles[sname]
        s.font.name = "Calibri"
        s.font.size = Pt(size)
        s.font.color.rgb = ACCENT if sname != "Title" else RGBColor(0x13, 0x17, 0x1C)

    # ----- mở đầu -----
    doc.add_paragraph("Đánh giá Model 1 – YOLOv8n phát hiện pad", style="Title")
    para(doc, "AOI bond-pad · Model 1 · YOLOv8n, 1 lớp 'pad' · đầu vào tile xám 640×256 · "
              f"ngày {datetime.date.today():%Y-%m-%d} · số liệu: evaluation/results/model1",
         size=9, color=INK2, italic=True, after=10)
    para(doc, f"Model 1 là bộ **phát hiện** một lớp: nó tìm mọi pad trong tile và trả về box. Báo cáo so sánh ba biến thể trên "
              f"cùng **{n_tiles} tile test ({n_pads} pad gán tay)** chưa từng dùng để huấn luyện: bản **float**, bản **INT8** nén "
              f"toàn bộ, và bản **INT8 + DFL float** đang chạy trên board (thân mạng INT8, riêng phần giải mã toạ độ giữ float). "
              "Điểm vận hành giống firmware: confidence ≥ 0,35, NMS IoU 0,40; một box được tính là đúng khi IoU với nhãn tay ≥ 0,5.")
    para(doc, "Vì là bộ phát hiện nên thước đo khác Model 2: không có accuracy hay Top-1/Top-5 mà dùng **precision** (bao nhiêu "
              "box là pad thật), **recall** (bao nhiêu pad được tìm thấy), **AP50** (diện tích dưới đường precision-recall ở IoU 0,5) "
              "và **AP50-95** (trung bình AP ở IoU 0,5 đến 0,95, đo độ khít của box). Với trạm AOI, độ khít của box quan trọng không "
              "kém việc tìm thấy pad, vì box được vẽ lên LCD và dùng để cắt ảnh cho Model 2.", size=10)

    key = pd.DataFrame({
        "giá trị": [float(b["recall"]), float(b["precision"]), float(b["AP50"]), float(b["AP50-95"]),
                    float(b["sd tâm x (px)"]), float(b["mean IoU"])],
        "ý nghĩa": [f"{int(b['FN'])}/{n_pads} pad bị bỏ sót",
                    f"{int(b['FP'])} box thừa – đều là lát pad bị cắt ở mép tile",
                    "gần như tuyệt đối", f"độ khít box; float {vn(float(f['AP50-95']))}, INT8 thuần {vn(float(q['AP50-95']))}",
                    f"sai số tâm box (px); INT8 thuần {vn(float(q['sd tâm x (px)']), 2)} px",
                    "độ trùng trung bình giữa box và nhãn tay"],
    }, index=pd.Index(["Recall", "Precision", "AP50", "AP50-95", "Độ lệch tâm x (sd)", "Mean IoU"],
                      name="chỉ số (bản board, test)"))
    table(doc, key, hl_rows=("AP50-95",), widths=(4.2, 2.2, 10.1))

    # ----- 1. kết luận -----
    doc.add_heading("1.  Kết luận", level=1)
    for v in [
        f"**Việc tìm pad đã được giải quyết.** Recall {vn(float(b['recall']))} ở cả ba biến thể: không pad nào trong {n_pads} pad "
        f"test bị bỏ sót; AP50 ≈ {vn(float(b['AP50']))}. Theo lịch sử huấn luyện, mAP50 trên val chạm trần 0,995 ngay từ "
        f"epoch 8; các epoch sau chỉ làm box khít hơn.",
        f"**{int(b['FP'])} box \"sai\" đều là lát pad bị cắt ở mép tile**, rộng trung vị 23 px trong khi một pad rộng khoảng 50 px. "
        "Người gán nhãn không khoanh những lát quá hẹp này, còn model vẫn nhận ra chúng là pad. Với pad nguyên, precision là "
        "1,000. Trong firmware, box chạm mép trong của tile bị hạ điểm khi ghép tile, và vùng chồng 94 px bảo đảm tile bên cạnh "
        "thấy pad trọn vẹn, nên các box này không ảnh hưởng tới kết quả.",
        f"**Điểm yếu thật nằm ở vị trí box khi nén INT8 toàn bộ.** Bản INT8 thuần có AP50-95 {vn(float(q['AP50-95']))} (float "
        f"{vn(float(f['AP50-95']))}), sai số tâm {vn(float(q['sd tâm x (px)']), 2)} px (float {vn(float(f['sd tâm x (px)']), 2)} px), "
        f"sai số bề rộng {vn(float(q['sd rộng (px)']), 2)} px (float {vn(float(f['sd rộng (px)']), 2)} px); confidence của nó còn bị "
        f"chặn trần đúng 0,500. Bản trên board giữ phần giải mã DFL ở float nên lấy lại gần hết: AP50-95 "
        f"{vn(float(b['AP50-95']))}, tâm {vn(float(b['sd tâm x (px)']), 2)} px, rộng {vn(float(b['sd rộng (px)']), 2)} px.",
        f"**Trong không gian đặc trưng, pad và nền tách rõ.** Phân loại theo 5 láng giềng gần nhất đạt {vn(knn)}. Silhouette chỉ "
        f"{vn(sil, 2)} vì \"nền\" gồm nhiều thứ khác nhau (mặt die, dây bond, chữ in) nên tạo thành nhiều cụm rời. Các box sai nằm "
        "sát cụm pad, khớp với việc chúng là pad thật bị cắt.",
        f"**Huấn luyện ổn định, model sẵn sàng.** Checkpoint tốt nhất ở epoch {hs['best_epoch']}, dừng sớm ở epoch "
        f"{hs['epochs_run']}; val và test gần như trùng nhau (AP50-95 {vn(float(vt.loc['AP50-95', 'validation']))} và "
        f"{vn(float(vt.loc['AP50-95', 'test']))}). Pad thật có confidence 0,80–0,95, nên ngưỡng 0,35 nằm trên vùng phẳng của "
        "đường F1: dời ngưỡng trong khoảng 0,3–0,7 không làm mất pad nào trên tập test.",
    ]:
        para(doc, v, style="List Number", after=5)

    doc.add_heading("Việc nên làm", level=2)
    for t in [
        "Giữ bản **INT8 + DFL float**; không quay lại bản INT8 thuần (box lệch gấp 3,5 lần, confidence mất khả năng xếp hạng).",
        "Muốn con số precision phản ánh đúng thực tế: gán nhãn cả lát pad ở mép tile, hoặc bỏ qua box chạm mép khi chấm điểm "
        "(firmware vốn đã xử lý chúng khi ghép tile).",
        "Tập test là ảnh Phase 3 chụp qua máy tính. Trên ảnh chụp bằng camera của board, độ phân tán tâm box quanh đường thẳng của "
        "hàng pad đã đo được là 0,91 px. Khi đổi điều kiện chiếu sáng hoặc ống kính, nên đo lại bằng cùng cách đó.",
        "Ngưỡng 0,35 được chọn qua thử nghiệm trên phần cứng; nếu thấy box rác trên board thì còn dư địa nâng lên tới 0,6–0,7 mà "
        "không mất pad (trên tập test).",
    ]:
        para(doc, t, style="List Bullet", after=4)

    # ----- 2. không gian đặc trưng -----
    doc.add_heading("2.  Dữ liệu trong không gian đặc trưng", level=1)
    para(doc, "Model 1 không có một vector \"trước lớp classifier\" như Model 2, vì nó dự đoán trên từng ô của feature map. Tương "
              "đương gần nhất là: lấy ba feature map đầu ra của phần neck (P3, P4, P5; stride 8, 16, 32; 64 + 128 + 256 kênh), rồi "
              "tính trung bình trong từng vùng box, được **vector 448 chiều cho mỗi vùng ảnh**. Các vùng gồm: pad được phát hiện, "
              "pad bị bỏ sót (không có trên tập test), box phát hiện sai, và vùng nền lấy ngẫu nhiên không chạm pad nào. "
              "Embedding lấy từ bản float.")
    figure(doc, "01_embedding_2d.png",
           "**Hình 1.** Pad (xanh dương) và nền (vàng) nằm ở hai phía tách biệt trên cả t-SNE và UMAP; nền chia thành nhiều cụm vì "
           "gồm nhiều loại bề mặt. Box phát hiện sai (xanh ngọc) nằm sát cụm pad: chúng là pad thật bị cắt ở mép tile.")
    figure(doc, "02_embedding_tsne_3d.png", "**Hình 2.** t-SNE 3 chiều, cùng kết luận.", width_cm=9.0)
    doc.add_heading("Độ tách pad / nền, đo bằng số", level=2)
    sep_show = sep.copy()
    sep_show.index = pd.Index(["silhouette (−1…1)", "5-NN accuracy, 5-fold"], name="chỉ số")
    table(doc, sep_show, widths=(6, 3.5))
    counts = csv("embedding_counts")
    counts["số vùng"] = counts["số vùng"].astype(int)
    table(doc, counts, first_col="nhóm vùng ảnh", widths=(6, 3.5))
    para(doc, f"**5-NN {vn(knn)}**: gần như mọi vùng pad đều nằm giữa các vùng pad khác, nên việc phân biệt pad với nền là dễ đối "
              "với model. Điều này khớp với recall 1,000. Box phát hiện sai được loại khỏi phép đo này vì chúng thực chất là pad.")

    # ----- 3. tốt / xấu -----
    doc.add_heading("3.  Model tốt hay xấu đến đâu", level=1)
    para(doc, "Chỉ có một lớp nên **Top-1/Top-5 không áp dụng**. Confusion matrix của bộ phát hiện có dạng khác: hàng \"nền\" chỉ "
              "đếm được số box thừa (FP), còn số vùng nền được bỏ qua đúng là vô hạn nên ô đó để trống.")
    figure(doc, "03_confusion_matrix.png",
           f"**Hình 3.** Bản board, ngưỡng 0,35: {int(b['TP'])} pad được tìm thấy, 0 pad bị bỏ sót, {int(b['FP'])} box thừa "
           f"({int(b['FP']) / (int(b['TP']) + int(b['FP'])) * 100:.1f}% số box).", width_cm=8.5)
    figure(doc, "04_pr_f1.png",
           "**Hình 4.** Trái: đường precision-recall ở IoU 0,5 (phóng to vùng 0,9–1,0); bản float và bản board gần như trùng nhau. "
           "Phải: F1 theo ngưỡng confidence. Bản float và bản board phẳng từ 0,3 tới 0,85, còn bản INT8 thuần rơi về 0 ở ngưỡng 0,5, "
           "vì mọi box của nó đều có confidence đúng 0,500.")

    doc.add_heading("Ba biến thể trên cùng tập test", level=2)
    vshow = var[["AP50", "AP50-95", "precision", "recall", "F1", "TP", "FP", "FN", "mean IoU", "sd tâm x (px)", "sd rộng (px)"]].copy()
    vshow.columns = ["AP50", "AP50-95", "P", "R", "F1", "TP", "FP", "FN", "IoU TB", "sd tâm (px)", "sd rộng (px)"]
    vshow.index.name = "biến thể"
    table(doc, vshow, hl_rows=(BOARD,), col_digits={"sd tâm (px)": 2, "sd rộng (px)": 2},
          widths=(3.3,) + (1.2,) * 8 + (1.4, 1.4, 1.4))
    para(doc, "Ba biến thể tìm pad giống hệt nhau (cùng TP, FN); khác biệt nằm ở AP50-95 và sai số vị trí, tức là ở độ khít của box.")

    doc.add_heading("Theo nhóm pad (nhóm yếu nhất ở trên)", level=2)
    gshow = groups.copy()
    for c in ("số pad", "FP", "FN"):
        gshow[c] = gshow[c].astype(int)
    table(doc, gshow, hl_rows=("pad bị cắt ở mép tile",))
    para(doc, "Tương tự bảng \"theo lớp\" của Model 2 nhưng chia theo vị trí pad. Mọi box thừa đều rơi vào nhóm pad bị cắt ở mép "
              "tile; độ khít của box (IoU trung bình) ở hai nhóm như nhau.")

    doc.add_heading("Validation và test (bản board)", level=2)
    vt_show = vt.copy()
    vt_show.index.name = "metric"
    table(doc, vt_show, widths=(5, 3, 3), col_digits={})
    para(doc, "Tập val đã được dùng để chọn checkpoint lúc huấn luyện nên tập test mới là thước đo khách quan. Hai tập cho kết quả "
              "gần như trùng nhau, không có dấu hiệu model chỉ khớp với tập val.")

    doc.add_heading("Quét ngưỡng confidence (bản board, test)", level=2)
    sws = sw.copy()
    for c in ("TP", "FP", "FN"):
        sws[c] = sws[c].astype(int)
    sws.index = [vn(t, 2) + (" (firmware)" if abs(t - 0.35) < 1e-9 else "") for t in sws.index]
    sws.index.name = "ngưỡng"
    table(doc, sws, hl_rows=("0,35 (firmware)",))
    para(doc, "Recall giữ 1,000 trên toàn dải; nâng ngưỡng chỉ bớt dần các lát pad ở mép (41 → 25 box thừa ở ngưỡng 0,7).")
    figure(doc, "09_examples.png",
           "**Hình 5.** Hai tile có nhiều lỗi nhất: mỗi tile chỉ có 2 box \"sai\", đều là lát pad bị cắt ở mép trái và mép phải. "
           "Mọi pad nguyên đều được khoanh đúng.")

    # ----- 4. vị trí box -----
    doc.add_heading("4.  Độ chính xác vị trí box", level=1)
    para(doc, "Box của Model 1 được vẽ lên LCD và dùng để cắt ảnh pad cho Model 2, nên một box lệch vài pixel là thấy ngay bằng mắt "
              "(1 px trên LCD bằng 2,2 px ảnh). Đo trên các pad nguyên đã ghép đúng với nhãn tay:")
    figure(doc, "05_localization.png",
           "**Hình 6.** Phân bố sai số tâm x và bề rộng. Bản board (xanh ngọc) trùng với bản float (xanh dương). Bản INT8 thuần "
           "(cam) trải rộng gấp 3 lần; riêng sai số bề rộng có dạng răng lược, dấu vết trực tiếp của bước lượng tử INT8 trong "
           "phần giải mã DFL.")
    lshow = loc.copy()
    lshow["số pad"] = lshow["số pad"].astype(int)
    table(doc, lshow, digits=2, hl_rows=(BOARD,))
    para(doc, "YOLOv8 tính mỗi cạnh box bằng kỳ vọng của một phân bố 16 mức (DFL). Nén INT8 làm phẳng phân bố này nên kỳ vọng bị "
              "trôi. Bước kiểm định cũ không phát hiện được vì chỉ hỏi \"có tìm thấy pad không\" (recall vẫn 1,000). Giữ riêng phần "
              "giải mã DFL ở float khôi phục độ khít của box, đổi lại chậm thêm 34 ms trên board.")

    # ----- 5. hoàn thiện / ổn định -----
    doc.add_heading("5.  Mức độ hoàn thiện và ổn định", level=1)
    para(doc, f"Khác Model 2, lịch sử huấn luyện gốc của Model 1 được Ultralytics lưu lại (results.csv): {hs['epochs_run']} epoch, "
              f"khoảng {hs['minutes']:.0f} phút trên GPU Colab, dừng sớm vì {hs['epochs_run'] - hs['best_epoch']} epoch liền không tốt "
              f"hơn. Checkpoint được chọn theo chỉ số của Ultralytics: 0,1 × mAP50 + 0,9 × mAP50-95.")
    figure(doc, "06_learning_curves.png",
           "**Hình 7.** Ba thành phần loss, train và validation. Cls loss (có pad hay không) giảm về sàn chỉ sau khoảng 10 epoch. "
           "Box loss và DFL loss (độ khít của box) còn giảm chậm tới cuối. Val loss không đi lên, tức không có overfitting đáng kể; "
           "val box loss dao động nhiều hơn train vì tập val nhỏ (174 tile).")
    figure(doc, "07_validation_metrics.png",
           f"**Hình 8.** Precision, recall và mAP50 trên val đã chạm trần gần như từ đầu (mAP50 = 0,995 từ epoch 8). Chỉ mAP50-95 "
           f"còn tăng, từ {vn(hs['ep1_mAP50_95'], 2)} ở epoch 1 lên {vn(hs['best_mAP50_95'])} ở epoch {hs['best_epoch']}: huấn luyện "
           "dài hơn chỉ phục vụ độ khít của box.")
    doc.add_heading("Calibration của confidence", level=2)
    figure(doc, "08_calibration.png",
           f"**Hình 9.** Confidence không phải xác suất: pad thật tập trung ở 0,80–0,95, còn mọi box dưới 0,8 đều là lát pad ở mép. "
           f"Đường tin cậy vì thế có dạng bậc thang (ECE {vn(met['ECE'])}). Với bộ phát hiện, điều cần là hai nhóm tách nhau, "
           "và ở đây chúng tách rất rõ (trục dọc hình dưới là thang log).", width_cm=9.0)

    # ----- 6. code -----
    doc.add_heading("6.  Code và cách chạy lại", level=1)
    para(doc, "Nằm trong E:\\Stm32n6570_AOI_project\\Phase3_ML_training\\evaluation\\. Chạy bằng môi trường E:\\app\\envs\\ai_env "
              "(đã cài thêm onnxruntime, onnx).")
    files = pd.DataFrame({"nội dung": [
        "Đánh giá Model 1: suy luận 3 biến thể ONNX, ghép box với nhãn tay, AP50 / AP50-95, sai số vị trí, embedding từ feature "
        "map P3/P4/P5, learning curves từ results.csv, calibration, ví dụ lỗi.",
        "Thư viện chung (dùng lại phần style, giảm chiều t-SNE/UMAP/PCA, vẽ embedding).",
        "Sinh ra báo cáo Word này từ evaluation/results/model1/."]},
        index=pd.Index(["run_model1_eval.py", "mobilenetv2_eval.py", "docs/build_model1_eval_report.py"], name="file"))
    table(doc, files, widths=(5.2, 11.3))
    code(doc, [
        "cd E:\\Stm32n6570_AOI_project\\Phase3_ML_training",
        "E:\\app\\envs\\ai_env\\python.exe evaluation\\run_model1_eval.py   # ~2 phút",
        "python docs\\build_model1_eval_report.py                         # báo cáo Word",
    ])

    # ----- 7. giới hạn -----
    doc.add_heading("7.  Giới hạn của đánh giá", level=1)
    for t in [
        "Suy luận chạy bằng onnxruntime trên PC, không chạy trên NPU của board; số học INT8 trên NPU có thể lệch nhẹ. Trên board, "
        "độ khít của box đã được đo riêng bằng ảnh chụp thật (0,91 px).",
        "Tập test là tile cắt từ ảnh Phase 3 chụp qua máy tính, chưa phải ảnh từ camera trên board.",
        "Lát pad ở mép tile không được gán nhãn nên bị tính là box thừa; precision thực tế với pad nguyên là 1,000.",
        "Chỉ số trong lịch sử huấn luyện do Ultralytics tính (conf 0,001, NMS 0,7) nên không so thẳng được với bảng của báo cáo này "
        "(conf 0,35, NMS 0,4 như firmware).",
    ]:
        para(doc, t, style="List Bullet", after=4)

    return save_guarded(doc, NAME)


if __name__ == "__main__":
    print("wrote", build())
