# Phase 4 - Bond-Pad AOI with the camera on the board

*STM32N6570-DK - revision 2026-09-22 (code review: fault reporting, three camera-path fixes, dead CSI path removed) - pipeline verified on hardware end to end; Model 2 accuracy is the open item*

Companion to `PHASE4_PLAN.md` (dated work log, every bug and why), `Application/STM32N6570-DK/AOI/HANDOFF.md` (the inherited Phase 3 AOI notes) and Phase 3's `docs/AOI_PLAN.md` (the problem statement and the models). This file describes the firmware as it stands: what runs where, what was measured, how to operate and rebuild it.


## 1. What Phase 4 is

Phase 3 inspected pads from a PC: the PC grabbed a 1080p frame from the HY-6110 and pushed it to the board over USB CDC. Phase 2 proved the opposite direction on the same camera - the board itself as USB host, 1280x720 MJPEG at 29 fps with a live LCD preview.

Phase 4 is those two merged: **the board owns the camera**. One button press takes a 1920x1080 still from the HY-6110 on CN18, runs Model 1 + geometry + Model 2 on it, and paints the verdict on the LCD. No PC in the loop, no CDC link, no `pc_send_webcam.py`.

| | Phase 2 | Phase 3 | Phase 4 |
| --- | --- | --- | --- |
| Image source | HY-6110 on CN18 | PC over USB CDC | HY-6110 on CN18 |
| USB role | host (USBX + ThreadX) | device (CDC) | host (USBX + ThreadX) |
| AI | none | Model 1 + geometry + Model 2 | same, unchanged |
| LCD | live preview | frozen result | live preview + frozen result |


## 2. Hardware and boot

| Part | Detail |
| --- | --- |
| MCU | STM32N657X0, Cortex-M55 @ 800 MHz + Neural-ART NPU |
| Camera | HY-6110 USB UVC, VID:PID 0AC8:3420, MJPEG, isochronous IN EP 0x81, wMaxPacketSize 0x0C00 = 1024 B x 2 transactions/microframe |
| Camera power | self-powered from its own 12 V; CN18's 5 V VBUS is switched by the board's TCPP03 (I2C2, enable PA4) |
| Display | 800x480 RK050HR18, LTDC layer 1 = picture, layer 2 = overlay |
| NOR (XSPI2) | Model 1 weights @ `0x70380000`, Model 2 weights @ `0x70700000` |
| Console | USART1 PE5/PE6, **921600 8N1** |

The STM32N6 has **no internal flash**, so where the application image lives is a choice, and the board can be used either way. The firmware is identical in both - only the way it gets into SRAM differs.

### 2a. Development boot (load into SRAM over SWD)

The default while developing. The image is written straight into SRAM and jumped to; it does **not** survive a power cycle, while the NOR weights do. SW1 (BOOT1) to the **right**.

```
STM32_Programmer_CLI -c port=SWD mode=UR reset=HWrst -hardRst \
    -d <elf> --coreReg MSP=0x34100000 PC=<elf entry point> -run
```

`MSP=0x34100000` is the top of AXISRAM1 (the first word of `g_pfnVectors`). The NN input buffer starts exactly there and grows up, the stack grows down - they do not overlap.

### 2b. Boot from flash (firmware persists)

The board starts the firmware by itself on every power-up, with no PC and no debugger. Use `Tools/flash_app_to_nor.bat` - see **§8a**. NOR layout:

| Address | Contents |
| --- | --- |
| `0x70000000` | `FSBL/ai_fsbl.hex` - ST's first stage boot loader |
| `0x70100000` | the signed application (2.5 MB window, currently ~0.6 MB used) |
| `0x70380000` | Model 1 weights |
| `0x70700000` | Model 2 weights |

The installed FSBL copies the entire signed image from `0x70100000` to
`0x34000000`, then jumps through the vector table at `0x34000400`. Signing
must use **`-align`**: the ST v2.3 header is 576 bytes, followed by 448 bytes
of alignment padding, placing the application vector table at offset 1024.
Passing only `-la`/`-ep` is insufficient for this FSBL. This was confirmed
by disassembling the installed FSBL and reading SRAM on 2026-10-30; the
unaligned image placed application vectors at `0x34000240` instead.

### 2c. Boot switches

**SW1 (BOOT1, lower switch)** selects development mode when H, regardless of
SW2. Flash boot requires **both SW1/BOOT1 = L and SW2/BOOT0 = L**. BOOT1=L
with BOOT0=H selects serial boot instead.

| SW1 | Mode | Use for |
| --- | --- | --- |
| **right** (H) | development | programming the NOR, and `Run As` / SWD loads into SRAM |
| **left** (L), SW2 also L | boot from flash | running what is in the NOR |

Use the H/L markings on the board. See ST UM3300, section 7.7, for the
BOOT0/BOOT1 truth table. Earlier handoff descriptions reversed the modes
or assumed SW2 was already L; those descriptions should not be followed.

This table was the wrong way round until 2026-09-25. The symptom of getting it backwards is a board that looks completely dead - black screen, silent console - while the NOR contents verify fine. What identifies it: `--coreReg` shows MSP/LR inside `0x3418xxxx` (the boot ROM's own stack, not the application's), and `0x34000400` holds random power-on data instead of the vector table, i.e. the FSBL was never asked to load anything.

Switching modes never erases anything: an image programmed into the NOR stays there while you go back to development boot, and is used again as soon as SW1 goes back left.


## 3. End-to-end data path

```
HY-6110 --USB iso--> USBX video class --> payload ring --> JPEG frame
   |                                                          |
   |  preview path (continuous, 1280x720)                     |  capture path (one 1920x1080 still)
   v                                                          v
HW JPEG decode -> DMA2D YCbCr->RGB565 -> scale+AWB -> LCD   HW JPEG decode -> DMA2D YCbCr->RGB888 -> PSRAM
                                                              |
                                        strip ROI 1732x256 -> grayscale -> 3 tiles 640x256
                                                              |
                                        Model 1 (NPU) -> merge/dedup -> lattice fit -> FOV -> 21 slots
                                                              |
                                        Model 2 (NPU) x21 -> GOOD/NG -> boxes + text on the LCD
```

Measured on the board (2026-09-21, zoom 1x):

| Stage | Time |
| --- | --- |
| Switch camera to 1080p, wait for a whole frame | ~430 ms |
| HW JPEG decode + DMA2D YCbCr->RGB888 | 78 ms |
| Strip crop + 3 tile extracts | 18 ms |
| Model 1, three tiles (NPU) | 216 ms |
| Geometry, FOV, fitted boxes | 27-48 ms |
| Model 2, 21 pads (NPU) | 235 ms |
| **Press -> verdict on the LCD** | **~1.0-1.15 s** |

Live preview between inspections: camera 1280x720 at 29-30 whole frames/s, LCD repainted ~15/s (decode 7 ms + convert 11 ms + scale/AWB 25 ms per frame).

720p was chosen for the preview because it is 16:9 like the 1080p capture (so the on-screen guide box means the same thing in both), and because 1280x720 is larger than the 800x450 picture area, so the preview only ever downscales.


## 4. Software architecture

ThreadX + USBX host. The video class has no standalone (bare-metal) mode, so the RTOS is not optional.

| Thread | Prio | File | Job |
| --- | --- | --- | --- |
| USBX host app | 10 | `Camera/app_usbx_host.c` | enumeration, class registration, VBUS |
| AOI | 20 | `Src/main.c` (`AOI_Thread_Entry`) | USER1/console, capture request, Model 1 + geometry + Model 2, LCD result |
| video | 30 | `Camera/ux_host_video.c` | isochronous payloads -> JPEG frames, mode switching, capture state machine |
| LCD preview | 31 | `Camera/ux_host_video.c` | decode + paint the preview |

Priorities matter: inference must never starve the USB payload loop, and the payload loop must never starve on the preview.

| File | Contents |
| --- | --- |
| `Src/main.c` | boot, clocks, LCD, and the AOI thread: `Capture_Hires` -> `Inspect_Frame` (`Inspect_RunModel1`, `aoi_solve`, `Inspect_Numbering`, `Inspect_ReportMissing` / `Inspect_RunModel2`), overlay helpers `Overlay_*` |
| `Src/aoi_fault.c` | HardFault / BusFault / UsageFault / MemManage / SecureFault / IAC handlers: print the cause, record it in `aoi_fault_info`, halt |
| `Camera/ux_host_video.c` | video class app: payload assembly, capture state machine, console commands, VBUS recovery |
| `Camera/aoi_lcd.c` | JPEG decode (HW), DMA2D colour conversion, scaler + AWB, preview painting, `AOI_Lcd_JpegToRgb888()` for the still |
| `Camera/camera_port.c` | HCD init/MSP, HSE for the PHY, TCPP03 VBUS on/off, the MPU region for USB DMA |
| `Camera/app_threadx.c` | creates the AOI thread, the console and LCD mutexes |
| `Camera/hal_timebase_tim6.c` | HAL tick on TIM6 (ThreadX owns SysTick) |
| `AOI/aoi_geometry.c` | NMS/merge, lattice fit, wire scan, FOV, anchor, slot assignment, fitted boxes |
| `AOI/aoi_model2.c` | crop resample + per-crop normalisation + int8 quantisation, P(NG) |
| `Src/aoi_capture.c` | strip crop to grayscale, CHW tile extract, the LCD guide box |

Memory (measured on the ELF, 2026-09-22): AXISRAM1 795 / 1023 KB, AXISRAM6 381 / 448 KB, PSRAM app window 14.25 / 16 MB. AXISRAM6 holds the USBX pool, the HCD handle, the JPEG copy, the scaler band and the AOI thread stack; PSRAM holds the YCbCr scratch, the RGB565 preview, the two LCD layers, the strip and the 6.22 MB RGB888 still. (AXISRAM1 was 924 KB until the unused on-board CSI camera path was removed - its middleware is no longer linked; PSRAM was 15.34 MB until the overlay stopped being double-buffered.)


## 5. The inspection pipeline

### 5.1 Strip and tiles

`AOI_ROI_CX/CY` is the **centre of the 1920x1080 frame**, and `AOI_Capture_DrawGuideBox()` paints that same 1732x256 rectangle on the live preview. It is a setpoint the operator aligns the die to, not a measurement - do not move it to chase a crooked placement. The strip is converted to grayscale (BT.601) and cut into three 640x256 tiles at x = 0, 546, 1092 (94 px overlap).

### 5.2 Model 1 and the merge

Each tile is fed to Model 1 (YOLOv8n, 1 class) as CHW uint8, 3 identical grayscale planes. Two rules run on the merge:

* **Tile-seam boxes are demoted** (score x0.1). A pad straddling a tile's inner edge is cut in that tile; the overlap (94 px) is wider than a pad (~47 px), so the neighbour always has it whole. The cut box survives only if the neighbour missed the pad.
* **The more central copy wins.** For a pad inside the overlap both tiles see it whole, but the copy from the tile where it sits near the input border is the worse one; the score is scaled 0.5 -> 1 with distance to that border.

### 5.3 Lattice, FOV and pad numbers

The pads are lithographic: on the board their centres sit on a straight equal-pitch line to 1.4 px (pitch 66.9 px at zoom 1x) and their widths agree to ~2 px. The geometry uses that:

* a RANSAC-style equal-pitch lattice locates the row and rejects captures with an implausible pitch (55-80 px) or span;
* **which window** the strip shows is decided by two independent cues - the side the dummy (no bond wire) pads sit on, and the side the printed fiducial is on ("L" before pad 1, "+" after pad 53). Offline over the 387 training strips the two agreed 309/309 where both decided and together decided 382/387; a disagreement reports `FOV ?` and slot labels `s1..s21` rather than a plausible wrong pad number;
* **pad 1 is anchored** from the printed mark first (pad 1 centre = "L" + 0.797 pitch, "+" = pad 53 centre + 0.807 pitch; spread +-0.02 pitch over 142/162 training strips), then from the dummy-side end of the wired run, then the legacy left-walk;
* **the drawn box of every slot is fitted**, not the raw detection: a least-squares line through the present slots' centres (x and y, so die tilt is kept) plus the median box size. Model 1 still decides which pads are present; missing slots get the same predicted box in red.

### 5.4 Model 2

Each slot's fitted box + 15 % margin is cut from the RGB888 still, resampled **bilinearly** to 128x128 (this matches `cv2.resize` in training - nearest-neighbour threw away most of a ~69x179 crop and flipped verdicts), per-crop per-channel normalised, quantised to int8 (scale 0.0486977, zero-point -20) and run on the NPU. P(NG) = softmax of the two dequantised logits; `AOI_M2_THR` = 0.50.

Model 2 only runs when all 21 slots are present; a short row is reported as MISSING and stops there.


## 6. The two models on the NPU

| | Model 1 | Model 2 |
| --- | --- | --- |
| Net | YOLOv8n, 1 class "pad" | MobileNetV2-0.5 |
| Input | uint8 [1,3,256,640] CHW, scale 1/255 | int8 [1,3,128,128] CHW |
| Output | float32 [1,5,3360] | int8 [1,2] logits [GOOD, NG] |
| Weights | NOR `0x70380000`, 3,068,225 B | NOR `0x70700000` |
| Time | 216 ms for three tiles | 235 ms for 21 pads |

**Model 1 keeps its DFL box decode in float.** YOLOv8 derives each box side from a 16-bin softmax, and quantising that tail to int8 is what made the boxes jitter: measured against the held-out hand labels and against a board capture, box centres land to 0.77 / 0.87 px with the float model, 2.84 / 2.35 px with the fully-quantised one, and 0.78 / 0.82 px with only the tail kept float. On the board this shows as centre scatter around the pad line 2.96 -> 0.91 px. The backbone stays int8 on the NPU; the tail costs 3 extra software epochs, about 11 ms per tile.

Regenerating Model 1 (only when the model changes):

```
python Tools/quantize_model1_dfl_float.py <out.onnx> tail      # calibrate on real grayscale tiles
stedgeai generate --model <out.onnx> --target stm32n6 \
    --st-neural-art default@user_neuralart_STM32N6570-DK.json --input-data-type uint8
arm-none-eabi-objcopy -I binary -O ihex --change-addresses 0x70380000 \
    network_atonbuf.xSPI2.raw Model/STM32N6570-DK/network_data.hex
STM32_Programmer_CLI -c port=SWD mode=HOTPLUG -el <...>/MX66UW1G45G_STM32N6570-DK.stldr \
    -hardRst -w Model/STM32N6570-DK/network_data.hex -v
```

**After any NOR write, power-cycle the board completely** (both USB-C out, ~15 s) or the NPU bus-faults on the next run. Always keep `-v`: one write in this project verified with a single bit wrong and was clean on the retry. The weights `.hex`/`.bin` are git-ignored; `Model/STM32N6570-DK/network_data_pre_dfl_float.hex` is the previous set, and firmware tag `pre-dfl-float-model1` the matching image.


## 7. Operating the board

**USER1**: first press captures and inspects, second press returns to the live preview.

**Console** (921600 8N1), for scripted runs and for a board nobody is standing at:

| Key | Effect |
| --- | --- |
| `c` | a virtual USER1 press - the whole inspection, not just a capture |
| `q` | quiesce the camera (stop the stream, alt 0) so the MCU can be reflashed without wedging its bridge |
| `v` | power-cycle VBUS on CN18 |
| `0` | field of view automatic (default) |
| `1` / `2` | force FOV 1 (pads 1-21) / FOV 2 (pads 33-53) |

Every other byte is ignored on purpose: opening the ST-LINK VCP glitches a byte onto the line, and that used to trigger captures.

Log lines worth knowing:

```
AOI: M1 dets/tile=8/10/10 merged=24 | lattice OK pitch=66 x0=157 ... present=21/21
AOI: FOV 1 = pads 1-21 (auto) | wire lead=0 trail=3 -> 1 | mark L=84 R=-100 -> 1
AOI: [FOV 1 pads 1-21] 21/21 located, Model 2 -> 5 NG: 4 5 6 8 9  [M1 282ms + M2 235ms]
     M2 P(NG) % per pad (1..21): 48 17 41 83 90 79 35 60 53 ... [thr 50%]
```

`wire lead/trail` are the dummy pads counted on each side, `mark L/R` the fiducial match x100 on each side, and the `-> n` after each is that cue's own verdict. The per-pad percentages make a disputed verdict checkable against the same crop scored on a PC.


## 8. Build, flash, test

```
stm32cubeidec.exe --launcher.suppressErrors -nosplash \
  -application org.eclipse.cdt.managedbuilder.core.headlessbuild \
  -data <fresh workspace> -import Application/STM32N6570-DK/STM32CubeIDE \
  -build STM32N6570-DK_GettingStarted_ObjectDetection/Debug
```

`.project` and `.cproject` are the source of truth; `Debug/**` makefiles are regenerated and git-ignored. The 12 warnings are all inside ST's HAL (DCMIPP) and USBX (`ux_port.h`).

Scripted test loop, with the camera left plugged in:

1. send `q` on the console, wait ~1 s;
2. load the ELF over SWD (section 2);
3. reopen the console, send `c`, read the `AOI:` lines.

Beware: the ST-LINK VCP replays stale buffered lines when the port is opened - timestamp on the host side before believing anything in the first ~100 ms.

### 8a. Programming the firmware into the NOR

`Tools/flash_app_to_nor.bat` does the whole boot-from-flash sequence. It does **not** build - it flashes whatever `Debug/*.bin` is there, so build first.

```
flash_app_to_nor.bat          FSBL + application + Model 1 and Model 2 weights
flash_app_to_nor.bat app      application only - the usual case after a rebuild
```

Board in **development mode** while programming (SW1 right), then SW1 left and a full power cycle to run it.

Two things the script does that the plain command in the top-level `README.md` does not, and which matter:

- **It passes `-la` and `-ep` to the signing tool, read from the ELF of this build.** Left to itself the tool writes the *wrong* entry point - it picks `Default_Handler` (an infinite loop, so the board comes up dead and silent) instead of `Reset_Handler` - and leaves the load address as `0xFFFFFFFF`. Verified on the 2026-09-24 build: default gives entry `0x34028F25` = `Default_Handler`, while the real entry is `0x34028EC9`.
- **It refuses to write an application that would not fit** between `0x70100000` and the Model 1 weights at `0x70380000`. Without that check a grown application silently corrupts the weights, and Model 1 then returns 0 detections with nothing in the log to explain it.

It also deletes the previous `*_sign.bin` first: the signing tool prompts `Do you want to replace this file? (y/n)` and, run from a script with no console to answer, re-asks for ever.

Firmware and weights must match. After regenerating a model, run the full form, not `app`.


## 9. Diagnostics

**A fault now explains itself.** Every fault handler (Src/aoi_fault.c) prints one line before halting, written straight to the UART registers so it works even when the fault hit inside printf or the HAL:

```
FATAL BusFault in 'AOI inspection': pc=0x3400ABCD lr=0x34001235 sp=0x3435F2A0
      cfsr=0x00008200 hfsr=0x40000000 mmfar=... bfar=0x9FFFFFF0 sfsr=... sfar=...
-> arm-none-eabi-addr2line -e <elf> -f 0x3400ABCD 0x34001235
```

The same facts stay in `aoi_fault_info` for when nobody had the console open. The 10 s `[cam]` health line also reports `AOI stack free n/16384 B` - ThreadX's 0xEF fill, the headroom the deepest call so far left.

Everything below reads the board over SWD while it runs (`mode=HOTPLUG`), no debugger session needed. The buffer addresses move with the memory layout, so take them from the ELF: `Tools/swd_dump.py` does.

| What | How |
| --- | --- |
| The 1080p still, the overlay, the strip band | `python Tools/swd_dump.py <elf> <dir> capture overlay strip` (the still is 6.2 MB, ~20 s) |
| Why it stopped | `python Tools/swd_dump.py <elf> <dir> fault` - `aoi_fault_info`, magic `0xFA17FA17` when filled |
| Whether the app is alive | read `uwTick` (`arm-none-eabi-nm` for the address) twice a few seconds apart |
| Board powered at all | any CLI call prints `Voltage`; 0.00 V means the board lost power, not that the firmware hung |

Host-side tools are in `Tools/` (see `Tools/README.md`):

| Script | Use |
| --- | --- |
| `swd_dump.py` | the buffers above, addresses from the ELF |
| `board_pad_crops.py` | board captures -> one PNG per pad + `manifest.csv` to label, using the firmware's own geometry |
| `eval_model1_int8_boxes.py` | float / INT8 / deployed Model 1 on the test tiles and on a board capture |
| `quantize_model1_dfl_float.py` | re-quantise Model 1 with the DFL tail kept float |
| `box_vs_pad.py`, `box_error_src.py` | measure drawn boxes against the real pad edges in a capture |
| `mark_offset.py`, `fov_offline.py`, `fov_mark.py` | the FOV and anchor measurements over the 387 training strips |
| `flash_nn_weights.bat`, `putty_AOI-UART.reg`, `open_uart_log.bat` | NOR weights, the 921600 console session |


## 10. Fixes that live in vendor code

These are local patches inside `STM32Cube_FW_N6/`; they are not upstream and will be lost by a blind middleware update.

| Where | Why |
| --- | --- |
| `stm32n6xx_hal_hcd.c`, `stm32n6xx_ll_usb.c` | high-bandwidth isochronous: HCCHAR.MC from wMaxPacketSize bits 12:11 and the DATA0/1/2 PID. Without it no payload exceeds 1024 B and no MJPEG frame ever completes |
| `ux_hcd_stm32_endpoint_create/destroy.c` | the ISOC aligned-buffer leak (2056 B per stream start) |
| `ux_hcd_stm32_endpoint_reset.c`, `..._transfer_abort.c` | do not free an ISOC `ed_data` that is the application's payload buffer - it was handed back to the pool on every stream stop |
| `ux_host_class_video_deactivate.c` | the class only borrows the device's packed configuration descriptor; freeing it there was a double free on every camera removal, and afterwards the host completed no isochronous transfer until an MCU reset |
| `ux_utility_memory_free.c` | records the refused pointer, its caller and which check failed, so the next bad free names itself in the log |


## 11. Known issues, in priority order

1. **Model 2 accuracy.** On a clean sample chip the scores spread 0.11-0.90 with most pads between 0.2 and 0.5, so the 0.50 threshold sits inside the model's uncertainty and clean pads come out NG. The likely cause is the training labels: 2567 "good" labels are automatic and 580 auto-flipped, against 749 by hand. Fix = re-label (the crops and `manifest/pad_crops.csv` are in the Phase 3 training tree), then retrain and re-tune the threshold on a board-captured test set.
2. **Board and PC still differ by up to 0.3-0.4 on some pads** (NPU vs onnxruntime int8 rounding, plus +-1 px in the crops read back from the LCD). Harmless for a confident model, not for one that sits on the threshold.
3. **Capture latency is dominated by the camera**, not the chip: ~430 ms of the ~510 ms is switching to 1080p and waiting for a whole frame. Running the camera at 1080p continuously would remove most of it and cost preview frame rate (decode 7 ms -> ~40 ms per frame).
4. **Two enumeration failures** before the camera settles at boot; harmless but unexplained.
5. **A camera whose bridge has wedged** (enumerates, answers control requests, streams nothing) is not recoverable in firmware: it is self-powered, so cutting CN18's VBUS resets its USB state machine and not its bridge. Four bounded VBUS cycles are tried, then the firmware asks for the manual 12 V power cycle.
6. **Model 1 confidence/NMS thresholds** (`CONF 0.35`, `IOU 0.40`) were tuned on the PC path and have not been revisited since the DFL-float model.


## 12. Where to change what

| Constant | File | Meaning |
| --- | --- | --- |
| `AOI_ROI_CX/CY` | `Inc/aoi_capture.h` | centre of the 1732x256 strip = the guide box. A setpoint, not a measurement |
| `AOI_STRIP_W/H`, `AOI_TILE_W`, `aoi_tile_x` | `AOI/aoi_geometry.h/.c` | strip and tiling; changing these means retraining Model 1 |
| `AOI_N_WIRED`, `AOI_FOV1/2_PAD_BASE` | `AOI/aoi_geometry.h` | 21 slots; pad numbers per window (1.., 33..) |
| `SEAM_MARGIN`, `SEAM_SCORE_MULT`, `SEAM_OVERLAP` | `AOI/aoi_geometry.c` | the tile-seam and centrality merge rules |
| `FOV_MARK_MIN`, `FOV_MARK_TO_PAD`, `WIRE_*` | `AOI/aoi_geometry.c` | FOV cues and the bond-wire test |
| `FIT_MIN_SLOTS`, `FIT_REJECT_FRAC` | `AOI/aoi_geometry.c` | the fitted-box line |
| `AOI_M2_THR`, `AOI_M2_MARGIN_FRAC`, `IN/OUT_SCALE/ZP` | `AOI/aoi_model2.h/.c` | Model 2 threshold, crop margin, quantisation (must match the deployed network) |
| `LCD_DECODE_PREVIEW_MS`, `LCD_DECODE_STILL_MS` | `Camera/aoi_lcd.c` | JPEG deadlines; the preview one bounds the stutter from truncated camera frames |
| `VIDEO_VBUS_*`, `VIDEO_HIRES_TIMEOUT_MS` | `Camera/ux_host_video.c` | camera recovery and capture timeouts |
| `AOI_DEBUG_OVERLAY` | `Src/main.c` | gray raw-detection boxes + magenta lattice lines (off) |


## 13. Proposed next work

Ranked by value per risk. Nothing here is started.

1. **Re-label Model 2 and retrain** (see issue 1). Everything else about Model 2 is downstream of this.
2. **A board-captured test set** - 20-30 captures through `board_pad_crops.py`, hand-labelled, used only for evaluation. Without it there is no way to say whether a retrained Model 2 is better on the board, as opposed to better on PC photos.
3. **Decide the capture/preview trade-off** with the measurement already instrumented (mode switch vs wait-for-frame), then either keep 720p preview or run 1080p continuously.
4. **Move the inspection out of `Src/main.c`.** Done halfway on 2026-09-22: the ~450-line nested block is now a handful of functions (`Capture_Hires`, `Inspect_Frame`, `Inspect_RunModel1`, `Inspect_Numbering`, `Inspect_ReportMissing`, `Inspect_RunModel2`, `Overlay_*`). The next step is to move them into their own `aoi_inspect.c` with a small interface, leaving `main.c` as board bring-up - which also makes the pipeline testable off-board.
5. **Make the geometry unit-testable on the host** again - Phase 3 had `deploy/geometry/test_aoi_geometry.c`; the FOV, anchor and fitted-box code added in Phase 4 has no such harness, and all three were validated by one-off scripts instead. There is no host C compiler on the development PC yet.

Done in the 2026-09-22 review: the host-side Python moved to `Tools/` (and no longer reads files from a scratch directory), the dead on-board-sensor (DCMIPP/CSI) path is gone, faults report themselves.
