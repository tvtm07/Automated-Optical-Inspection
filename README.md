# Edge AI for Bond Pad Inspection

**A two-stage automated optical inspection (AOI) system for display-driver IC bond pads, combining deep learning, geometric reasoning, and embedded inference on the STM32N6570-DK.**

The system locates a row of bond pads, assigns pad positions, and classifies each pad as **GOOD** or **NG** (defective). The project covers dataset auditing, transfer learning, ONNX export, INT8 evaluation, and integration with C firmware running on the Neural-ART NPU.

**Highlights:** 94.01% float classifier test accuracy · 92.35% INT8 ONNX test accuracy · 21/21 pads located in a recorded board test · 467 ms combined model execution in that test.

> Classification metrics are measured on held-out pad crops. The board result is a one-image functional test; its timing excludes image transfer and other pipeline overhead.

## System Overview

```mermaid
flowchart TD
    A[1920 × 1080 RGB image] --> B[Locate pad-row ROI and extract grayscale strip]
    B --> C[Split into three overlapping tiles]
    C --> D[Model 1: YOLOv8n INT8 pad detection]
    D --> E[Merge detections and fit pad lattice]
    E --> F[Assign 21 pad positions and identify field of view]
    F --> G[Extract RGB crops from original image]
    G --> H[Resize to 128 × 128 and normalize per crop]
    H --> I[Model 2: MobileNetV2-0.5 INT8 GOOD / NG]
    I --> J[LCD overlay and per-pad inspection results]
```

The firmware combines learned detection with pad-row geometry rather than relying on detection boxes alone. It merges overlapping detections, fits an equal-pitch lattice using RANSAC-based geometry, and uses bond-wire and fiducial cues to support the two fields of view: pads **1–21** and **33–53**.

The handoff includes an earlier direct USB-camera implementation and a later **UART image-injection build**. The latest Model 2 package was checked on hardware using UART input on **20 November 2026**. UART allows repeatable tests with saved images without requiring the inspection camera.

## Technical Work

- **Dataset auditing:** join three annotators' CSV files by `stem + pad_index`, validate image paths, check image hashes, and generate disagreement reports. The audit identified 2,217 label differences against the earlier row-based merge across 8,091 comparable images.
- **Label consensus:** retain samples with at least two matching GOOD/NG votes; exclude unresolved samples. Give unanimous labels more training weight than 2-of-3 votes.
- **Leakage prevention:** group crops by original image before splitting, keep all pads from one image in one split, and check for overlapping image hashes.
- **Transfer learning:** fine-tune ImageNet-pretrained MobileNetV2-0.5 with class weighting, label smoothing, light geometric augmentation, AdamW, and cosine learning-rate decay.
- **Evaluation:** select checkpoints and decision thresholds on validation data; report balanced accuracy, NG recall, ROC-AUC, confusion matrices, and false accepts on held-out test data.
- **Deployment validation:** compare PyTorch with ONNX Runtime, evaluate quantization-induced score shifts, and check C preprocessing against reference tensors.
- **Embedded integration:** run two networks with matching model metadata, quantization parameters, memory placement, and weight CRC checks; display per-pad results on the board LCD.
- **Host tooling:** transfer full-resolution RGB images over a UART protocol with chunk sequence numbers, CRC32, acknowledgments, and retries.

## Dataset and Training

The classifier dataset contains **8,116 pad crops from 387 original images**, annotated by three people. After consensus filtering, **8,101 crops** remain: **3,126 GOOD** and **4,975 NG**. Fifteen unresolved samples are excluded.

| Split | Original images | Pad crops | GOOD | NG |
| --- | ---: | ---: | ---: | ---: |
| Train | 277 | 5,801 | 2,230 | 3,571 |
| Validation | 55 | 1,149 | 447 | 702 |
| Test | 55 | 1,151 | 449 | 702 |

Splits use `StratifiedGroupKFold` with seed 42 and original-image groups. Calibration uses **256 training crops**, balanced across the two classes. Validation and test images are excluded from calibration.

| Classifier setting | Value |
| --- | --- |
| Backbone | `mobilenetv2_050.lamb_in1k` with a two-class head |
| Parameters | 690,242 |
| Input | RGB, NCHW, `1 × 3 × 128 × 128` |
| Output | Two logits; softmax gives `P(NG)` |
| Labels | GOOD = 0, NG = 1 |
| Preprocessing | Bilinear resize; per-crop, per-channel mean/std normalization |
| Optimizer | AdamW; backbone LR `1e-4`, head LR `3e-4` |
| Schedule | Three head-only warmup epochs, then full fine-tuning with cosine decay |
| Training run | Batch 64; 40 epochs; selected checkpoint at epoch 30 |
| Recorded environment | Python 3.14, PyTorch 2.10.0 + CUDA 12.6, Quadro T1000 |

Preprocessing follows the firmware contract: divide RGB values by 255, then normalize each channel using that crop's population mean and standard deviation, with a standard-deviation floor of `0.001`. It does **not** use ImageNet mean/std normalization.

Details: [training and dataset audit report](model%202%20training/retrain_20261101/BAO_CAO_TRAIN_MODEL2.md) and [recorded training configuration](model%202%20training/retrain_20261101/artifacts/training_config.json).

## Results

### Held-out classifier evaluation

Both models below are evaluated on the same **1,151 test crops**. Each operating threshold is selected on validation data, independently of the test set.

| Model | P(NG) threshold | Test accuracy | Balanced accuracy | NG recall | ROC-AUC |
| --- | ---: | ---: | ---: | ---: | ---: |
| Float32 | 0.445 | **94.01%** | **94.12%** | 93.59% | 0.9829 |
| ST per-channel INT8 QDQ ONNX | 0.720 | **92.35%** | **92.93%** | 90.31% | 0.9770 |

The float model has **45 NG → GOOD** errors and **24 GOOD → NG** errors. The INT8 model at threshold 0.720 has **68 NG → GOOD** and **20 GOOD → NG** errors. Quantization changes the score distribution, so the float threshold cannot simply be reused. For comparison, INT8 at threshold 0.500 achieves **96.58% NG recall**, with 24 NG → GOOD and 78 GOOD → NG errors.

These INT8 metrics come from **ONNX Runtime CPU evaluation of the QDQ graph**, not a full test-set evaluation of generated C on the board.

![Float classifier confusion matrix](model%202%20training/retrain_20261101/artifacts/confusion_matrix.png)

*Saved float classifier confusion matrix. See the [evaluation JSON](model%202%20training/retrain_20261101/artifacts/evaluation.json) for exact counts, thresholds, and confidence intervals.*

### Export and firmware checks

- PyTorch versus float ONNX: **zero decision disagreements** across 2,300 validation + test crops; maximum absolute logit difference approximately `1.82e-4`.
- Integrated C preprocessing versus the QDQ reference: maximum input difference **1 INT8 level**, with **99.99996108%** of input elements matching across 2,300 crops and no decision changes at threshold 0.720 in reference evaluation.
- Recorded firmware build: **493/493 compilation units** and ELF linking completed; the package records eight passing UART protocol tests.
- Integrated Model 2 weights: **696,960 bytes**; activation workspace: **256 KiB**.

References: [quantized model evaluation](model%202%20training/retrain_20261101/quantized_validation/BAO_CAO_INT8.md) and [integrated firmware validation](Phase4_AOI_BanGiao/Phase4_AOI_BanGiao/Binary_AOI_Model2_20261102/README.md).

### Recorded hardware test

On **20 November 2026**, the updated application and Model 2 weights were flashed and verified, followed by a cold boot from external NOR and one full-resolution image test over UART.

| Measurement | Recorded result |
| --- | --- |
| Board | STM32N6570-DK |
| Input | 1920 × 1080 RGB888, 6,220,800 bytes |
| Pads located | **21 / 21** |
| Model 1 execution | **266 ms** |
| Model 2 execution for the pad row | **201 ms** |
| Combined model execution | **467 ms** |
| Classifier output | 18 GOOD / 3 NG at threshold 0.720 |

The 18/3 result is the model's output, not independently verified ground truth. The recorded host test took **75.7 seconds** including UART transfer and processing; 467 ms is the sum of the two model timings only.

Evidence: [hardware test record](Phase4_AOI_BanGiao/Phase4_AOI_BanGiao/Binary_AOI_Model2_20261102/hardware_test_20261120/AOI_Model2_Image_Test_20261120.json).

## Repository Layout

```text
AOI/
├── README.md
├── model 2 training/
│   ├── anh/                         # Pad crop dataset
│   ├── nhan_nguoi1.csv              # Annotator 1 labels
│   ├── nhan_nguoi2.csv              # Annotator 2 labels
│   ├── nhan_nguoi3.csv              # Annotator 3 labels
│   └── retrain_20261101/
│       ├── train.py                 # Audit, split, fine-tune, evaluate
│       ├── export_model.py          # ONNX export and reference checks
│       ├── predict_pad.py           # Float ONNX inference on pad crops
│       ├── artifacts/               # Weights, splits, metrics, plots, NPZ
│       ├── quantized_validation/    # INT8 evaluation and predictions
│       └── stedgeai_generated_20261102/
├── MODELS/                          # Earlier ST-generated model packages
├── Phase4_AOI_BanGiao/
│   └── Phase4_AOI_BanGiao/
│       ├── DOC_TRUOC.md             # Hardware handoff and boot guidance
│       ├── Binary_AOI_Model2_20261102/
│       ├── Binary_UART_ImageInjection/
│       └── SourceCode/
│           ├── Application/         # AOI, geometry, capture, LCD firmware
│           ├── Model/               # Generated networks and configuration
│           ├── send_image.py        # PC-to-board UART image transfer
│           ├── tests/               # Protocol and integration checks
│           ├── tools/               # Build, package, and flash scripts
│           └── docs/                # Firmware architecture and interfaces
└── BaoCao_AOI_BanGiao/
    └── BaoCao_AOI/                   # Project reports and report generators
```

## Clone the Project

```powershell
git clone --recurse-submodules https://github.com/tvtm07/Automated-Optical-Inspection.git
Set-Location Automated-Optical-Inspection
```

The STM32CubeN6 SDK is included as a pinned Git submodule, with its own nested driver and middleware submodules. If you cloned without `--recurse-submodules`, run `git submodule update --init --recursive` before building firmware. Virtual environments, NumPy caches, temporary object files, and local backup snapshots are excluded from this repository; model artifacts and evaluation figures are retained.

## Run the Classifier on a PC

The commands below use **Windows PowerShell**, starting in the repository root. The saved environment uses Python 3.14 and CUDA 12.6 PyTorch packages; exact training dependencies are listed in `requirements-training.txt`.

```powershell
py -3.14 -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r "model 2 training/retrain_20261101/requirements-training.txt"
.\.venv\Scripts\python.exe -X utf8 "model 2 training/retrain_20261101/predict_pad.py" "model 2 training/anh/img_0000_pad01.jpg"
```

This uses the saved float ONNX model and deployment contract under `artifacts/`. It prints JSON containing `p_good`, `p_ng`, the threshold, and the predicted class. Supply an **already-cropped pad image**; this script does not run detection on a complete inspection frame.

For retraining, use a new run directory alongside `retrain_20261101`, following the [training report](model%202%20training/retrain_20261101/BAO_CAO_TRAIN_MODEL2.md). The script prevents overwriting a completed run and expects the pinned pretrained checkpoint in the Hugging Face cache. The report documents the checkpoint revision and required files.

## Run the UART Board Demo

Hardware: **STM32N6570-DK**, ST-LINK USB connection, and the matching firmware/model weights. STM32CubeProgrammer is required for flashing; STM32CubeIDE and the ARM toolchain are used for firmware development.

The latest update package expects a board with the working FSBL and Model 1 already installed. Follow the [package instructions](Phase4_AOI_BanGiao/Phase4_AOI_BanGiao/Binary_AOI_Model2_20261102/README.md) and [hardware handoff](Phase4_AOI_BanGiao/Phase4_AOI_BanGiao/DOC_TRUOC.md) for prerequisites, flash verification, and boot-switch settings. Application and Model 2 weights must be updated together.

After flashing the matching package, set both boot switches to **L**, disconnect all power for 15 seconds, and reconnect. From the repository root:

```powershell
Set-Location "Phase4_AOI_BanGiao/Phase4_AOI_BanGiao/SourceCode"
python -m pip install -r requirements-host.txt
python send_image.py --list-ports
python send_image.py anh_test.jpg --port COM5
```

Replace `COM5` with the detected board port, close other programs using that port, and press **USER1** while the script waits for the handshake. The board receives the image, runs inspection, and displays the result. Press USER1 again to leave the frozen result before the next capture. Transfer uses **921600 bps, 8N1**; a full image takes over a minute to transmit.

See [UART image-injection documentation](Phase4_AOI_BanGiao/Phase4_AOI_BanGiao/SourceCode/docs/UART_IMAGE_INJECTION.md) for remote triggering, protocol details, and troubleshooting.

## Scope and Limitations

- Test labels are annotator consensus; they have not all been independently verified by a production QA expert.
- Grouping by source image reduces crop-level leakage, but does not establish generalization to other factories, cameras, dies, or lighting conditions.
- The latest board record verifies one-image functionality and cold boot. A full labeled board benchmark is still needed to measure deployed accuracy and latency distributions.
- The camera implementation targets the HY-6110 USB UVC camera. The current UART demo uses saved images and does not require that camera.
- Some older reports describe earlier firmware or classifiers. Use the latest integrated package for current Model 2 settings. Its generated code uses the ST Edge AI 4.0.1 runtime-compatible toolchain; the separate 4.1 generation package is not a drop-in replacement.

## Technology and Attribution

**AI / data:** Python, PyTorch, timm, NumPy, pandas, scikit-learn, ONNX, ONNX Runtime, Pillow, Matplotlib.

**Embedded / tooling:** C, STM32N6, Neural-ART NPU, ST Edge AI, STM32CubeIDE, STM32CubeProgrammer, ThreadX/USBX, PowerShell, pyserial.

The firmware builds on STMicroelectronics' STM32N6 object-detection example and includes vendor drivers, middleware, and generated runtime code. AOI-specific code and integration are documented under `SourceCode/Application/` and `SourceCode/docs/`. Preserve the included third-party copyright notices and license files; see [firmware licensing information](Phase4_AOI_BanGiao/Phase4_AOI_BanGiao/SourceCode/LICENSE.md).
