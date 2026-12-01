"""Báo cáo Word: đánh giá Model 2 (MobileNetV2 GOOD / NG).

    python docs/build_model2_eval_report.py
    -> docs/BaoCao_DanhGia_Model2.docx

Số liệu và hình đọc thẳng từ evaluation/results/ (do evaluation/run_model2_eval.py
và evaluation/demo_synthetic.py sinh ra), nên chạy lại hai script đó rồi chạy file
này là báo cáo cập nhật theo. Cùng chốt an toàn như các báo cáo khác: nếu file
.docx đã tồn tại (bản chính, có thể đã sửa tay trong Word) thì không ghi đè mà
ghi vào docs/generated/.
"""
from __future__ import annotations

import datetime
import json
import re
from pathlib import Path

import numpy as np
import pandas as pd
from docx import Document
from docx.enum.section import WD_SECTION
from docx.enum.table import WD_TABLE_ALIGNMENT
from docx.enum.text import WD_ALIGN_PARAGRAPH
from docx.oxml import OxmlElement
from docx.oxml.ns import qn
from docx.shared import Cm, Pt, RGBColor

HERE = Path(__file__).resolve().parent
RES = HERE.parent / "evaluation" / "results"
M2, DEMO = RES / "model2", RES / "demo"
NAME = "BaoCao_DanhGia_Model2.docx"

ACCENT = RGBColor(0x0A, 0x5B, 0x66)
INK2 = RGBColor(0x46, 0x52, 0x5D)
HL = "E2EFF0"          # nền hàng được nhấn trong bảng
CODE_BG = "F2F4F3"


# ---------------------------------------------------------------------------
# dữ liệu
# ---------------------------------------------------------------------------
def csv(name, d=M2):
    return pd.read_csv(d / f"{name}.csv", index_col=0, encoding="utf-8-sig")


met = json.loads((M2 / "metrics.json").read_text(encoding="utf-8"))
dmet = json.loads((DEMO / "metrics.json").read_text(encoding="utf-8"))
hist = json.loads((M2 / "history_model2_repro.json").read_text())
summary, report, vt = csv("summary_metrics"), csv("classification_report"), csv("val_vs_test")
src, sep, calib = csv("label_source"), csv("separability"), csv("calibration")
sw_test, cmp_ = csv("threshold_sweep_test"), csv("deployed_vs_repro")
thr = met["val_best_threshold"]

g = lambda k: float(summary.loc[k, "value"])
n_good, n_ng = int(report.loc["GOOD", "support"]), int(report.loc["NG", "support"])
rec_g, rec_n = float(report.loc["GOOD", "recall"]), float(report.loc["NG", "recall"])
fp = lambda t: int(sw_test.loc[t, "GOOD bị loại oan (FP)"])
fn = lambda t: int(sw_test.loc[t, "NG lọt lưới (FN)"])
auto, flip = src.loc["auto - GOOD"], src.loc["auto-flip - NG→GOOD"]
hg, rv = src.loc["gán tay - GOOD"], src.loc["chưa gán (review)"]
sil, knn = float(sep.iloc[0, 0]), float(sep.iloc[1, 0])
va_good = hist["val_good_recall"]
vl_min_ep = int(pd.Series(hist["val_loss"]).idxmin()) + 1
va_acc_max = max(hist["val_acc"])
va_acc_max_ep = hist["val_acc"].index(va_acc_max) + 1
b40 = calib.loc[calib["bin"] == "0.4-0.5"].iloc[0]


def vn(x: float, d: int = 3) -> str:
    """Số kiểu Việt Nam: dấu phẩy thập phân."""
    return f"{x:.{d}f}".replace(".", ",")


# ---------------------------------------------------------------------------
# helpers định dạng
# ---------------------------------------------------------------------------
def add_runs(par, text: str, size=None, color=None, italic=False):
    """Viết text vào đoạn; **...** thành chữ đậm."""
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


def para(doc, text="", style=None, size=None, color=None, italic=False, after=6, align=None):
    p = doc.add_paragraph(style=style)
    add_runs(p, text, size, color, italic)
    p.paragraph_format.space_after = Pt(after)
    if align is not None:
        p.alignment = align
    return p


def shade(el, hex_fill):
    """Tô nền cho ô bảng hoặc đoạn văn (ShadingType CLEAR)."""
    pr = el.get_or_add_tcPr() if el.tag.endswith("}tc") else el.get_or_add_pPr()
    shd = OxmlElement("w:shd")
    shd.set(qn("w:val"), "clear")
    shd.set(qn("w:color"), "auto")
    shd.set(qn("w:fill"), hex_fill)
    pr.append(shd)


def is_num(v) -> bool:
    return isinstance(v, (int, float, np.integer, np.floating)) and not isinstance(v, bool)


def fmt(v, digits=3, pct=False):
    if isinstance(v, (int, np.integer)):
        return f"{int(v):,}".replace(",", ".")          # 2983 -> 2.983
    if isinstance(v, (float, np.floating)):
        if pd.isna(v):
            return ""
        return (vn(float(v), 1) + "%") if pct else vn(float(v), digits)
    return str(v)


def table(doc, df: pd.DataFrame, digits=3, hl_rows=(), pct_cols=(), first_col="", widths=None):
    """DataFrame -> bảng Word: tiêu đề đậm lặp lại khi sang trang, số căn phải."""
    cols = list(df.columns)
    tb = doc.add_table(rows=1, cols=len(cols) + 1)
    tb.style = "Light Grid Accent 1"
    tb.alignment = WD_TABLE_ALIGNMENT.CENTER
    hdr = tb.rows[0]
    trpr = hdr._tr.get_or_add_trPr()
    th = OxmlElement("w:tblHeader")
    th.set(qn("w:val"), "true")
    trpr.append(th)
    for i, h in enumerate([first_col or (df.index.name or "")] + cols):
        c = hdr.cells[i]
        c.text = ""
        r = c.paragraphs[0].add_run(str(h))
        r.bold = True
        r.font.size = Pt(9)
    for k, idx in enumerate(df.index):
        cells = tb.add_row().cells
        # lấy theo từng cột (không dùng iterrows): iterrows ép cả hàng về float -> 749 thành 749,00
        vals = [idx] + [df[c].iloc[k] for c in cols]
        for i, v in enumerate(vals):
            p = cells[i].paragraphs[0]
            num = i > 0 and is_num(v)
            r = p.add_run(fmt(v, digits, cols[i - 1] in pct_cols if i > 0 else False))
            r.font.size = Pt(9)
            if num:
                p.alignment = WD_ALIGN_PARAGRAPH.RIGHT
            if idx in hl_rows:
                shade(cells[i]._tc, HL)
                r.bold = True
    if widths:
        for row in tb.rows:
            for c, w in zip(row.cells, widths):
                c.width = Cm(w)
    doc.add_paragraph().paragraph_format.space_after = Pt(2)
    return tb


def figure(doc, name, caption, width_cm=16.5, d=M2):
    p = doc.add_paragraph()
    p.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p.paragraph_format.keep_with_next = True
    p.paragraph_format.space_after = Pt(2)
    p.add_run().add_picture(str(d / name), width=Cm(width_cm))
    para(doc, caption, size=9, color=INK2, after=10)


def figures_side_by_side(doc, items, width_cm=8.0):
    """Hai hình cạnh nhau trong một bảng không viền, chú thích dưới mỗi hình."""
    tb = doc.add_table(rows=2, cols=len(items))
    tb.alignment = WD_TABLE_ALIGNMENT.CENTER
    for j, (name, cap) in enumerate(items):
        p = tb.cell(0, j).paragraphs[0]
        p.alignment = WD_ALIGN_PARAGRAPH.CENTER
        p.add_run().add_picture(str(M2 / name), width=Cm(width_cm))
        add_runs(tb.cell(1, j).paragraphs[0], cap, size=9, color=INK2)
    doc.add_paragraph().paragraph_format.space_after = Pt(4)


def code(doc, lines: list[str]):
    for i, line in enumerate(lines):
        p = doc.add_paragraph()
        r = p.add_run(line if line else " ")
        r.font.name = "Consolas"
        r._element.get_or_add_rPr().get_or_add_rFonts().set(qn("w:eastAsia"), "Consolas")
        r.font.size = Pt(8.5)
        pf = p.paragraph_format
        pf.space_after = Pt(0)
        pf.space_before = Pt(0)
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
    rr = OxmlElement("w:r")
    rpr = OxmlElement("w:rPr")
    sz = OxmlElement("w:sz")
    sz.set(qn("w:val"), "16")
    rpr.append(sz)
    t = OxmlElement("w:t")
    t.text = "1"
    rr.append(rpr)
    rr.append(t)
    fld.append(rr)
    p._p.append(fld)


def save_guarded(doc, name: str) -> Path:
    """Không ghi đè file .docx bạn đã sửa trong Word - xem docs/README.md."""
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
    for side in ("left_margin", "right_margin"):
        setattr(sec, side, Cm(2.0))
    sec.top_margin, sec.bottom_margin = Cm(1.8), Cm(1.8)
    page_number_footer(sec, "Đánh giá Model 2")

    st = doc.styles["Normal"]
    st.font.name = "Calibri"
    st.font.size = Pt(10.5)
    for sname, size in (("Heading 1", 15), ("Heading 2", 12), ("Title", 24)):
        s = doc.styles[sname]
        s.font.name = "Calibri"
        s.font.size = Pt(size)
        s.font.color.rgb = ACCENT if sname != "Title" else RGBColor(0x13, 0x17, 0x1C)

    # ----- mở đầu -----
    doc.add_paragraph("Đánh giá Model 2 – MobileNetV2 GOOD / NG", style="Title")
    para(doc, "AOI bond-pad · Model 2 · timm mobilenetv2_050 (690 nghìn tham số) · đầu vào 128×128 · "
              f"ngày {datetime.date.today():%Y-%m-%d} · số liệu: evaluation/results (commit 7300ff5)",
         size=9, color=INK2, italic=True, after=10)
    para(doc, f"Báo cáo đánh giá bản weights **đang chạy trên board** (model2_best.pt, bản float trước khi nén INT8) "
              f"trên **{n_good + n_ng} crop test** gán tay chưa từng dùng để huấn luyện, kèm 625 crop validation. "
              "Ngưỡng quyết định giống firmware: NG khi P(NG) ≥ 0,50 (AOI_M2_THR). Mọi hình và bảng do "
              "evaluation/run_model2_eval.py sinh ra; bản đối chứng do evaluation/demo_synthetic.py sinh ra.")

    key = pd.DataFrame({
        "giá trị": [g("ROC-AUC"), g("Accuracy"), g("Macro F1"), rec_n, rec_g],
        "ý nghĩa": ["xếp hạng GOOD/NG tốt, không phụ thuộc ngưỡng", "tỉ lệ đoán đúng ở ngưỡng 0,50",
                    "trung bình F1 hai lớp",
                    f"{fn(0.5)}/{n_ng} crop NG lọt lưới",
                    f"{fp(0.5)}/{n_good} pad tốt bị loại oan – điểm yếu chính"],
    }, index=pd.Index(["ROC-AUC", "Accuracy", "Macro F1", "Recall NG", "Recall GOOD"], name="chỉ số (test)"))
    table(doc, key, hl_rows=("Recall GOOD",), widths=(3.6, 2.4, 10.5))

    # ----- 1. kết luận -----
    doc.add_heading("1.  Kết luận", level=1)
    verdicts = [
        f"**Model phân hạng tốt, nhưng ngưỡng 0,50 nghiêng hẳn về NG.** ROC-AUC {vn(g('ROC-AUC'), 2)}: lấy ngẫu nhiên một pad NG "
        f"và một pad GOOD thì model cho pad NG điểm cao hơn trong {g('ROC-AUC') * 100:.0f}% trường hợp. Nhưng ở ngưỡng 0,50, "
        f"cứ 100 pad tốt thì {100 - rec_g * 100:.0f} pad bị báo NG, còn NG chỉ lọt {100 - rec_n * 100:.0f}%. Đây chính là hiện tượng "
        "thấy trên board: 5–6/21 pad sạch bị gán NG.",
        f"**Nguyên nhân nằm ở nhãn huấn luyện, không nằm ở kiến trúc.** {int(auto['số crop'])} nhãn GOOD tự động đều là những pad "
        f"sạch rõ ràng (chỉ {auto['% láng giềng tay đa số NG']:.0f}% có láng giềng gán tay là NG). Model học \"GOOD = sạch hoàn hảo\", "
        f"nên pad GOOD gán tay, khó hơn một chút, bị đẩy sang NG: model báo NG {hg['% model đoán NG']:.0f}% số crop GOOD gán tay, "
        f"dù {100 - hg['% láng giềng tay đa số NG']:.0f}% trong số đó nằm giữa các láng giềng GOOD.",
        f"**Embedding đã hết dư địa.** Phân loại theo 5 láng giềng gần nhất trên embedding đạt {vn(knn)}, gần bằng accuracy của "
        f"model ({vn(g('Accuracy'))}): lớp classifier đã khai thác hết thông tin mà embedding có. Muốn tốt hơn phải làm embedding "
        "tốt hơn, tức là nhãn tốt hơn; chỉnh lớp cuối không giúp được.",
        f"**Xác suất bị thổi phồng về phía NG** (ECE {vn(met['ECE'])}): trong khoảng P(NG) 0,3–0,6 chỉ 11–31% crop thật sự là NG. "
        f"Nâng ngưỡng lên 0,60 giảm một nửa số pad tốt bị loại oan ({fp(0.5)} → {fp(0.6)}) nhưng số NG lọt lưới tăng "
        f"({fn(0.5)} → {fn(0.6)}). Ngưỡng chỉ trượt dọc cùng một đường cong, không sửa được gốc rễ.",
        f"**Huấn luyện càng lâu, model càng lệch về NG, và điểm vận hành không lặp lại được.** Trong lần huấn luyện tái lập, val AUC "
        f"chững ở 0,88–0,89 từ epoch 11, nhưng recall GOOD trên val rơi từ {vn(max(va_good[:6]), 2)} (epoch 5) xuống còn 0,29–0,38 "
        f"ở các epoch cuối. Chọn checkpoint theo AUC như notebook sẽ rơi vào epoch {hist['best_epoch']}, đúng lúc lệch nhất. Cùng "
        f"công thức đó, bản tái lập có AUC gần bằng bản trên board ({vn(float(cmp_.loc['ROC-AUC'].iloc[1]))} so với "
        f"{vn(float(cmp_.loc['ROC-AUC'].iloc[0]))}) nhưng balanced accuracy thấp hơn hẳn "
        f"({vn(float(cmp_.loc['Balanced accuracy'].iloc[1]))} so với {vn(float(cmp_.loc['Balanced accuracy'].iloc[0]))}).",
    ]
    for v in verdicts:
        para(doc, v, style="List Number", after=5)

    doc.add_heading("Việc nên làm, theo thứ tự hiệu quả", level=2)
    todo = [
        f"Gán tay lại **{int(flip['số crop'])} crop auto-flip** (model báo NG {flip['% model đoán NG']:.0f}% số này) và "
        f"**{int(rv['số crop'])} crop chưa gán nhãn** – đúng vùng tranh chấp ở hình 3.",
        "Thay bớt nhãn auto-GOOD bằng GOOD gán tay, để lớp GOOD trong tập train giống pad GOOD thật trên board.",
        "Khi huấn luyện lại, chọn checkpoint theo **balanced accuracy** trên val thay vì AUC (AUC không nhìn thấy sự trôi về NG "
        "ở hình 8), rồi chọn ngưỡng cũng trên val.",
    ]
    for t in todo:
        para(doc, t, style="List Bullet", after=4)
    para(doc, "Nếu cần giảm loại oan ngay trước khi gán nhãn xong: nâng AOI_M2_THR lên 0,55–0,60, nhưng phải kiểm lại trên ảnh chụp "
              "từ board, vì bản INT8 cho xác suất lệch bản float tới khoảng 0,1.", size=9.5, color=INK2, after=8)

    # ----- 2. không gian đặc trưng -----
    doc.add_heading("2.  Dữ liệu trong không gian đặc trưng", level=1)
    para(doc, "Mỗi crop được đưa qua MobileNetV2 và lấy vector **1280 chiều** ngay trước lớp classifier, rồi chiếu xuống 2D bằng ba cách. "
              "t-SNE và UMAP giữ quan hệ lân cận (trục không có đơn vị); PCA là phép chiếu tuyến tính nên trục có nghĩa. "
              "Dấu × là tâm của mỗi lớp. GOOD luôn màu xanh dương, NG luôn màu cam ở mọi hình.")
    figure(doc, "01_embedding_2d.png",
           "**Hình 1.** Embedding tập test. GOOD gom thành một vùng gọn; NG trải rộng thành nhiều cụm vì NG gồm nhiều kiểu lỗi "
           "khác nhau. Cả ba phép chiếu đều cho thấy một dải NG lấn vào vùng GOOD: đó là những crop model hay nhầm.")
    figure(doc, "02_embedding_tsne_3d.png",
           "**Hình 2.** t-SNE 3 chiều: cùng kết luận, vùng GOOD là một khối, NG là nhiều nhánh quanh nó.", width_cm=10.5)

    doc.add_heading("Độ tách lớp, đo bằng số", level=2)
    sep_show = sep.copy()
    sep_show.index = pd.Index(["silhouette (−1…1)", "5-NN accuracy, 5-fold"], name="chỉ số")
    sep_show.columns = ["giá trị"]
    table(doc, sep_show, widths=(6, 3))
    para(doc, f"t-SNE có thể vẽ ra các cụm \"trông\" tách biệt dù thực tế chồng lấn, nên cần đo trên không gian 1280 chiều. "
              f"**Silhouette {vn(sil, 2)}** rất thấp: hai lớp không thành hai khối tròn trịa, lớp NG quá đa dạng. Nhưng "
              f"**5-NN {vn(knn, 2)}**: xét theo lân cận thì phần lớn crop nằm cạnh crop cùng lớp.")

    doc.add_heading("Nhãn tự động nằm ở đâu so với nhãn gán tay", level=2)
    figure(doc, "08_label_sources.png",
           "**Hình 3.** Cùng một toạ độ t-SNE cho cả 8116 crop, nền xám là mọi crop. (a) Nhãn tay chỉ ra vùng NG (cam) ở bên phải. "
           "(b) 2567 nhãn auto-GOOD chiếm trọn nửa trái, vùng \"sạch rõ ràng\". (c) 580 nhãn auto-flip rải khắp, kể cả trong vùng NG. "
           "(d) 1237 crop chưa gán nhãn rơi đúng vào vùng giáp ranh.")
    src_show = src.copy()
    src_show["số crop"] = src_show["số crop"].astype(int)
    src_show.columns = ["số crop", "láng giềng tay đa số NG", "P(NG) trung bình", "model đoán NG"]
    table(doc, src_show, digits=2, pct_cols=("láng giềng tay đa số NG", "model đoán NG"), first_col="nhóm")
    para(doc, "Với mỗi crop, lấy 10 crop gán tay gần nhất trong không gian đặc trưng và xem đa số là GOOD hay NG. Model đã được huấn "
              "luyện trên chính các nhãn auto này, nên mức bất đồng thật chỉ có thể cao hơn các con số trong bảng.",
         size=9.5, color=INK2)

    # ----- 3. tốt / xấu -----
    doc.add_heading("3.  Model tốt hay xấu đến đâu", level=1)
    para(doc, "Bài toán chỉ có 2 lớp nên **Top-5 không áp dụng**, và Top-1 trùng với accuracy. Bảng có thêm ROC-AUC, MCC và balanced "
              "accuracy vì tập test lệch lớp (NG gấp đôi GOOD): accuracy một mình dễ làm model trông tốt hơn thực tế.")
    figures_side_by_side(doc, [
        ("03_confusion_matrix.png",
         f"**Hình 4.** Ngưỡng 0,50 như trên board. Hàng GOOD: {fp(0.5)} crop ({fp(0.5) / n_good * 100:.0f}%) bị báo NG. "
         f"Hàng NG: chỉ {fn(0.5)} crop lọt."),
        ("09_confusion_matrix_thr.png",
         f"**Hình 5.** Cùng model, ngưỡng {vn(thr, 2)} (tốt nhất trên val): loại oan giảm từ {fp(0.5)} còn {fp(round(thr, 2))}, "
         f"nhưng NG lọt tăng từ {fn(0.5)} lên {fn(round(thr, 2))}."),
    ])

    doc.add_heading("Classification report (test, ngưỡng 0,50)", level=2)
    rep_show = report.copy()
    rep_show["support"] = rep_show["support"].astype(int)
    table(doc, rep_show, hl_rows=("GOOD",), first_col="lớp")
    para(doc, f"GOOD có precision cao ({vn(float(report.loc['GOOD', 'precision']), 2)}) nhưng recall thấp: khi model nói GOOD thì "
              f"thường đúng, nhưng nó quá dè dặt khi nói GOOD. Lớp yếu nhất là GOOD (F1 {vn(float(report.loc['GOOD', 'f1-score']))}), "
              "bị nhầm thành NG. Macro avg nặng hai lớp như nhau nên lộ lớp yếu; weighted avg bị lớp NG đông hơn kéo lên.")

    doc.add_heading("Bảng tổng hợp: validation và test", level=2)
    vt_show = vt.drop(index=["Top-1 accuracy"]).copy()
    vt_show.index.name = "metric"
    table(doc, vt_show, widths=(5, 3, 3))
    para(doc, f"Top-1 = accuracy nên không lặp lại; Top-5 để trống vì chỉ có 2 lớp. Test cao hơn val một chút (AUC "
              f"{vn(float(vt.loc['ROC-AUC', 'test']))} so với {vn(float(vt.loc['ROC-AUC', 'validation']))}): hai tập chia theo strip nên "
              "khác độ khó; không có dấu hiệu rò dữ liệu.")

    doc.add_heading("Quét ngưỡng trên test", level=2)
    sw_show = sw_test.loc[[0.4, 0.45, 0.5, 0.55, 0.6, 0.65, 0.7, 0.75, 0.8]].copy()
    sw_show.index = [vn(t, 2) + (" (board)" if t == 0.5 else " (tốt nhất trên val)" if abs(t - thr) < 1e-9 else "")
                     for t in sw_show.index]
    sw_show.index.name = "ngưỡng P(NG)"
    for c in ("GOOD bị loại oan (FP)", "NG lọt lưới (FN)"):
        sw_show[c] = sw_show[c].astype(int)
    table(doc, sw_show, hl_rows=tuple(i for i in sw_show.index if "board" in i))
    para(doc, f"Ngưỡng được **chọn trên val** (balanced accuracy cao nhất: {vn(thr, 2)}) và chỉ **báo cáo trên test**. Với AOI, "
              "một NG lọt lưới thường đắt hơn việc loại oan một pad tốt; chọn điểm nào trên bảng này là quyết định về chi phí, "
              "không phải về model.")

    # ----- 4. hoàn thiện / ổn định -----
    doc.add_heading("4.  Mức độ hoàn thiện và ổn định", level=1)
    para(doc, "Lịch sử huấn luyện của bản đang chạy trên board không được lưu (notebook Colab chỉ in ra màn hình). Vì vậy model được "
              "**huấn luyện lại đúng công thức đó** trên máy này (evaluation/train_model2_history.py, seed 0, 30 epoch, 4 epoch đầu "
              "đóng băng backbone), ghi đủ loss, accuracy, F1, AUC từng epoch. Weights tái lập được lưu riêng, không đụng tới bản "
              "triển khai.")
    figure(doc, "05_learning_curves.png",
           f"**Hình 6.** Train loss giảm đều về khoảng 0,22 (không thể về 0 vì label smoothing 0,05), train accuracy lên "
           f"{vn(hist['train_acc'][-1], 2)}. Val loss thấp nhất ở epoch {vl_min_ep} ({vn(min(hist['val_loss']))}) rồi tăng lại; val "
           f"accuracy đạt đỉnh {vn(va_acc_max, 2)} ở epoch {va_acc_max_ep} rồi giảm còn {vn(hist['val_acc'][-1], 2)}. Khoảng cách "
           "giữa train và val là overfitting mức vừa, nhưng phải xem hình 7 mới thấy model overfit theo hướng nào. Vạch đen là "
           "checkpoint được chọn (val AUC cao nhất); nền xám là 4 epoch đóng băng backbone.")
    figure(doc, "06_validation_metrics.png",
           "**Hình 7.** Hình quan trọng nhất của phần này. AUC gần như phẳng sau epoch 11, tức khả năng xếp hạng không tốt lên nữa. "
           "Trong khi đó recall GOOD và recall NG đi ngược chiều nhau: model càng học càng tự tin gán NG. Lý do là GOOD trong tập "
           "train chủ yếu là nhãn auto rất sạch, còn GOOD trong val là nhãn tay, khó hơn. Model học rất khớp một định nghĩa GOOD "
           "hẹp hơn thực tế.")

    doc.add_heading("Bản triển khai và bản tái lập, trên cùng tập test", level=2)
    cmp_show = cmp_.loc[["Accuracy", "Macro F1", "Balanced accuracy", "ROC-AUC", "Brier score", "Log loss"]].copy()
    cmp_show.index.name = "metric (test)"
    table(doc, cmp_show, widths=(5, 4, 4))
    para(doc, "Cùng công thức và cùng dữ liệu, chỉ khác seed và phần cứng (bản board huấn luyện trên Colab). Khả năng xếp hạng lặp lại "
              "được, AUC chỉ chênh 0,02. Điểm vận hành ở ngưỡng 0,5 thì không: balanced accuracy chênh 0,17, vì nó phụ thuộc vào "
              "epoch mà quá trình huấn luyện dừng lại. Đây là lý do không nên coi ngưỡng 0,5 là cố định: mỗi lần huấn luyện lại phải "
              "chọn lại ngưỡng trên tập val.")

    doc.add_heading("Calibration", level=2)
    figure(doc, "07_calibration.png",
           f"**Hình 8.** Đường model nằm dưới đường chéo ở giữa thang: khi model nói P(NG) ≈ {vn(float(b40['mean_prob']), 2)} thì thực "
           f"tế chỉ {float(b40['observed']) * 100:.0f}% là NG. Hình dưới: 74% crop GOOD có P(NG) trong khoảng 0,3–0,7 (trung vị 0,45), "
           f"tức nằm sát ngưỡng, nên chỉ cần lệch nhỏ là đổi kết luận. ECE {vn(met['ECE'])}, Brier {vn(g('Brier score'))}.",
           width_cm=10.5)

    # ----- 5. đối chứng -----
    doc.add_heading("5.  Đối chứng: một model tệ trông thế nào", level=1)
    para(doc, "Cùng bộ code chạy trên dữ liệu giả lập 8 lớp (evaluation/demo_synthetic.py: MobileNetV2 torchvision khởi tạo ngẫu nhiên, "
              f"630 ảnh). Phần này vừa kiểm tra nhánh đa lớp của code (có Top-5 = {vn(dmet['Top-5 accuracy'], 2)}), vừa cho thấy "
              "triệu chứng của một model hỏng để so với Model 2.")
    figure(doc, "01_embedding_2d.png",
           f"**Hình 9.** Model demo: các lớp trộn vào nhau, silhouette {vn(dmet['silhouette'], 2)}, 5-NN "
           f"{vn(dmet['5-NN accuracy (5-fold)'], 2)}. So với Model 2: silhouette {vn(sil, 2)}, 5-NN {vn(knn, 2)}.", d=DEMO)
    figure(doc, "05_learning_curves.png",
           f"**Hình 10.** Overfitting kinh điển: train accuracy lên khoảng 0,9 trong khi val loss đi lên và val accuracy dừng ở "
           f"{vn(dmet['Accuracy'], 2)}.", d=DEMO)

    # ----- 6. code -----
    doc.add_heading("6.  Code và cách chạy lại", level=1)
    para(doc, "Nằm trong E:\\Stm32n6570_AOI_project\\Phase3_ML_training\\evaluation\\. Chạy bằng môi trường E:\\app\\envs\\ai_env "
              "(torch CPU, timm; đã cài thêm umap-learn, seaborn, tabulate).")
    files = pd.DataFrame({"nội dung": [
        "Thư viện dùng chung, 7 mục: style, extract_features (hook vào nn.Linear cuối, có bản Keras), giảm chiều "
        "t-SNE/UMAP/PCA, vẽ embedding 2D/3D, metrics, learning curves, calibration; run_full_evaluation() gọi tất cả.",
        "Áp thư viện vào Model 2 thật; thêm bảng val và test, quét ngưỡng, phân tích nguồn nhãn, so bản tái lập.",
        "Huấn luyện lại đúng công thức Colab, ghi lịch sử từng epoch ra JSON. Khoảng 1 giờ trên CPU.",
        "Chạy ngay không cần dữ liệu: 8 lớp hình học giả lập, khoảng 5 phút.",
        "Sinh ra báo cáo Word này từ evaluation/results/."]},
        index=pd.Index(["mobilenetv2_eval.py", "run_model2_eval.py", "train_model2_history.py", "demo_synthetic.py",
                        "docs/build_model2_eval_report.py"], name="file"))
    table(doc, files, widths=(5.2, 11.3))
    code(doc, [
        "cd E:\\Stm32n6570_AOI_project\\Phase3_ML_training",
        "E:\\app\\envs\\ai_env\\python.exe evaluation\\run_model2_eval.py   # Model 2",
        "E:\\app\\envs\\ai_env\\python.exe evaluation\\demo_synthetic.py    # demo",
        "python docs\\build_model2_eval_report.py                         # báo cáo Word",
    ])
    doc.add_heading("Dùng cho model và dữ liệu khác", level=2)
    code(doc, [
        "from mobilenetv2_eval import run_full_evaluation",
        "",
        "res = run_full_evaluation(",
        "    model, test_loader,          # model PyTorch; DataLoader KHÔNG shuffle",
        "    class_names=[\"good\", \"ng\"],",
        "    history=history,             # dict / Keras History; có thể bỏ",
        "    best_epoch=12,               # vạch dọc trên learning curve",
        "    threshold=None,              # 2 lớp: 0.6 = ngưỡng P(lớp 1) khác 0.5",
        "    out_dir=\"results/my_model\")",
        "",
        "# Đã có embedding / xác suất (vd. từ Keras)? Truyền thẳng:",
        "res = run_full_evaluation(class_names=names, features=F, probs=P, labels=y)",
    ])

    # ----- 7. giới hạn -----
    doc.add_heading("7.  Giới hạn của đánh giá", level=1)
    for t in [
        "Learning curve lấy từ **lần huấn luyện tái lập** (seed 0, CPU), không phải từ lần chạy trên Colab đã tạo ra bản trên board, "
        "vì lịch sử lần đó không được lưu.",
        "Mọi số liệu là của **bản float**. Bản INT8 trên board cho P(NG) lệch tới khoảng 0,1, nên ngưỡng mới phải kiểm lại trên ảnh "
        "chụp từ board (Phase4_OnBoardCam_AOI/AOI/board_pad_crops.py).",
        "Tập test gồm crop cắt từ ảnh chụp bằng máy tính trong Phase 3, chưa phải crop chụp từ camera trên board.",
        "Hàm extract_features_keras chưa được chạy thử vì máy không cài TensorFlow.",
    ]:
        para(doc, t, style="List Bullet", after=4)

    return save_guarded(doc, NAME)


if __name__ == "__main__":
    print("wrote", build())
