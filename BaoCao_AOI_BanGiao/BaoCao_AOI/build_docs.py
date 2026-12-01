"""Build docs/AOI_Plan_updated.docx + docs/AOI_PLAN.md + docs/aoi_plan.html from one
content model, so the three stay in sync.

  E:\\app\\python.exe docs/build_docs.py      (base env: python-docx 1.2.0)
"""
from __future__ import annotations

import html as _html
from pathlib import Path

HERE = Path(__file__).resolve().parent
ACCENT = "#0A5B66"
INK2 = "#46525D"
REV = ("STM32N6570-DK - failure-analysis AOI - revision 2026-09-21 - "
       "M0-M7 done: the station runs standalone on the board, camera included; "
       "Model 2's accuracy is the one open item")

# ------------------------------------------------------------------ content model
# Each block: (kind, *args)
#   ("title", s) ("meta", s) ("h1", n, s) ("h2", s)
#   ("p", s) ("p", s, "ink2") ("lead", head, rest)
#   ("ul", [..]) ("ol", [..]) ("code", s) ("table", [hdr], [[row]..])

CONTENT: list = [
    ("title", "Bond-Pad AOI - Full Plan"),
    ("meta", REV),
    ("p", "Companion to PLAN.md (milestone tracker) and config/project.yaml (constants); the "
          "deployed firmware is the sibling Phase4_OnBoardCam_AOI package, documented in its "
          "docs/PHASE4_FIRMWARE.md (how it works) and PHASE4_PLAN.md (why each line is there).", "ink2"),
    ("p", "Status in one paragraph: the inspection runs end to end on the board with no PC. One "
          "button press takes a 1920x1080 still from the HY-6110 hanging off the board's own USB "
          "host port, locates the 21 wired pads, decides which window of the die it is looking at "
          "(pads 1-21 or 33-53), and paints GOOD/NG per pad on the LCD in about 1.1 s. Model 1 and "
          "the geometry are accurate to about 1 px on the board. Model 2 works but is not yet "
          "trustworthy - it was trained largely on automatic labels, and on a clean sample chip it "
          "still calls some clean pads NG. Sections 7, 8 and 15 carry the measured numbers."),

    ("h1", 1, "The problem"),
    ("p", "Decapsulated display-driver ICs from failure analysis have a row of gold bond pads "
          "exposed. Per capture, an operator needs: are all 21 wire-bonded pads present, and is "
          "each one clean or corroded? Today this is a manual microscope check."),
    ("p", "Captures are freehand - no motor stage - so the pad row lands differently every frame, "
          "tilted up to 5 degrees, often running off the edge. Colour cast swings lavender / green "
          "/ red between sessions (never key on colour for localization), and 20-40% of captures "
          "are heavily corroded with the passivation frame partly eaten away."),
    ("table", ["Constraint", "Value", "Consequence"], [
        ["Camera link", "USB UVC, MJPEG, 1080p", "USB 2.0 HS only, no CSI. Board HW-decodes MJPEG."],
        ["Pads of interest", "21 wired (first 21 from the index digit)",
         "Positional, not visual. Pads 22+ are dummy - ignored. Fewer than 21 = MISSING."],
        ["Pad size / pitch", "~50x140 px, pitch ~66 px (1080p)", "Uniform pitch, no pitch groups. Strip holds ~26 slots."],
        ["Alignment", "+/- translation, +/- 5 deg rotation", "Freehand. No fixed ROI; strip must be located."],
        ["Image quality", "20-40% severely corroded", "AI locator + mandatory reject path."],
        ["Throughput", "one capture per button press", "~300-500 ms end-to-end is fine."],
    ]),

    ("h1", 2, "Hardware"),
    ("table", ["Part", "Spec", "Role"], [
        ["Camera HY-6110", "USB UVC webcam, VID:PID 0AC8:3420, MJPEG", "1080p still per capture"],
        ["MCU STM32N657X0", "Cortex-M55 @ 800 MHz + Neural-ART NPU (~0.6 TOPS INT8)",
         "M55: capture flow + geometry; NPU: both models"],
        ["Internal RAM", "4.2 MB (1.75 MB fast NPU pool)", "Model activations - the gating resource"],
        ["External NOR", "128 MB Octo-SPI", "Code + weights, XIP"],
        ["External PSRAM", "32 MB Octo-SPI", "Decoded frame, LCD buffers, pad crops"],
        ["Display", "800x480 MIPI-DSI LCD", "Frozen capture + red/green overlay"],
        ["Deployed firmware", "Phase4_OnBoardCam_AOI", "the station as built: USB-host camera + both models + LCD, no PC"],
        ["Ancestors", "Phase3_ObjectDetection_Pad, Phase2_cam_connect_board", "the PC-fed AOI firmware and the USB-host camera path it was merged with"],
    ]),
    ("p", "Boot prerequisite: the N6 has no internal user flash, so the app must boot XIP from "
          "external NOR (weights included). This is a change from today's FSBL-in-SRAM template, "
          "tracked in the firmware repo, needed before M6."),

    ("h1", 3, "What is inspected"),
    ("h2", "Which 21 pads"),
    ("p", "The 21 pads of interest are POSITIONAL: the first 21 counting from the silicon-printed "
          "index digit - '01'..'21' on one die layout, '33'..'53' on the other. Every pad after #21 "
          "is a dummy and is NOT labelled, detected, or classified. The wired/dummy distinction is "
          "not made by appearance - Model 1 finds every pad, and the geometry step (M3) keeps the 21 "
          "slots that start at the anchor mark."),
    ("h2", "Per-pad verdict"),
    ("table", ["Class", "Meaning", "Produced by"], [
        ["GOOD", "Clean wired pad, no defect", "Model 2"],
        ["NG", "Corrosion, contamination, dark spots, metal damage, discolouration beyond spec", "Model 2"],
        ["MISSING", "A lattice slot in 1-21 where a pad is expected but absent", "Model 1 + geometry - never a Model 2 class"],
    ]),

    ("h1", 4, "On-board pipeline"),
    ("p", "One pass per button press. Model 2 only runs when all 21 pads are found; a short count "
          "is reported immediately."),
    ("code",
     "[USER1 button, or 'c' on the console]            (as built - M7)\n"
     " 1. switch the HY-6110 on CN18 from the 720p preview to 1920x1080, take one whole\n"
     "    frame -> HW JPEG decode -> DMA2D YCbCr->RGB888 in PSRAM -> freeze on LCD\n"
     " 2. crop the fixed-ROI pad strip (1732x256) - the same rectangle the guide box\n"
     "    draws on the live preview, so the operator has aligned the die to it\n"
     " 3. strip -> 3 tiles 640x256 @ x=0/546/1092 (overlap 94), grayscale, native\n"
     " 4. Model 1: detect every pad per tile -> merge to strip coords (NMS), with the\n"
     "    tile-seam and centrality rules (section 15)\n"
     " 5. geometry: fit equal-pitch lattice (pitch ~66.9); decide the window (FOV 1 =\n"
     "        pads 1-21, FOV 2 = 33-53) from the dummy-pad side + the printed mark side;\n"
     "        anchor slot #1 from that mark, fallbacks: dummy-side run end | leftmost walk\n"
     "        keep the 21 slots from #1 ; drop detections past #21 (dummy)\n"
     "        a slot with no detection -> MISSING ; report + STOP (no Model 2)\n"
     "        undecided window -> report slots s1..s21, never a wrong pad number\n"
     " 6. fit the 21 boxes to the pad lattice (line + median size), crop each from the\n"
     "    RGB888 still at box + 15% margin, resize bilinear to 128x128\n"
     " 7. Model 2: MobileNetV2-0.5, per-crop channel norm -> P(NG) -> GOOD | NG\n"
     " 8. LCD: green box = GOOD, red = NG, red = MISSING slot, + FOV / pad range / counts;\n"
     "    the log adds P(NG) per pad and the stage timings\n"
     " !  reject path: lattice fit fails, pitch out of range, too few detections\n"
     "                 -> flag capture for manual review, emit no verdict\n"
     "[USER1 again] -> back to the live 720p preview\n"
     "press -> verdict: ~1.0-1.15 s"),

    ("h1", 5, "The two models"),
    ("table", ["", "Model 1 - locator", "Model 2 - classifier"], [
        ["Job", "Find every pad centre in the strip (M3 then keeps the 21 wired ones)", "GOOD vs NG per wired pad"],
        ["Architecture", "YOLOv8n, 1 class 'pad'",
         "MobileNetV2 width 0.5 (timm mobilenetv2_050, ImageNet-pretrained), 0.69 M params"],
        ["Input", "3 x 640x256, grayscale (replicated to 3ch), native res", "1 x 128x128, RGB"],
        ["Output", "per-tile pad boxes -> merged (NMS) to strip coords", "2 logits -> softmax -> P(NG); flag NG if P(NG) >= threshold"],
        ["Colour rationale", "luma free from MJPEG; cast is noise for localization", "corrosion has a colour signature (NG cue)"],
        ["Normalization", "0..1 scale (grayscale)", "per-crop channel mean-std (kills the global cast, keeps local deviation)"],
        ["Augmentation", "rotation +/-8 deg, grayscale contrast/brightness, cutout",
         "H+V flip, rotation +/-6, mild brightness/contrast, per-crop norm"],
        ["Trained on", "1161 grayscale 640x256 tiles, 10320 pad boxes (Roboflow -> tiles)",
         "6879 pad crops (3896 good / 2983 ng), split by strip 70/15/15"],
        ["Result", "val P 0.999 / R 0.997 / mAP50 0.995; INT8 identical at thr 0.25 (section 7)",
         "test AUC 0.94; at thr 0.6: NG-recall 0.91, good-recall 0.80, NG-precision 0.91 (section 8)"],
        ["Weights (FP32 / INT8)", "12.1 MB / 2.94 MB", "2.76 MB / ~0.7 MB"],
    ]),
    ("p", "Both train in PyTorch, export to ONNX, quantise INT8 per-channel through ST Edge AI, and "
          "run on the Neural-ART NPU. They run sequentially (Model 1 over the 3 tiles, then Model 2 "
          "over the 21 crops), so the activation buffer is reused and peak memory is Model 1's alone."),

    ("h1", 6, "Fits on the N6"),
    ("p", "Every option runs on the NPU; the real question is whether peak activation stays inside "
          "the 1.75 MB on-chip pool or spills to slow PSRAM. Reference: ST's own st_yolo_x_nano_480 "
          "runs on this exact board inside a ~1 MB on-chip budget."),
    ("table", ["Model 1 input", "px / tile", "vs 480^2", "Activation", "Verdict"], [
        ["3 x 640x256  (chosen)", "164 K", "0.71x", "~0.7-1 MB", "fits on-chip"],
        ["2 x 960x256", "246 K", "1.07x", "~1-1.5 MB", "verify first"],
        ["1 x 1792x256", "459 K", "1.99x", "~2-3.5 MB", "spills to PSRAM"],
        ["1 x 1280x256 (squashed)", "328 K", "1.42x", "~1.5-2 MB", "rejected - distorts pads"],
    ]),
    ("table", ["Budget line", "Estimate", "Where"], [
        ["Peak NN activation", "~1 MB", "on-chip fast NPU RAM (of 1.75 MB)"],
        ["Model weights, both", "~2.1 MB", "XIP from NOR / PSRAM - no RAM cost"],
        ["Decoded strip ROI", "~0.9 MB", "PSRAM (ROI-only decode)"],
        ["LCD double buffer", "~1.5 MB", "PSRAM"],
        ["End-to-end latency", "~300-500 ms", "3 + 21 inferences + decode + geometry"],
    ]),
    ("p", "Confirmed for Model 1 by 'stedgeai analyze' in section 7 (INT8 activations 1.95 MB, "
          "0 MB PSRAM). Re-check if the tile count or architecture changes."),

    ("h1", 7, "Model 1 baseline - INT8 quantization validation"),
    ("p", "Run against model1_yolov8n_v1 (the YOLOv8n baseline from section 5) to close the M2 "
          "checkpoint before committing to the same INT8 pipeline for the final model. Static "
          "per-channel INT8 quantization via onnxruntime (200 calibration images from data/raw/), "
          "then verified two ways: 'stedgeai analyze' for memory footprint and NPU op coverage, "
          "and a real precision / recall / mAP comparison against the labelled validation split "
          "(data/datasets/model1, 174 images, 1535 ground-truth pads)."),
    ("p", "Bug found and fixed: naive quantization collapsed the final confidence Sigmoid to a "
          "constant 0.0 for every anchor (box coordinates stayed sane - only confidence broke). "
          "Fix: exclude that Sigmoid node and its two neighbouring Concat nodes from quantization "
          "(kept FP32), leaving the Conv backbone - the bulk of the compute - quantized to INT8. "
          "Expect to apply the same node-exclusion recipe when quantizing Model 2 in M6."),
    ("table", ["stedgeai analyze", "FP32", "INT8"], [
        ["Weights", "12.09 MB", "2.94 MB"],
        ["Activations", "7.63 MB", "1.95 MB"],
        ["Ops running on NPU (HW)", "5 / 104", "92 / 104"],
        ["PSRAM (hyperRAM) needed", "5 MB", "0 MB"],
    ]),
    ("table", ["Detection accuracy (174-image val split, 1535 GT pads)", "FP32", "INT8"], [
        ["Precision", "96.18%", "96.18%"],
        ["Recall", "100%", "100%"],
        ["TP / FP / FN", "1535 / 61 / 0", "1535 / 61 / 0"],
        ["AP50", "99.81%", "97.66%"],
    ]),
    ("p", "At the operating confidence threshold (0.25) INT8 detections are identical to FP32 - "
          "same pads found, same false positives, no accuracy lost where it matters. The ~2-point "
          "AP50 gap comes from a compressed confidence dynamic range (peak ~0.5 instead of ~0.9+), "
          "a ranking-quality artifact, not a detection-quality one. Verdict: this INT8 pipeline "
          "(quantize -> exclude the sensitive final activation -> verify via stedgeai analyze + "
          "real val-set accuracy) is safe to reuse for Model 2."),
    ("h2", "Correction from the board: detection is not box precision (2026-09-18)"),
    ("p", "The validation above asked 'is the pad found?' and INT8 passed. On the board the pad "
          "BOXES were visibly off - the operator spotted it before any metric did. Measured against "
          "the 177 held-out hand-labelled tiles and against a capture taken by the board itself, the "
          "box centres land where the float model puts them to under a pixel, and where the "
          "deployed INT8 model puts them to nearly three:"),
    ("table", ["Model 1 box error (sd)", "PC test tiles vs hand labels", "board capture vs the pad line"], [
        ["float best.onnx", "centre 0.77 px / width 1.36 px", "centre 0.87 px / width 1.46 px"],
        ["INT8 as deployed", "centre 2.84 px / width 4.37 px", "centre 2.35 px / width 4.33 px"],
        ["INT8, DFL decode kept float", "centre 0.78 px / width 1.39 px", "centre 0.82 px / width 1.43 px"],
    ]),
    ("p", "The cause is YOLOv8's box head: each side of a box is the expectation of a 16-bin softmax "
          "(DFL). Quantising that tail to int8 flattens the distribution and the expectation drifts - "
          "a detector still detects, but its coordinates wander. Re-calibrating on the right data "
          "(the old script squashed whole 4K colour photos into 640x256) barely helped: 2.84 -> 2.37. "
          "Keeping only the tail in float - /model.22/Concat through /model.22/Mul_2, every conv "
          "still int8 - restores float accuracy. ST Edge AI puts that tail on the CPU: 13 software "
          "epochs instead of 10, backbone unchanged on the NPU, Model 1 for three tiles 182 -> 216 ms. "
          "Deployed 2026-09-18; on the board the raw box-centre scatter around the pad line fell from "
          "2.96 px to 0.91 px and the fitted pitch became 66.93 px, the true one."),
    ("p", "Lesson worth carrying: validate a quantised detector on the quantity the application "
          "actually consumes. Here that is box geometry, because Model 2 crops from those boxes."),

    ("h1", 8, "Model 2 - GOOD / NG classifier"),
    ("h2", "Purpose"),
    ("p", "After Model 1 + geometry have located and numbered the 21 wired pads, Model 2 answers "
          "the second half of the inspection question: is each of those 21 pads acceptable or "
          "defective? It runs once per pad (21 inferences per capture), only when all 21 are "
          "present - if any are MISSING the station stops and reports before Model 2 is reached. "
          "Model 2 never sees dummy pads and never decides MISSING; its job is purely GOOD vs NG "
          "on a pad that is known to be a real wired pad."),
    ("p", "NG = corrosion (blue / teal / brown film, passivation frame eaten away), contamination "
          "or foreign material, dark spots / pitting, metal damage, or large-area discolouration. "
          "GOOD = uniform gold metal, intact passivation frame; faint handling marks, isolated "
          "specks and the global camera colour cast are not defects. The boundary is calibrated to "
          "'clearly visible defect' - marginal pads pass, and the mandatory human review of any "
          "flagged capture is the backstop for the borderline cases."),
    ("h2", "Input / output"),
    ("table", ["", "Detail"], [
        ["Input tensor", "1 x 3 x 128 x 128, float32, RGB, NCHW"],
        ["Source pixels", "cropped from the ORIGINAL 1080p frame (not the grayscale strip) at the "
         "lattice slot box + 15% margin, then resized to 128x128"],
        ["Preprocessing", "per-crop channel normalization: subtract each crop's own per-channel mean, "
         "divide by its per-channel std. Removes the session colour cast, keeps local corrosion colour. "
         "MUST be reproduced identically on the board."],
        ["Output tensor", "1 x 2 float32 logits [GOOD, NG]"],
        ["Decision", "P(NG) = softmax(logits)[1]; pad is NG if P(NG) >= threshold (default 0.60), else GOOD"],
        ["Per capture", "21 crops -> 21 forward passes (batchable); ~0.7 MB INT8 weights, tiny activations"],
    ]),
    ("h2", "Training data"),
    ("p", "8116 pad crops were harvested from all 387 strips (scripts/make_pad_crops.py) using the "
          "real Model-1 detections + the geometry step, so every crop is a genuine wired pad. "
          "Labelling: 5158 tagged by hand working the most-corroded strips first; the remaining "
          "clean strips auto-labelled GOOD by a texture score and spot-checked. A first training "
          "run collapsed (predicted NG for everything) because many hand-NG crops were on "
          "clean-looking pads - visually identical to GOOD ones. Fix (Plan A): hand-NG crops were "
          "re-sorted by a cast-invariant defect score - clearly-clean ones moved to GOOD (580), "
          "genuinely borderline ones set aside as 'review' and dropped from training (846), the "
          "rest kept NG (2983). Final trainable set 6879 crops, 3896 GOOD / 2983 NG."),
    ("table", ["Split (by strip, 70/15/15, stratified)", "crops", "GOOD", "NG"], [
        ["train", "5615", "3485", "2130"],
        ["val", "625", "206", "419"],
        ["test", "639", "205", "434"],
    ]),
    ("p", "Split is by strip - a strip's 21 pads never straddle train / val / test, otherwise the "
          "near-identical lighting leaks. Auto-labelled and Plan-A-flipped crops are forced into "
          "train only; val and test are 100% hand-labelled so the metrics are trustworthy."),
    ("h2", "Results"),
    ("p", "MobileNetV2-0.5, ImageNet-pretrained, trained head-only for 4 epochs then fine-tuned "
          "end-to-end at lr 5e-5; best epoch chosen on validation AUC."),
    ("table", ["Operating point", "val (625)", "test (639)"], [
        ["AUC (threshold-free)", "0.904", "0.941"],
        ["thr 0.50  -  NG-recall / good-recall / NG-precision", "0.90 / 0.67 / 0.85", "0.95 / 0.62 / 0.84"],
        ["thr 0.60  -  NG-recall / good-recall / NG-precision", "0.85 / 0.77 / 0.88", "0.91 / 0.80 / 0.91"],
    ]),
    ("p", "Recommended operating threshold 0.60: catches 91% of defective pads, passes 80% of good "
          "pads, and 91% of NG calls are correct (test set). Missing a defect is the costly error, "
          "so the threshold favours NG-recall; the ~20% of good pads flagged as NG are caught by "
          "the human review that every flagged capture already gets. Lowering the threshold trades "
          "false alarms for recall (thr 0.50: NG-recall 0.96, good-recall 0.58)."),
    ("h2", "End-to-end (Model 1 + geometry + Model 2)"),
    ("p", "scripts/eval_e2e.py runs the whole pipeline over the 37 test-split strips - Model 1 "
          "(cached detections) -> geometry -> Model 2 (real ONNX inference) - and scores every "
          "labelled pad against its hand label. This is the honest system number: the pad crops now "
          "come from Model-1 detections, not ground truth."),
    ("table", ["End-to-end @ thr 0.60 (639 test pads)", "Value"], [
        ["NG recall (defects caught)", "0.917"],
        ["NG precision (NG calls that were right)", "0.890"],
        ["good recall (good pads passed clean)", "0.761"],
        ["balanced accuracy", "0.839"],
        ["strips with all pads correct", "15 / 37"],
        ["geometry: rejects / mis-placed pads", "0 / 0"],
    ]),
    ("p", "The end-to-end numbers match the standalone Model 2 numbers - the geometry stage adds no "
          "error on the test set."),
    ("h2", "INT8 quantization"),
    ("p", "scripts/quantize_model2.py - static per-channel INT8 via onnxruntime, calibrated on 200 "
          "train-split crops with the same per-crop channel norm. Model 2 is a plain classifier "
          "(ends in a Gemm, no sensitive final activation like Model 1's Sigmoid) so no node "
          "exclusion is needed. 2.76 MB -> 0.95 MB. AUC preserved (FP32 0.94 -> INT8 0.95); the "
          "quantized logit range is compressed so the operating threshold shifts from 0.60 to "
          "0.50. End-to-end with the INT8 model @ thr 0.50: NG-recall 0.93, NG-precision 0.90, "
          "good-recall 0.78 - matches FP32."),
    ("h2", "On-device (STM32N6, ST Edge AI analyze)"),
    ("p", "STM32Cube AI Studio 4.0 / ST Edge AI Core v4.0.1, target stm32n6 with Neural-ART, "
          "default memory profile. The INT8 ONNX compiles with the QuantizeLinear folded into the "
          "interface: the network takes an int8 [1,3,128,128] tensor QLinear(0.0487, -20) and "
          "returns int8 [1,2] logits QLinear(0.0246, -11) - so the M55 does the per-crop channel "
          "norm, quantizes to int8, and dequantizes the two logits before softmax."),
    ("table", ["ST Edge AI analyze (Model 2 INT8)", "Value"], [
        ["MACC", "33.2 M"],
        ["Weights", "681 KiB  ->  external NOR (octoFlash), 0.6% used"],
        ["Activations", "256 KiB  ->  on-chip NPU RAM (npuRAM5, 57%), 0 B in PSRAM"],
        ["NPU coverage", "54 / 54 epochs pure hardware  (100% on NPU, no CPU fallback)"],
        ["RT total FLASH (ro)", "1.59 MB  (681 KiB weights + 892 KiB runtime)"],
        ["RT total RAM (rw)", "390 KiB  (256 KiB activations + 128 KiB runtime)"],
    ]),
    ("p", "Model 1 and Model 2 run sequentially and share the activation banks, so peak RAM stays "
          "Model 1's ~1.95 MB - Model 2 adds nothing to the peak. Combined weights 2.94 + 0.68 = "
          "3.6 MB in the 128 MB NOR. 33 M MACC at 100% NPU is well under 1 ms per pad, ~ a few ms "
          "for all 21."),
    ("h2", "Re-assessment on the board (2026-09-21)"),
    ("p", "Model 2 now runs on real board captures, and the honest verdict is: it works, it is not "
          "yet trustworthy. On a clean sample chip it flagged 5-6 of 21 pads NG; the operator "
          "checked them by eye and disagreed. The per-pad scores explain why - they cluster where "
          "the decision is made:"),
    ("table", ["P(NG) on 21 pads of one clean sample chip (board, thr 0.50)", "Value"], [
        ["scores below 0.2 (confidently GOOD)", "6 of 21"],
        ["scores 0.2 - 0.5 (GOOD, but not by much)", "9 of 21"],
        ["scores 0.5 - 0.7 (NG, but not by much)", "3 of 21"],
        ["scores above 0.8 (confidently NG)", "2 of 21"],
    ]),
    ("p", "Most pads sit within 0.3 of the threshold, so small changes decide the verdict. Two such "
          "changes were found and fixed while chasing this. First, the firmware resampled each crop "
          "to 128x128 with nearest-neighbour while the training crops were made with cv2.resize "
          "(bilinear); on a ~69x179 crop that throws most pixels away, and the same pad moved "
          "0.43 -> 0.89, 0.47 -> 0.68, 0.18 -> 0.38 between the two samplings - enough to flip "
          "verdicts, and the bilinear column was the one that agreed with the operator. Second, "
          "before the Model 1 fix above, Model 2 was cropping from boxes that were themselves up to "
          "8 px off centre. With both fixed, the board's per-pad scores now track a PC run of the "
          "same crops to within 0.1 for most pads (worst 0.4, NPU vs onnxruntime int8 rounding)."),
    ("p", "What remains is the model itself, and the most likely cause is its labels. Of the 8116 "
          "crops, 2567 GOOD labels were assigned automatically by a texture score and 580 more were "
          "flipped to GOOD by the Plan-A cleanup, against 749 GOOD labelled by hand; the val/test "
          "splits are hand-labelled, so the 0.94 test AUC in this section is measured on clean "
          "labels but the model learned from noisy ones. The fix is a re-label pass over the "
          "automatic labels (the crops and pad_crops.csv are unchanged and still in the repo), then "
          "a retrain and a fresh threshold sweep. A board-captured, hand-labelled test set is the "
          "second half of it: without one there is no way to tell 'better on PC photos' from "
          "'better on this station'. Phase4_OnBoardCam_AOI/Application/STM32N6570-DK/AOI/"
          "board_pad_crops.py cuts that set from board captures using the firmware's own geometry."),

    ("h1", 9, "Design decisions"),
    ("lead", "AI detector, not classical CV, for localisation",
     "20-40% of captures have the passivation frame eaten by corrosion across consecutive pads. "
     "Blob / edge / projection methods fail there; a model that learns context degrades gracefully."),
    ("lead", "3 x 640x256 grayscale tiles, native resolution - no squashing",
     "Single-shot AOI, so spare NPU cycles are free; downscaling only costs recall on the hardest "
     "captures. Each tile is 0.71x the ST-proven envelope, so activation fits on-chip."),
    ("lead", "Grayscale for Model 1, RGB for Model 2",
     "The colour cast carries no location information and the luma plane is free from the MJPEG. But "
     "corrosion products are reddish / greenish - real signal for the classifier - so Model 2 keeps "
     "colour, normalised per-crop."),
    ("lead", "The 21 wired pads are positional, not visual",
     "They are the first 21 from the index digit; pads 22+ are dummy. Model 1 just finds every pad; "
     "M3 keeps the 21 from the anchor and drops the rest. Nothing has to tell wired from dummy by looks."),
    ("lead", "MISSING is geometry, not a class",
     "Knowing where pad N should sit (lattice + anchor) is what distinguishes a genuinely absent pad "
     "from one the model merely missed, and it is what names which slot is empty."),
    ("lead", "Anchor slot #1 from the '+' mark, never 'count from the left'",
     "If pad 1 is missing, counting from the left shifts every index. Worse, the strip crop usually "
     "includes 1-3 dummy pads left of pad 1. The '+' fiducial sits immediately right of wired pad 21 "
     "and is found by NCC template match - it anchors from the pad-21 side, independent of pad 1. "
     "Fallbacks: 'leftmost + 2' empirical prior, then leftmost, then reject."),
    ("lead", "A reject path is mandatory",
     "When the lattice won't lock or confidence is low, the station must escalate to a human, not "
     "emit a plausible-looking wrong answer."),
    ("lead", "Two independent cues before naming a pad (added in M7)",
     "Which window the strip shows decides whether a pad is number 5 or number 37. It is taken "
     "from the dummy-pad side AND the printed-mark side; if they disagree the station says "
     "'undecided' and labels slots s1..s21. The same principle as the reject path, applied to "
     "identity rather than to quality."),
    ("lead", "Trust the lattice for geometry, the model for presence (added in M7)",
     "The pads are lithographic - their centres sit on a straight equal-pitch line to 1.4 px. "
     "Model 1's individual boxes do not. So the drawn and cropped boxes are fitted to that line "
     "with the median box size, while Model 1 still decides which slots are occupied."),
    ("lead", "Quantise the backbone, not the geometry (added in M7)",
     "YOLOv8 derives box edges from a 16-bin softmax; in int8 that expectation drifts and the "
     "boxes wander by several pixels while every detection metric still looks perfect. The tail "
     "stays float on the CPU, the convolutions stay int8 on the NPU."),

    ("h1", 10, "Build plan - M0 to M7"),
    ("table", ["M", "Name", "Status", "Content"], [
        ["M0", "Data foundation", "done",
         "387 captures -> data/raw -> x0.5 -> data/work_1080p; contact sheet; seed set; all 387 strips "
         "hand-cropped (crop_strips.py) -> data/strips/ + strips.csv."],
        ["M1", "Labelling", "done",
         "all 387 strips labelled in Roboflow (YOLOv8-OBB, 1 class 'pad', ~9100 boxes incl. dummy). "
         "import_roboflow.py -> data/annotations/strip_labels/. Model 2 crops labelled separately (M4)."],
        ["M2", "Model 1 - locator", "done",
         "make_tiles.py -> 1161 grayscale 640x256 tiles. YOLOv8n trained on Colab: val P 0.999 / "
         "R 0.997 / mAP50 0.995. ONNX exported."],
        ["M3", "Lattice / anchor / MISSING / reject", "done",
         "src/aoi_pad/geometry.py: merge tiles (NMS), RANSAC equal-pitch lattice, anchor slot #1 via "
         "NCC match of the '+' fiducial (v2 - the leftmost-pad rule was wrong on most strips). "
         "Validated: MISSING localisation 100%, 0 rejects on 387 strips. Ported to C for the M55 "
         "(deploy/geometry/aoi_geometry.c) - 387/387 strips match bit-for-bit."],
        ["M4", "Model 2 - classifier", "done (v1)",
         "8116 pad crops from 1080p RGB (make_pad_crops.py). Labelled + Plan-A cleanup. "
         "MobileNetV2-0.5 trained: test AUC 0.94 (section 8). INT8 + review-bucket relabel still to do."],
        ["M5", "End-to-end pipeline (PC)", "done",
         "scripts/infer.py: 1080p -> strip -> tiles -> Model 1 -> geometry -> 21 crops -> Model 2 -> "
         "green/red annotated strip. scripts/eval_e2e.py scores it on the test split: NG-recall 0.92, "
         "good-recall 0.76, balanced-acc 0.84 (section 8)."],
        ["M6", "Deploy to STM32N6570-DK (PC-fed)", "done",
         "Model 1 + Model 2 INT8 + their C (network / network_cls) done, both wired into "
         "Phase3_ObjectDetection_Pad main.c, 2-network CubeIDE build passes headless (0 errors). "
         "aoi_geometry.c integrated (not just written) - Model 1 x3 -> merge -> aoi_solve -> "
         "MISSING report confirmed on real hardware. Model 2 weights moved to absolute_mode NOR "
         "(2nd .mpool, 0x70700000) after the AI-Studio-default relative_mode build overflowed "
         "internal SRAM by ~584 KiB - see section 14. The dev-time PC->board USB link had an "
         "unresolved throughput stall (section 14); it stopped mattering when M7 removed the PC "
         "from the loop. The app itself still runs from SRAM, loaded over SWD - only the weights "
         "live in NOR, so XIP-from-NOR boot remains open."],
        ["M7", "Camera on the board (Phase 4)", "done",
         "Phase 2's USB-host MJPEG path merged into the Phase 3 firmware: the board is the USB "
         "host, the PC link is gone. Live 1280x720 preview at 29 fps, one 1920x1080 still per "
         "button press, Model 1 + geometry + Model 2 on it, ~1.1 s press-to-verdict. Adds "
         "automatic field-of-view recognition and die pad numbering (1-21 or 33-53), boxes fitted "
         "to the pad lattice, and the Model 1 DFL-float fix. See section 15."],
    ]),

    ("h1", 11, "Repo and environments"),
    ("code",
     "Phase3_ML_training/\n"
     "  config/project.yaml         every constant\n"
     "  src/aoi_pad/{config,geometry,frame}.py   config loader, M3 lattice/anchor, strip<->frame map\n"
     "  scripts/\n"
     "    crop_strips.py            interactive 1732x256 strip crop (OpenCV GUI)\n"
     "    import_roboflow.py        Roboflow OBB export -> data/annotations/strip_labels/\n"
     "    make_tiles.py             strip -> 3x 640x256 grayscale tiles + label remap (Model 1)\n"
     "    eval_geometry.py / eval_dets.py   M3 validation (GT labels / real Model-1 dets)\n"
     "    make_pad_crops.py         21 wired-pad crops per strip from 1080p RGB (Model 2)\n"
     "    rank_strips.py            score strips by corrosion (labelling order)\n"
     "    label_pad_crops.py        GOOD/NG crop tagger (OpenCV GUI); --only ng/auto/review\n"
     "    relabel_ng_planA.py / split_model2.py / pack_model2.py   M4 label cleanup + split + zip\n"
     "    infer.py                  M5 end-to-end pipeline\n"
     "  notebooks/  train_model1_colab.ipynb, train_model2_colab.ipynb, dump_dets_colab.ipynb\n"
     "  model/  model1_yolov8n_v1/, model2_mobilenetv2_050_v1/   (weights gitignored)\n"
     "  data/  (blobs gitignored)   raw / work_1080p / strips / pad_crops / datasets\n"
     "         manifest/            strips.csv, strip_dets.json, pad_crops.csv, pad_preds.json\n"
     "  docs/                       this plan (md + html + docx + build_docs.py),\n"
     "                              the difficulties report, docs/README.md (the .docx are\n"
     "                              the master copies - edit them in Word, see README)\n"
     "\n"
     "Phase4_OnBoardCam_AOI/        the deployed firmware (own git repo, no remote)\n"
     "  Application/STM32N6570-DK/\n"
     "    Src/main.c                boot, clocks, LCD, the AOI thread, result presentation\n"
     "    Camera/                   USB host + video class, JPEG/LCD path, TCPP03 VBUS, TIM6 tick\n"
     "    AOI/                      geometry (lattice, FOV, anchor, fitted boxes), Model 2 pre/post,\n"
     "                              and the host-side Python tools (crops for labelling, box and\n"
     "                              quantisation measurements)\n"
     "  Model/                      both networks' generated C + weights (weights gitignored)\n"
     "  docs/PHASE4_FIRMWARE.md     how the firmware works; PHASE4_PLAN.md = dated work log"),
    ("table", ["Task", "Env", "Notes"], [
        ["GUI tools, labelling, data prep", "base (E:\\app, py3.13)",
         "OpenCV 4.13 with GUI + onnxruntime 1.29 + python-docx. 'conda deactivate' then run."],
        ["Local training / quick tests", "ai_env (py3.10)", "torch CPU + torchvision + timm."],
        ["Real training (Model 1, Model 2)", "Colab", "no local NVIDIA GPU; upload the dataset zip, run the notebook."],
    ]),

    ("h1", 12, "Open questions"),
    ("ul", [
        "Model 2's labels: 2567 GOOD assigned automatically + 580 auto-flipped against 749 by hand. "
        "Re-labelling those is the main lever on accuracy (section 8) and is the project's next task.",
        "Model 2 'review' bucket (846 crops) set aside from training - a v2 relabel could recover them.",
        "Per-crop channel normalization removes colour, so a faint uniform discolouration is a weak "
        "cue for Model 2. If that class matters, revisit the normalization.",
        "How many die layouts beyond the two seen (01-20, 33-53)? The field-of-view recogniser in "
        "section 15 assumes exactly these two, and says 'undecided' rather than guessing on anything "
        "else - but a third layout would need its own rule.",
        "6 of 387 strips don't recover 21/21: 3 have wired pads cropped off the strip edge, 3 have "
        "the last pads so corroded that neither the labeller nor Model 1 marked them (correctly "
        "reported MISSING -> human review). Now that the board owns the framing, the operator "
        "centring the pad row in the on-screen guide box covers the first three.",
        "The application still runs from SRAM over SWD. For a station that survives a power cut on "
        "its own, the signed app has to boot XIP from NOR.",
    ]),

    ("h1", 13, "Next steps"),
    ("ol", [
        "Re-label Model 2's automatic labels, retrain, and re-sweep the threshold. Everything else "
        "about Model 2 is downstream of this.",
        "Build a board-captured, hand-labelled test set (board_pad_crops.py) and judge the retrained "
        "model on it, not only on PC photos.",
        "Decide the capture/preview trade-off with the instrumentation already in the firmware: "
        "~430 ms of the ~510 ms capture is the camera switching to 1080p and delivering a whole "
        "frame, so running it at 1080p continuously would buy most of that back at the cost of "
        "preview frame rate (7 ms -> ~40 ms per decoded frame).",
        "Split the firmware's main.c: move the inspection block into its own module with a small "
        "interface, so the pipeline can be tested off-board, and restore a host-side unit test for "
        "the geometry (the FOV, anchor and fitted-box code added in Phase 4 has none).",
        "XIP-from-NOR boot for the application itself.",
    ]),

    ("h1", 14, "M6 firmware bring-up - USB dev link + bugs found"),
    ("p", "Phase3_ObjectDetection_Pad has no USB-host+UVC driver for the real HY-6110 camera yet "
          "(that's its own, separately-sized integration - see the sibling Phase2_cam_connect_board "
          "repo, which already has a working USB-host MJPEG capture path that a future pass should "
          "port in). Until then, a laptop stands in for the camera: a USB-device CDC-ACM virtual COM "
          "port on the board, fed by Tools/pc_send_webcam.py (in Phase3_ObjectDetection_Pad) "
          "grabbing the HY-6110 over USB UVC on the PC side."),
    ("h2", "Wire protocol"),
    ("p", "Two frame types share the one CDC-ACM link, told apart by a 4-byte magic: a small "
          "640x360 RGB live-preview frame streamed continuously (for the on-screen alignment guide "
          "box), and a 1920x1080 RGB hi-res still sent once per CAPTURE button press (the board "
          "writes a 1-byte request back over the same link; the PC pauses the live stream, sends "
          "one still, resumes). The board crops its own fixed 1732x256 ROI out of the hi-res frame "
          "- the PC no longer pre-crops a strip, correcting section 10's older M6 assumption."),
    ("h2", "Bugs found and fixed on real hardware"),
    ("ul", [
        "USB1_OTG_HS PCD init copied from a working reference never called HAL_PCD_Start() - the "
        "device enumerated (Windows showed a COM port) but never actually began signalling the "
        "host, so nothing worked despite looking configured.",
        "ux_user.h was missing UX_DEVICE_BIDIRECTIONAL_ENDPOINT_SUPPORT. CDC-ACM's bulk IN (0x81) "
        "and bulk OUT (0x01) share endpoint NUMBER 1 (standard for the class) - without this define "
        "the STM32 USBX port aliases IN and OUT onto the same tracking slot, endpoint creation for "
        "the second one silently fails, and USBD_CDC_ACM_Activate() never fires - enumeration still "
        "succeeds (SET_CONFIGURATION ACKs at the protocol level before the failure), so this looks "
        "identical to a working device from the host side.",
        "The USB1 HS PHY needs HSE as its clock source, but this project runs entirely off HSI and "
        "never turned HSE on - HAL_RCCEx_PeriphCLKConfig for the PHY silently produced no valid "
        "clock and the app hung with zero UART output. Fixed by enabling HSE as a second oscillator "
        "(PLLState = NONE) without touching the existing HSI-based system clock.",
        "Large locals (a per-tile detection-box array, the merged/geometry buffers) declared inside "
        "main()'s single stack frame, combined with aoi_geometry.c's own several-KB-deep call chain "
        "(aoi_fit_lattice), overflowed the 16 KB stack - just corrupted enough state to bus-fault "
        "the NPU on the next inference (BUSIF0/1 ERR, ATON IRQ assert), not a clean crash. Fixed by "
        "making those buffers static and raising _Min_Stack_Size to 24 KB.",
        "Model 2's weights blob (network_cls_atonbuf.xSPI2.c, ~700 KB), regenerated in the "
        "AI-Studio-default relative_mode, compiled straight into .rodata (-> internal SRAM, only "
        "~1 MB total) instead of NOR - overflowed by ~584 KB, plus undefined ec_copy_blob/ec_reloc "
        "(needs Middlewares/stedgeai-lib/Npu/ll_aton/ecloader.c linked, easy to miss since Model 1 "
        "doesn't need it). Fixed the same way ML_training's own M6 work independently found: "
        "regenerate with a second .mpool targeting absolute_mode NOR (0x70700000), matching Model "
        "1's pattern.",
        "STM32CubeIDE headless builds (any -import, regardless of the -data workspace path) always "
        "write into the project's own physical Debug/ folder, not the importing workspace - useful "
        "(a scripted clean build reliably fixes a stale/incremental-build state without touching the "
        "IDE), but also means two people/sessions building the same project concurrently share one "
        "output directory.",
    ]),
    ("h2", "Flash address map (matches Model 1's existing pattern)"),
    ("table", ["Blob", "Address", "Source"], [
        ["Signed app binary", "0x70100000", "STM32_SigningTool_CLI -t ssbl"],
        ["Model 1 (network) weights", "0x70380000", "Model/STM32N6570-DK/network_data.hex"],
        ["Model 2 (network_cls) weights", "0x70700000", "Model/cls, 2nd .mpool, absolute_mode"],
        ["ecblob (ec_copy_blob/ec_reloc)", "0x71380000", "Middlewares/stedgeai-lib .../ecloader.c"],
    ]),
    ("h2", "Open bug - live-preview USB stall"),
    ("p", "Not yet resolved: the continuous live-preview stream starts (sometimes a capture "
          "round-trip succeeds, once measured at 0.78s for the 1920x1080 still) but then degrades "
          "to a near-standstill and the PC's write() eventually times out, even at 1 fps - so it is "
          "not a bandwidth ceiling, something stops draining the OUT endpoint. Current hypothesis "
          "being tested: the standalone (non-RTOS) USBX memory pool (usbx_mem_pool, was 24 KB) leaks "
          "a little per transfer in the less battle-tested read/write '_run' state machines; bumped "
          "to 256 KB and moved to PSRAM as a test - if that delays the stall instead of preventing "
          "it, the leak theory is confirmed and the actual leak site still needs finding."),
    ("p", "Closed by removal: M7 made the board the USB host and deleted the PC link, so this stall "
          "no longer exists in the product. It is kept here because the bug list above is the "
          "record of what this hardware does when a detail is wrong.", "ink2"),

    ("h1", 15, "M7 - the camera on the board (Phase 4)"),
    ("p", "Phase 2 (Phase2_cam_connect_board) had proved the board could be the USB host for the "
          "HY-6110: 1280x720 MJPEG at 29 whole frames/s with a hardware-decoded live preview. M7 "
          "merged that into the Phase 3 AOI firmware. The result, Phase4_OnBoardCam_AOI, is the "
          "deployed station: no PC, no CDC link, no pc_send_webcam.py."),
    ("table", ["Stage of one inspection", "Time on the board"], [
        ["switch the camera to 1080p and wait for a whole frame", "~430 ms"],
        ["hardware JPEG decode + DMA2D YCbCr -> RGB888", "78 ms"],
        ["strip crop + three tile extracts", "18 ms"],
        ["Model 1, three tiles (NPU)", "216 ms"],
        ["geometry, field of view, fitted boxes", "27-48 ms"],
        ["Model 2, 21 pads (NPU)", "235 ms"],
        ["button press -> verdict on the LCD", "~1.0-1.15 s"],
    ]),
    ("h2", "What M7 added beyond porting"),
    ("lead", "Automatic field-of-view recognition",
     "The station has to name pads on the die (1-21 or 33-53), and getting that wrong is worse than "
     "refusing. Two independent cues decide it: which side the dummy (no bond wire) pads sit on, and "
     "which side the printed fiducial is on - an 'L' before pad 1, a '+' after pad 53. Over the 387 "
     "training strips the two cues agreed 309/309 times where both decided, and together decided "
     "382/387; a disagreement reports 'FOV ?' and slot labels s1..s21 instead of a plausible wrong "
     "pad number. Verified on the board in both windows."),
    ("lead", "Pad 1 anchored from the printed mark",
     "Section 9's '+ mark, never count from the left' rule, measured and generalised: pad 1's centre "
     "sits 0.797 pitch right of the 'L' (spread 0.774-0.814 over 142 strips) and the '+' sits 0.807 "
     "pitch right of pad 53 (0.793-0.821 over 162). A pad is one pitch wide, so rounding has ~0.3 "
     "pitch of slack. The bond-wire run is the fallback, the old left-walk the last resort - it was "
     "seen shifting every pad number by three when the wire test missed the bent traces of pads 1-3."),
    ("lead", "Boxes fitted to the pad lattice",
     "The pads are lithographic: their centres lie on a straight equal-pitch line to 1.4 px and "
     "their widths agree to ~2 px, while individual Model 1 boxes wander. The firmware fits a "
     "least-squares line through the located slots (x and y, so die tilt is kept) and uses the "
     "median box size, for the drawing and for Model 2's crop alike. Model 1 still decides which "
     "pads are present. Worst box error on the board fell from 8.3 px to 4.9 px in centre and from "
     "12.9 px to 2.9 px in width; with the DFL-float Model 1 the raw scatter is 0.91 px."),
    ("lead", "Tile-seam handling",
     "The three 640-px tiles overlap by 94 px. A pad straddling a tile's inner edge gets a cut-off "
     "box in that tile and NMS sometimes kept it - one pad was boxed 22 px wide instead of 45. Such "
     "boxes are now demoted, and among two whole copies the one from the tile where the pad sits "
     "further from the border wins."),
    ("h2", "Bugs found on hardware that the PC path could never have shown"),
    ("ul", [
        "HAL_TIM_PeriodElapsedCallback is __weak and empty: the HAL tick never advanced and the "
        "first HAL_Delay() in bring-up never returned - total UART silence.",
        "TICK_INT_PRIORITY was 15, the same priority as PendSV, and ThreadX idles inside PendSV: the "
        "tick interrupt was starved down to 100 Hz.",
        "The USB PHY is clocked from HSE, which Phase 3's HSI-only clock tree never starts.",
        "The D-cache versus the OTG controller's DMA: the USBX pool must be MPU non-cacheable - but "
        "only the pool, because covering the whole SRAM bank made an unrelated pixel scaler 4-6x slower.",
        "High-bandwidth isochronous needs the patch on the HAL side as well as in USBX, otherwise no "
        "payload exceeds 1024 B and no MJPEG frame ever completes.",
        "USBX's video class frees a configuration descriptor it only borrows from the device - a "
        "double free on every camera removal, after which the host completed no isochronous transfer "
        "until an MCU reset. This was the recurring 'the camera has wedged'.",
        "Model 2 resampled its crops with nearest-neighbour where training used bilinear (section 8).",
    ]),
    ("h2", "Operating it"),
    ("p", "USER1 captures and inspects; a second press returns to the live preview. Over the debug "
          "console (921600 8N1) 'c' is a virtual button press, 'q' parks the camera so the MCU can "
          "be reflashed without wedging its bridge, 'v' power-cycles CN18's VBUS, and 0/1/2 leave "
          "the field of view automatic or force it. The log carries the two FOV cues, the per-pad "
          "P(NG) percentages and the stage timings, which is what made the measurements in this "
          "document possible without a debugger."),
    ("p", "Full firmware documentation - architecture, memory map, the constants and where to change "
          "them, the SWD diagnostics, the local patches inside ST's middleware - is "
          "Phase4_OnBoardCam_AOI/docs/PHASE4_FIRMWARE.md.", "ink2"),
]


# ------------------------------------------------------------------ docx renderer
def save_guarded(doc, name: str) -> Path:
    """Never overwrite the .docx the user edits in Word.

    From 2026-09-21 the .docx IS the master: it is edited by hand in Word, and
    this script is kept for the record and for regenerating the .md / .html
    views. If the .docx is already there, the fresh render goes to
    docs/generated/<date>_<name> instead and the master is left alone - merge by
    hand, or ask for the edit to be applied to the .docx directly (python-docx
    can edit it in place without losing the Word formatting)."""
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

    return save_guarded(doc, "AOI_Plan_updated.docx")


# ------------------------------------------------------------------ markdown renderer
def emit_md(content: list) -> Path:
    lines: list[str] = []
    for block in content:
        k = block[0]
        if k == "title":
            lines += [f"# {block[1]}", ""]
        elif k == "meta":
            lines += [f"*{block[1]}*", ""]
        elif k == "h1":
            lines += ["", f"## {block[1]}. {block[2]}", ""]
        elif k == "h2":
            lines += ["", f"### {block[1]}", ""]
        elif k == "p":
            lines += [block[1], ""]
        elif k == "lead":
            lines += [f"**{block[1]}** &nbsp; {block[2]}", ""]
        elif k == "ul":
            lines += [f"- {it}" for it in block[1]] + [""]
        elif k == "ol":
            lines += [f"{i}. {it}" for i, it in enumerate(block[1], 1)] + [""]
        elif k == "code":
            lines += ["```", block[1], "```", ""]
        elif k == "table":
            headers, rows = block[1], block[2]
            hdr = [h or "&nbsp;" for h in headers]
            lines += ["| " + " | ".join(hdr) + " |",
                      "| " + " | ".join("---" for _ in headers) + " |"]
            for row in rows:
                lines.append("| " + " | ".join(str(c).replace("\n", " ") for c in row) + " |")
            lines.append("")
    out = HERE / "AOI_PLAN.md"
    out.write_text("\n".join(lines).strip() + "\n", encoding="utf-8")
    return out


# ------------------------------------------------------------------ html renderer
_CSS = """
:root{--accent:%s;--ink:#1b2227;--ink2:%s;--line:#dfe4e6;--bg:#fbfbf9;--code:#f2f4f3}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--ink);
 font:16px/1.62 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,Helvetica,Arial,sans-serif}
main{max-width:820px;margin:0 auto;padding:56px 24px 96px}
h1.title{font-size:2rem;margin:0 0 4px;letter-spacing:-.01em}
p.meta{color:var(--ink2);font-style:italic;margin:0 0 30px}
h2{font-size:1.28rem;color:var(--accent);border-bottom:2px solid var(--line);
 padding-bottom:5px;margin:44px 0 14px;letter-spacing:-.01em}
h3{font-size:1.02rem;color:var(--accent);margin:26px 0 8px}
p{margin:0 0 12px}
ul,ol{margin:0 0 14px;padding-left:22px}li{margin:4px 0}
.lead b{color:var(--ink)}
pre{background:var(--code);border:1px solid var(--line);border-radius:6px;
 padding:12px 14px;overflow-x:auto;font:12.5px/1.5 ui-monospace,"SF Mono",Menlo,Consolas,monospace}
table{border-collapse:collapse;width:100%%;margin:6px 0 20px;font-size:14px}
th,td{border:1px solid var(--line);padding:7px 10px;text-align:left;vertical-align:top}
th{background:#eef2f2;font-weight:600}
tr:nth-child(even) td{background:#f6f8f7}
""" % (ACCENT, INK2)


def emit_html(content: list) -> Path:
    esc = _html.escape
    body: list[str] = []
    for block in content:
        k = block[0]
        if k == "title":
            body.append(f'<h1 class="title">{esc(block[1])}</h1>')
        elif k == "meta":
            body.append(f'<p class="meta">{esc(block[1])}</p>')
        elif k == "h1":
            body.append(f'<h2>{block[1]}. {esc(block[2])}</h2>')
        elif k == "h2":
            body.append(f"<h3>{esc(block[1])}</h3>")
        elif k == "p":
            cls = ' style="color:var(--ink2);font-size:14px"' if len(block) > 2 else ""
            body.append(f"<p{cls}>{esc(block[1])}</p>")
        elif k == "lead":
            body.append(f'<p class="lead"><b>{esc(block[1])}</b> &nbsp; '
                        f'<span style="color:var(--ink2)">{esc(block[2])}</span></p>')
        elif k == "ul":
            body.append("<ul>" + "".join(f"<li>{esc(it)}</li>" for it in block[1]) + "</ul>")
        elif k == "ol":
            body.append("<ol>" + "".join(f"<li>{esc(it)}</li>" for it in block[1]) + "</ol>")
        elif k == "code":
            body.append(f"<pre>{esc(block[1])}</pre>")
        elif k == "table":
            headers, rows = block[1], block[2]
            th = "".join(f"<th>{esc(h)}</th>" for h in headers)
            trs = "".join("<tr>" + "".join(f"<td>{esc(str(c))}</td>" for c in row) + "</tr>"
                          for row in rows)
            body.append(f"<table><thead><tr>{th}</tr></thead><tbody>{trs}</tbody></table>")
    doc = (f"<!doctype html><html lang=en><head><meta charset=utf-8>"
           f"<meta name=viewport content='width=device-width,initial-scale=1'>"
           f"<title>Bond-Pad AOI - Full Plan</title><style>{_CSS}</style></head>"
           f"<body><main>{''.join(body)}</main></body></html>")
    out = HERE / "aoi_plan.html"
    out.write_text(doc, encoding="utf-8")
    return out


if __name__ == "__main__":
    for fn in (emit_docx, emit_md, emit_html):
        print("wrote", fn(CONTENT))
