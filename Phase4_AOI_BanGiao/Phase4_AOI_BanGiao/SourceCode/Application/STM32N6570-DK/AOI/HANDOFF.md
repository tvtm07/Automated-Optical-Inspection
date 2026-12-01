# FOG AOI firmware — handoff / working notes

> **Phase 3 history.** This is the handoff inherited from Phase3_ObjectDetection_Pad
> (PC-fed images over USB CDC, 115200 console, old PSRAM addresses). For the
> Phase 4 firmware read `docs/PHASE4_FIRMWARE.md`; the pipeline, console
> (921600), tools (`Tools/`) and buffer addresses (`Tools/swd_dump.py`) changed.

Last updated: **2026-09-10**. This file is the single source of truth for anyone
picking the project up on a new machine or account. Read it top to bottom before
touching the AOI code. It lives in the repo on purpose: notes kept anywhere else
do not travel with the source.

---

## 1. What this is

On-board firmware for an **Automated Optical Inspection** rig that inspects the
bond-pad row of a display-driver IC die ("FOG AOI"). Board:
**STM32N6570-DK** (Cortex-M55 @ 800 MHz + Neural-ART NPU).

The repo is a fork of ST's `STM32N6-GettingStarted-ObjectDetection` example
(remote `origin` points at ST — **do not push there**). All AOI work is local.

### Pipeline (one USER1 press = one inspection)

```
USER1 ─▶ board asks PC for a frame ('C' byte on CDC)
PC (Tools/pc_send_webcam.py) sends one 1920×1080 RGB888 frame over USB CDC-ACM
board:
  crop fixed ROI  1732×256  centred in the 1080p frame          → aoi_strip_gray (grayscale, PSRAM)
  split into 3 tiles of 640×256, write CHW U8 planar             → Model 1 input
  Model 1  (YOLOv8n, 1 class "pad")  ×3 tiles                    → per-tile boxes
  merge tiles + NMS                                              → merged pad list (strip px)
  M3 geometry (aoi_geometry.c):
     dedup split detections
     fit equal-pitch lattice (RANSAC + LS)
     anchor slot 1 = first pad that starts a BOND-WIRE run       ← the important bit
     fill 21 numbered slots, flag MISSING
  if 21/21 present:
     Model 2 (MobileNetV2-050 INT8, GOOD/NG) on each pad crop, sampled from the 1080p frame
  draw boxes + result text on the LCD, freeze
USER1 again ─▶ back to live preview
```

The die has **two wired-pad groups** photographed as two separate FOVs:

| FOV | pads | fiducial |
|-----|------|----------|
| 1   | 1–21  | *partial* cross mark at the far **left** (before pad 1) |
| 2   | 33–53 | *small complete* cross mark at the far **right** (after pad 53) |

In FOV 2 there are ~4 **dummy** pads (no bond wire) to the left of pad 33, in
frame. The wire-anchor exists to skip them. Pads 22–32 are not in either FOV.

---

## 2. Current status (2026-09-10)

### Works
- USB enumeration, live preview (480×270 @ ~3 fps, ~1.1 MB/s), USER1-triggered
  1080p capture (~7 s, rate-paced), live resume.
- Model 1 CHW input, detects every pad (wired + dummy) accurately (±7 px).
- NN weights confirmed in NOR: Model 1 @ `0x70380000`, Model 2 @ `0x70700000`.
- Timings after optimisation: `extract≈15 ms  infer≈180 ms  solve≈3 ms  M2≈185 ms`
  (was `solve≈1100 ms` before retiring the "+" NCC search; `M2≈630 ms` before
  the `s_crop` resample).
- Box drawing: boxes are the real Model-1 detection rects (tight), not a fixed
  lattice cell. Missing slots still draw the lattice cell in red.
- **FOV 1**: anchor correct, 21 boxes on pads 1–21, 4 trailing dummies excluded.

### In progress / needs hardware verification
- **FOV 2 wire-anchor**: rewritten to an *adaptive* wire band (was a fixed
  `y = 0.68–0.98·H` band that overlapped the pad body when the die sits lower in
  the frame → every pad looked "wired" → `dummy=0`, anchor wrong).
  New method in `pad_has_wire()`: per column, walk top→bottom, and after seeing
  the pad body count rows carrying a **thin** bright streak (a wire). Validated
  offline on two real `aoi_strip_gray` dumps:
  - FOV 2 → `....WWWW…` first 4 dummy, `first wired idx = 4`  ✓
  - FOV 1 → `WWWW…….` last 4 dummy, `first wired idx = 0`  ✓
  Built (ELF 2026-09-09 21:10) but **not yet run on the board**. Next step: press
  USER1 on FOV 2, then dump `aoi_strip_gray` + read the log line
  `wire: first=N dummy=M | anchor=4`.

### Known open issues (priority order)
1. **Verify FOV 2 anchor on hardware** (above).
2. **Lattice pitch is ~1 % low** — fit returns `pitch≈66`, true `≈66.9`. The
   magenta diagnostic lines therefore drift left ~1 px/pad (≈ −20 px by pad 21).
   Green boxes are drawn at detections so they're fine. Options: derive pitch
   from the detection spacing directly, or just drop the magenta overlay.
3. **Global pad numbering** — LCD always prints "N/21" and "NG: k" in local
   1–21 numbering. FOV 2 must read 33–53. Needs FOV identification. Easiest
   signal: the cross mark (partial-left ⇒ FOV 1, small-full-right ⇒ FOV 2), or
   fall back to `aoi_wire_dbg_ndummy` (0 ⇒ FOV 1, ≥2 ⇒ FOV 2).
4. **Cross-mark detector** — not implemented. Right-FOV "+" sits ≈ 0.7·pitch past
   the last wired pad, ~15 px, mid pad-row height, isolated on substrate.
5. **Split detections** — Model 1 occasionally emits two boxes for one pad
   (e.g. x≈1080 and x≈1102). `dedup_sorted()` (merge centres < 0.45·pitch) added;
   confirm it's enough across captures.
6. **Model 2 threshold** — `AOI_M2_THR = 0.50`. NG counts now 0–3/21; needs
   ground-truth labelling to calibrate.
7. **LCD diagnostic clutter** — magenta lattice lines + gray raw-detection boxes
   are debug aids drawn in `main.c` after the result section. Remove once
   geometry is trusted (user asked for a clean LCD; PuTTY debug text is fine).
8. **Combined per-chip report** — each capture stands alone; no "chip X: pads
   1–21 OK, 33–53 2 NG" roll-up yet. Capture order does not matter (stateless).
9. **On-board camera path** — direct HY-6110 sensor → board, no PC. Deferred at
   the time this file was written; delivered in Phase 4 (see `docs/PHASE4_FIRMWARE.md`).
   MJPEG 1080p + HW-JPEG-decode preview was proven first in the `Ux_Host_VIDEO`
   standalone work.

---

## 3. Key files

| File | Role |
|------|------|
| `Application/STM32N6570-DK/Src/main.c` | superloop, capture state machine, LCD, both NN loops, diagnostic overlay. AOI block ≈ lines 380–660; helpers `Draw_StripRect` / `Display_FrozenStrip` ≈ 1010–1070 |
| `Application/STM32N6570-DK/AOI/aoi_geometry.c/.h` | M3: NMS/merge, dedup, lattice fit, **bond-wire anchor** (`pad_has_wire`, `find_wired_first`, `anchor_slot1`), slot assignment, `aoi_solve` |
| `Application/STM32N6570-DK/AOI/aoi_model2.c/.h` | Model 2 crop resample (`s_crop`), per-crop norm, int8 quant, softmax → P(NG) |
| `Application/STM32N6570-DK/AOI/plus_template.h` | "+" NCC template — **no longer used** (search retired), kept for reference |
| `Application/STM32N6570-DK/Src/aoi_capture.c/.h` | fixed-ROI strip crop → grayscale; CHW tile extract (`AOI_Capture_ExtractTile` writes plane 0 then memcpy to planes 1,2); live guide box |
| `Application/STM32N6570-DK/Src/usb_frame_rx.c/.h` | reassembles LIVE (480×270) and HIRES (1080p) frames from the CDC ring |
| `Application/STM32N6570-DK/Src/usb_otg.c` | OTG_HS init (slave/FIFO mode, `dma_enable = DISABLE`) |
| `Application/STM32N6570-DK/USBX/App/usbx_cdc.c` | **the working USB CDC stack**: 128 KiB lock-free SPSC ring drained from the PCD SOF ISR (`ux_system_tasks_run()` ×2 then `cdc_isr_pump()`); superloop only copies the ring. `cdc_tx_pending` = the 'C' capture-request byte |
| `Application/STM32N6570-DK/Inc/app_config.h` | YOLOv8 post-process: `CONF 0.35`, `IOU 0.40`, 3360 boxes, 1 class, `POSTPROCESS_OD_YOLO_V8_UF` |
| `Model/STM32N6570-DK/` | Model 1 compiled network (`network*.c/.hex`, `stai_network.*`) |
| `Model/cls/` | Model 2 compiled network (`network_cls*`, `stai_network_cls.*`) |
| `Model/best_int8_pad.onnx`, `Model/model2_int8.onnx` | source models |
| `Tools/pc_send_webcam.py` | PC side. `--port COM11 --camera-index 1`. `--image <path>` static-strip mode. Rate-paced 0.9 MB/s, 256 KiB chunks |
| `Tools/flash_nn_weights.bat` | flash both NN `.hex` to NOR via CubeProgrammer + external loader |

### Constants worth knowing
- Frame `USB_HIRES_W/H = 1920/1080`; strip ROI `AOI_STRIP_W/H = 1732/256`
  centred (`AOI_ROI_CX/CY = W/2, H/2`; strip TL in frame = (94, 412)).
- Tiles: `AOI_TILE_W 640`, `AOI_N_TILES 3`, `aoi_tile_x = {0, 546, 1092}`.
- `AOI_N_WIRED 21`, `AOI_PITCH_HINT 66.0`.
- `AOI_WIRED_PAD1_NODE_OFFSET`: **-1 = auto (wire scan)**. Set ≥ 0 only to force
  `slot1 = node_min + offset` when the wire scan misfires.
- Model 1 input: `STAI_FLAG_CHANNEL_FIRST` (CHW), U8, {1,3,256,640}, scale 1/255.
- Model 2: INT8, IN scale 0.0486976616 zp −20, OUT scale 0.0245801620 zp −11,
  `AOI_M2_THR 0.50`.

### Wire-anchor tuning (aoi_geometry.c, validated on real captures)
```
WIRE_HALF_W     30     scan ±px around the pad centre
WIRE_MARGIN     50     "bright" = substrate + this (substrate = median of bottom
                       rows H-24..H-4 in the inter-pad gaps)
WIRE_BODY_MIN   22     bright px in a row ⇒ we are in the pad body
WIRE_THIN_LO/HI 1 / 16 bright px in a row ⇒ a thin wire streak
WIRE_MIN_STREAK 10     streak rows below the body ⇒ WIRED   (dummy≈0-3, wired≈14-89)
WIRE_RUN_WINDOW/CONFIRM 5 / 3   run start = first wired pad with ≥3 of next 5 wired
```

---

## 4. Build

App runs **100 % from internal SRAM** — there is no internal user flash.
`Run As` / Debug in CubeIDE loads the ELF into `AXISRAM1_S @ 0x34000400` via
ST-Link and jumps; it **never** writes NOR. Booting from flash runs whatever old
image is in NOR.

### Headless build (what this session uses)
```powershell
$tc  = "D:\app\STM32CubeIDE_2.2.0\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3.rel1.win32_1.0.100.202602081740\tools\bin"
$mk  = "D:\app\STM32CubeIDE_2.2.0\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.make.win32_2.2.200.202604021615\tools\bin"
$env:PATH = "$tc;$mk;$env:PATH"
cd "Application\STM32N6570-DK\STM32CubeIDE\Debug"
make all          # -> STM32N6570-DK_GettingStarted_ObjectDetection.elf
```
CubeIDE uses the same generated makefiles, so a headless `make` and a CubeIDE
build produce the same ELF; `Run As` afterwards just flashes it.

### NN weights (separate NOR flash, only when the model changes)
```
CLI = ...\cubeprogrammer...\tools\bin\STM32_Programmer_CLI.exe
EL  = ...\ExternalLoader\MX66UW1G45G_STM32N6570-DK.stldr
& $CLI -c port=SWD mode=HOTPLUG -el $EL -hardRst `
   -w Model/STM32N6570-DK/network_data.hex -v `
   -w Model/cls/network_cls_data.hex -v
```
**After any CubeProgrammer NOR write: full power-cycle** — unplug both USB-C,
wait ~15 s, replug (ST-Link cable first). Otherwise the NPU bus-faults
(`BUSIF0/1 ERR`) on the next `stai_network_run()` because XSPI2 is left in a
stale volatile mode.

---

## 5. Test / inspect

### Run
1. Build, `Run As` in CubeIDE, wait until it's actually running.
2. **Then** open PuTTY on the ST-Link VCP COM port, **115200 8N1** (the VCP
   drops on every Run As, so connecting first leaves a dead handle — this is the
   "PuTTY shows nothing" symptom). Log to `E:\...\Phase3_ObjectDetection_Pad\uart.log`.
3. `python Tools/pc_send_webcam.py --port COM11 --camera-index 1`
4. Press USER1 (capture + inspect), USER1 again (live).
5. If the COM port is totally silent: CPU is halted at `main` (press Resume/F8 in
   CubeIDE) or the board is wedged (power-cycle).

### Read the board's LCD without a camera (dump the LTDC framebuffers)
`aoi_strip_gray` and the two LCD layers live in PSRAM `.psram_bss` (main.o):

| buffer | address | size | format |
|--------|---------|------|--------|
| `aoi_strip_gray` | `0x91000000` | 1732×256 = 443392 | 8-bit gray, row-major |
| `lcd_fg_buffer[2]` (overlay) | `0x9106C400` | 800×480×2 | ARGB4444 |
| `lcd_bg_buffer` (strip band)  | `0x911E3400` | 800×118×2 (as strip band) | RGB565 |

Read the live LTDC layer config first (addresses can shift if `main.c`'s PSRAM
buffers are reordered):
```
& $CLI -c port=SWD mode=HOTPLUG -el $EL -r32 0x58001100 0x40 -r32 0x58001200 0x40
#   0x58001134 = layer-1 (BG)  CFBAR ;  0x58001234 = layer-2 (FG) CFBAR
```
Then `-r 0x91000000 443392 strip_gray.bin`, decode in Python. The BG strip band
sits at screen y≈181, height 118; `Draw_StripRect` maps strip-px → screen with
`x·800/1732`. Composite scripts from this session are throwaway (scratchpad).

Log line to check after a capture:
```
AOI: M1 dets/tile=a/b/c merged=n | lattice OK pitch=P x0=X nodes[..] inliers=I | wire: first=F dummy=D | anchor=K node=N present=21/21
     merged (x,y): ...
AOI: 21/21 located, Model 2 -> m NG: ...   [M1 .. ms + M2 .. ms]
```
`anchor=4` = `AOI_ANCHOR_WIRE`. `wire: first` = index into the merged list that
became slot 1; `dummy` = leading no-wire pads skipped.

---

## 6. Gotchas

- **`main.c` was once edited concurrently from two places and the two edits
  clobbered each other.** If you ever see mismatched function signatures or
  missing helpers, that is the kind of thing to suspect. The current tree is a
  clean merged state (verified building 2026-09-09).
- ST-Link VCP re-enumerates on every Run As (see §5).
- PSRAM strided CPU reads are ~0.3 µs each — keep every image scan row-major and
  bounded. The retired "+" NCC search cost ~1 s for exactly this reason.
- `_Min_Stack_Size = 0x6000`. The capture block is deep in `main()`'s single
  frame and `aoi_solve` adds a few KB — large arrays there are `static`, not
  stack (a stack blow-up previously corrupted state and bus-faulted the NPU).
- Linker: `.psram_section (.psram_bss) NOLOAD → PSRAM @ 0x91000000`;
  `.flash_section (.flash_blob) → FLASH @ 0x71380000`; code/data → `AXISRAM1_S`.

---

## 7. Standing user preferences

- Needs **1080p** input. The webcam's "4K" is interpolated 1080p — do not chase it.
- AOI is slow-scan, not video. Keep 800×480 / 1080p; do not downscale for fps.
- LCD: image full-width at true aspect; frozen strip at true aspect; minimal
  on-screen text. PuTTY debug text is fine to keep.
- Commit firmware only after a test passes (this handoff commit is an explicit
  exception, requested for the account switch).
- Communicates in Vietnamese.
