# Phase 4 — on-board camera AOI (no PC in the loop)

Written for: the engineer (or session) doing the merge. Read
`Application/STM32N6570-DK/AOI/HANDOFF.md` first — it still describes the AOI
pipeline, which does not change here. This file only covers **replacing the PC
frame link with the HY-6110 camera plugged into CN18**.

Created 2026-09-16 by copying `Phase3_ObjectDetection_Pad` (the working AI
firmware) and adding ThreadX from the Phase 2 tree.

---

## 1. What changes, in one picture

```
Phase 3 (works today)                  Phase 4 (this folder)
---------------------                  ---------------------
HY-6110 -> PC (OpenCV)                 HY-6110 -> CN18 (board is USB host)
PC -> USB CDC -> board                 board decodes MJPEG itself (HW JPEG)
  live 480x270 RGB888                    live 1280x720 -> LCD 800x450
  hires 1920x1080 RGB888 on request      USER1: 1920x1080 -> RGB888 in PSRAM
board: crop 1732x256 strip ------------ unchanged from here down -------------
  -> 3 tiles -> Model 1 -> merge/NMS
  -> M3 geometry (lattice + wire anchor)
  -> Model 2 per pad -> GOOD/NG
  -> boxes + text on the LCD
```

The AI half (Model 1, geometry, Model 2, LCD overlay) is untouched. The seam is
exactly two places in `Src/main.c`:

| Phase 3 call | Phase 4 replacement |
|---|---|
| `Display_UsbFrameToBackground(USBFrameRx_GetLatestFrame(), 480, 270)` | live 720p preview already drawn by the camera path |
| `uint8_t *hires = USBFrameRx_TakeHiresFrame();` then `AOI_Capture_CropStrip(hires, aoi_strip_gray)` | `AOI_Camera_TakeHires()` returning the RGB888 1080p buffer the camera path decoded |

Everything downstream keeps working on a 1920x1080 RGB888 row-major buffer, so
`AOI_Capture_CropStrip`, `Display_FrozenStrip`, `aoi_model2.c` need no change.

---

## 2. What Phase 2 proved (bring it over as-is)

From `Phase2_cam_connect_ board/.../Ux_Host_VIDEO`, commit `c8bac449`:

- 1280x720 MJPEG at **29 whole frames/s**, `hole` ~1/s, 38 payload buffers.
- HW JPEG decode + DMA2D colour conversion; preview scaled to 800x450 (16:9
  letterbox) in a **separate priority-31 thread**.
- USER1 → commit 1920x1080 → one whole frame → decode → **RGB888 (R,G,B) in
  PSRAM** → back to the preview, **0.5 s** end to end.
- Everything must be built **-O2** (see `n6-firmware-performance-traps`).

Files to import: `USBX/App/ux_host_video.c`, `aoi_lcd.c/.h`, `aoi_camera.h`,
`app_usbx_host.c/.h`, `ux_user.h`, plus the ThreadX + USBX-host middleware and
the two local USBX patches (high-bandwidth ISOC endpoint, ISOC aligned-buffer
leak).

---

## 3. The hard parts (in the order they will bite)

1. **Phase 3 has no RTOS; Phase 4 needs one.** The USBX *host* video class has
   no `UX_HOST_STANDALONE` support, so ThreadX must run. Plan: `tx_kernel_enter()`
   from `main()`, then
   - `aoi_thread` (priority 20) — today's superloop body, unchanged;
   - `video_thread` (priority 30) — USB payload drain (from Phase 2);
   - `preview_thread` (priority 31) — JPEG decode + scale + LCD.
   **The time base bites here** (this was wrong in the first draft of this
   plan): Phase 3 does *not* use TIM6 — it has no `HAL_InitTick` override, so
   HAL owns SysTick and `Src/stm32n6xx_it.c` defines `SysTick_Handler`. The
   ThreadX Cortex-M55 port *also* defines `SysTick_Handler` and programs the
   SysTick reload, so the two collide at link time. Phase 2 solved it by moving
   HAL onto TIM6 (`Core/Src/stm32n6xx_hal_timebase_tim.c`), which Phase 4 now
   copies as `Camera/hal_timebase_tim6.c`; `HAL_GetTick()` stays at 1 kHz,
   which the AOI timings and the 300 ms JPEG deadline depend on.
   Two more traps in the same file: the ThreadX middleware copy of
   `tx_initialize_low_level.S` hard-codes `SYSTEM_CLOCK = 6000000`, which would
   tick 100x too fast on this 600 MHz part — Phase 2 keeps a project-local copy
   with 600000000, and that is the one Phase 4 builds. It also needs
   `__RAM_segment_used_end__`, which the Phase 3 linker script does not define.
2. **USB direction flips.** Phase 3 initialises OTG_HS as a *device* with
   `dma_enable = DISABLE` (`Src/usb_otg.c`, `USBX/App/usbx_cdc.c`, SOF-ISR ring).
   Phase 4 uses the *host* controller with `dma_enable = ENABLE`. The CDC stack,
   `usb_frame_rx.c` and `Tools/pc_send_webcam.py` all retire.
3. **Memory.** Measured in `n6-memory-map`: AXISRAM1 is 95 % full in Phase 3
   (~976 KB of 1023 KB). Removing the CDC path frees ~160 KB internal
   (`cdc_rx_ring` 128 KB + pool) and 6.7 MB of PSRAM; the camera path needs
   ~60-75 KB of code at -O2, a ~116 KB USBX host pool and ~20 KB of thread
   stacks. Net roughly +45 KB, i.e. all of the remaining headroom — so plan to
   move the host pool, the thread stacks and the preview buffers into
   **AXISRAM6** (0x34350000, 448 KB), which neither NPU model uses. Set
   `npuRAM6` size to 0 in both `Model/my_mpools/*.mpool` before regenerating a
   model, or a future regeneration will claim it.
4. **PSRAM map must not collide with the NPU.** Phase 3 keeps its app buffers at
   0x91000000 (`.psram_bss`) and leaves 0x90000000-0x90FFFFFF as the NPU
   `hyperRAM` pool. Phase 2's decoder writes YCbCr at 0x90000000 — **move that**
   into the 0x91000000 window in Phase 4.
5. **Camera quirks carry over**: never CLI-flash with the camera plugged into
   CN18 (wedges the bridge; symptom is `frame_parameters_set ... 0x92` on every
   mode), and the bridge sometimes needs a 12 V power cycle.

---

## 4. Step order (each step ends in a build that runs)

1. Copy + repoint the project (done: absolute paths in `Debug/**/*.mk` now point
   at this folder; `.project` uses relative `PARENT-n-PROJECT_LOC` links).
2. Build the copy unchanged, flash, confirm the Phase 3 behaviour still works
   from this folder (PC path still in place). Baseline.
3. Switch the whole build to -O2 and re-measure the AI timings (Model 1 ~180 ms,
   Model 2 ~185 ms today at -Os) — free speed, and it is required by the camera
   path anyway.
4. Add ThreadX, move the superloop into `aoi_thread`, keep the PC path. Build,
   flash, confirm nothing regressed.
5. Add the USBX host stack + `ux_host_video.c` + `aoi_lcd.c` (preview to a
   private LCD layer or the existing background layer). Camera live preview on
   screen, PC path still compiled but unused.
6. Swap the capture seam to the camera (`AOI_Camera_TakeHires`), delete the CDC
   stack, `usb_frame_rx.c` and the PC tool from the build.
7. Re-tune: the strip ROI assumes the PC's framing; check `AOI_ROI_CX/CY` against
   the camera's own 1080p framing before trusting the geometry stage.

---

## 5. Status log

- 2026-09-16: folder created from Phase 3 + ThreadX; build files repointed;
  nothing merged yet.
- 2026-09-16 (later): the merge itself, steps 4-6 done in one pass because the
  USB direction flip cannot be half-done (two `ux_user.h` configurations cannot
  coexist in one image). **Not built or flashed yet** — the next action is the
  first compile.
  - **Camera path imported** into `Application/STM32N6570-DK/Camera/`:
    `ux_host_video.c/.h`, `aoi_lcd.c/.h`, `app_usbx_host.c/.h`,
    `app_azure_rtos.c/.h`, `ux_user.h`, `tx_user.h`, plus new
    `camera_port.c/.h` (HCD init + MSP, from Phase 2's main/msp),
    `app_threadx.c/.h` (creates the AOI thread), `hal_timebase_tim6.c` and
    Phase 2's `tx_initialize_low_level.S`.
  - **RTOS**: `main()` now does `Hardware_init()` →
    `AOI_Lcd_SetFramebuffer(lcd_bg_buffer)` → `MX_ThreadX_Init()`. The old
    superloop body is `AOI_Thread_Entry()` (priority 20), above the video (30)
    and preview (31) threads so inference is never starved.
  - **PC path retired**: `usb_frame_rx.c`, `usb_otg.c`, `usbx_cdc.c`,
    `ux_device_descriptors.c` and the three USBX *device* build groups are out
    of `makefile`/`objects.list` (536 → 494 objects). The shared USBX core
    group (`Middlewares/usbx/Core System`, 59 files) was still compiling
    against the *device* `USBX/Target/ux_user.h` at `-Os`; it now uses
    `Camera/ux_user.h` at `-O2` with the ThreadX defines.
  - **Display**: `aoi_lcd.c` no longer owns the panel. It draws into main.c's
    existing `lcd_bg_buffer` (handed over by `AOI_Lcd_SetFramebuffer`), and
    `lcd_bg_area` is now the full 800x480 because the preview letterboxes 16:9
    itself. `BSP_LCD_InitEx`/`ConfigLayer`/`DisplayOn`, the private `lcd_fb` in
    the non-existent `.lcd_fb` section, the XSPI bring-up (main.c already does
    it) and the 8 MB PSRAM self-test at 0x90000000 (the NPU's pool!) are gone.
  - **Memory**: every camera buffer is linker-placed now, no hard-coded
    addresses. `.axisram6_bss` (AXISRAM6, 448 KB, unused by both models) holds
    the USBX pool, HCD handle, JPEG copy (128 KB), scaler band (120 KB) and the
    AOI thread stack (16 KB). `.psram_bss` holds YCbCr 3.13 MB + RGB565
    1.76 MB + the 1080p RGB888 capture 6.22 MB; with the PC path's 6.99 MB
    gone that is 13.9 MB of the 16 MB window.
  - **Capture seam**: `ux_host_video.c` exports `AOI_Camera_RequestHires()`,
    `AOI_Camera_HiresCount()`, `AOI_Camera_HiresBusy()` and
    `AOI_Camera_HiresFrame()`. USER1 belongs to the AOI thread (it toggles
    live/frozen, so a second press must resume, not re-capture);
    `video_button_poll()` is no longer called.
  - Still open: first build + its fallout, `AOI_ROI_CX/CY` re-check against the
    camera's own framing (step 7), and the dead DCMIPP branch in the loop.
- 2026-09-17: **first build of the merged firmware: 0 errors, 0 warnings of
  ours** — verified twice: with the hand-made makefiles, and with a clean
  build by headless CubeIDE (`stm32cubeidec ... headlessbuild -cleanBuild`)
  that regenerated every makefile from `.project`/`.cproject`. **Not yet run
  on the board.** What the first compiles/links turned up, in order:
  - Build plumbing: `jpeg_utils.c/.h` + `jpeg_utils_conf.h` were missing
    (copied from Phase 2), `ux_stm32_config.h` for the *host* controller
    (Phase 2 `USBX/Target`), and six HAL sources Phase 3 never compiled
    (`hal_dma`, `hal_dma_ex`, `hal_hcd`, `hal_jpeg`, `hal_tim`, `hal_tim_ex`);
    `HAL_JPEG_MODULE_ENABLED` + `HAL_TIM_MODULE_ENABLED` switched on.
  - **Exception-handler ownership**: ThreadX's Cortex-M55 port defines
    `SysTick_Handler`, `PendSV_Handler` and `SVC_Handler`; Phase 3's
    `stm32n6xx_it.c` defined all three → removed there. HAL's tick moved to
    TIM6 (`Camera/hal_timebase_tim6.c`, `TIM6_IRQHandler`). The app-local
    `Camera/tx_initialize_low_level.S` (Phase 2's copy, `SYSTEM_CLOCK =
    600000000`, `g_pfnVectors`) does *not* export HardFault/UsageFault, so
    Phase 3's fault traps stay. The middleware copy says 6 MHz — never build it.
  - `.capture_bss` (640 KB JPEG assembly buffer) had no rule and landed in
    AXISRAM1 (overflow 507 KB) → now in `.psram_section`. **Phase 2 kept it
    in internal SRAM** (its real linker script is
    `STM32N657X0HXQ_AXISRAM2_fsbl.ld`, region CAPTURE 768K), so the 29 fps
    figure was *not* measured with this placement — first suspect if the
    preview's STAT line shows fewer whole frames than Phase 2.
  - `aoi_usb_isr_max_c/sum_c` (USB ISR timing the STAT line reads) ported
    into `USB1_OTG_HS_IRQHandler`; `Error_Handler()` added (main.c/main.h);
    `app_usbx_host.c` now includes `camera_port.h`.
  - **CPU sleep during inference**: the NPU runtime waits with `__WFE()`
    (`ll_aton_stai_internal.c`). `set_clk_sleep_mode()` now also keeps the
    clocks of OTG HS + its PHY, TIM6, JPEG, HPDMA1, USART1 and GPIOC in
    sleep — otherwise the host stops sending SOFs mid-inference and
    `HAL_GetTick()` freezes.
  - **Console is now 921600 8N1** (was 115200): the video thread's
    once-a-second STAT line would block ~20 ms at 115200 against ~5 ms of
    isochronous queue slack. Set PuTTY accordingly.
  - **Whole project at `-O2`** (was `-Os`), in `.cproject`, as step 3 planned.
    Per-folder overrides were avoided: hand-written CDT `folderInfo` XML is
    the easiest way to make CubeIDE refuse the project.
  - `.project`: 60 links removed (CDC, three USBX *device* groups,
    `usb_frame_rx.c`, `usb_otg.c`), 325 added (Camera, ThreadX Core/Port,
    three USBX host groups under the existing lower-case `Middlewares/usbx`,
    six HAL files, `Utilities/JPEG`). `.cproject` (Debug and ModelZoo):
    host/ThreadX/Camera/JPEG include paths, `TX_SINGLE_MODE_SECURE`,
    `TX_INCLUDE_USER_DEFINE_FILE`, `AOI_LCD_PREVIEW` (assembler:
    `TX_SINGLE_MODE_SECURE`). The `Debug/` makefiles are git-ignored and
    regenerated by CubeIDE — `.project`/`.cproject` are the source of truth.
  - **Memory, measured on the CubeIDE ELF**: AXISRAM1 923 / 1023 KB (100 KB
    free — more than Phase 3's 47 KB despite `-O2`, because the CDC ring and
    device stack left), AXISRAM6 381 / 448 KB, PSRAM app window
    14.26 / 16 MB. text 728 KB. Every large buffer verified by `nm` to sit in
    the region it was designed for.
  - Next: hardware test (camera **unplugged** while loading over SWD), then
    step 7 (ROI framing).
  - Loading over SWD: the MSP for this image is **0x34100000** (top of
    AXISRAM1, first word of `g_pfnVectors`). The `MSP=0x34200000` in the
    Phase 2 notes would put the stack inside Model 1's AXISRAM2 activations.
- 2026-09-17 (later): **thread-integration fixes found by review, before any
  hardware run** — all three would have spoiled the first test:
  - **Frozen result overwritten.** `video_hires_leave()` restarts the 720p
    stream right after the capture, so the preview thread kept painting live
    frames into `lcd_bg_buffer` on top of the frozen strip and pad boxes.
    New `AOI_Lcd_SetPaused()`: the flag is checked in `AOI_Lcd_ShowJpeg()`
    *under the codec mutex*, so once set no live frame can still be
    mid-paint. main.c pauses when a capture request is accepted and resumes on
    USER1 press #2 or when the capture fails (resume also forces a full
    repaint, the strip having overwritten the top letterbox bar).
  - **DMA2D shared between threads.** The BSP's `BSP_LCD_FillRect` /
    `FillRGBRect` reprogram the same global `hlcd_dma2d` as the preview's
    YCbCr conversion. The AOI thread's overlay drawing now runs inside
    `AOI_Lcd_Lock()/Unlock()` (the same mutex, created early by
    `AOI_Lcd_RtosInit()` from `App_ThreadX_Init`).
  - **Geometry.** The live layer is now always the full 800x480 (resume
    included); the guide box is mapped into the letterboxed picture
    (0,15)-(800x450) (`AOI_LIVE_IMG_X0/Y0`), which is what
    `AOI_Capture_DrawGuideBox()` assumes (the full 16:9 field of view).
  - **Capture guard.** A capture that is not exactly 1920x1080 is refused
    before the strip crop (it would be read out of bounds).
  - **Console shared between threads.** The video thread prints a STAT line
    every second and the AOI thread prints results; `HAL_UART_Transmit` is
    not re-entrant (the loser gets `HAL_BUSY`, its line vanishes). `_write`
    now takes a ThreadX mutex (only from thread context — not in ISRs, not
    before the kernel starts), and `stdout` is unbuffered so each `printf` is
    one write and newlib never mallocs from the 512-byte heap.
  - Final image (clean CubeIDE build): text 729 360 B, entry 0x34033C8D,
    AXISRAM1 924 / 1023 KB, AXISRAM6 381 / 448 KB, PSRAM 14.26 / 16 MB.
    0 errors; the 12 warnings are all inside ST's HAL (DCMIPP) and USBX
    (`ux_port.h`) array-bounds checks.

- 2026-09-17 (night): **first runs on the board.** Everything below was found
  with the firmware actually executing; each item is a bug the merge
  introduced, in the order the board hit them.
  - **Total UART silence, `uwTick` stuck at 0.** `HAL_InitTick` started TIM6
    and its interrupt fired, but HAL's `HAL_TIM_PeriodElapsedCallback` is
    `__weak` and empty, so nothing called `HAL_IncTick()` and the first
    `HAL_Delay()` in `Hardware_init()` never returned. Phase 2 had the callback
    in its `main.c`; it now lives in `Camera/hal_timebase_tim6.c`.
  - **`FATAL: Error_Handler()` from `MX_USB1_OTG_HS_HCD_Init`.** The USB PHY is
    clocked from HSE and Phase 3's clock tree is HSI-only — it never starts
    HSE, so the core reset in `HAL_HCD_Init()` timed out. `HAL_HCD_MspInit()`
    now enables HSE (`RCC_HSE_BYPASS_DIGITAL`, all four PLLs left alone).
  - **HAL tick ran at exactly 100 Hz.** `TICK_INT_PRIORITY` was 15, the same
    priority as PendSV, and ThreadX idles *inside* PendSV — TIM6's interrupt
    was starved and its pending bit coalesced. Set to 0 in
    `stm32n6xx_hal_conf.h`. (Before that the tick was 2x fast: the CubeMX
    template computes the prescaler from PCLK1, but the N6 clocks timers from
    TIMG = `HAL_RCCEx_GetTIMGFreq()`.)
  - **Camera plugged in, no connect, HPRT line state SE0.** CN18 has no VBUS
    of its own: the board's TCPP03 switches it, and Phase 2 got that for free
    from its USB-PD stack. Phase 4 has no PD stack, so `AOI_CameraPort_VbusOn()`
    now does Init → LOWPOWER → SOURCE → NORMAL → `VBUSOn` before
    `HAL_HCD_Start()`. Do **not** call `BSP_USBPD_PWR_VBUSInit()`: it hands
    `HAL_RCCEx_PeriphCLKConfig()` a struct with an uninitialised `AdcDivider`,
    which trips `assert_param` under this firmware's `USE_FULL_ASSERT` (it
    looks like a HardFault — it is the `__BKPT` in `assert_failed`).
  - **Enumeration failed twice in a row.** Phase 3 enables the D-cache and
    never configured the MPU, while the OTG controller DMAs straight into the
    USBX pool. `AOI_CameraPort_MpuConfig()` marks that memory
    `INNER_OUTER(MPU_NOT_CACHEABLE)`. It covers only the HCD handle + pool,
    bounded by `__usb_nocache_start__/__usb_nocache_end__`: the first version
    covered all of AXISRAM6 and made the preview scaler 4-6x slower (the band
    buffer lives there too).
  - **`frames=0`, every payload ≤ 1024 B.** The high-bandwidth isochronous
    patch (wMaxPacketSize 0x0C00 = 1024 x 2 transactions/microframe) lives in
    the *HAL*, and only the USBX half had been carried over. Phase 2's
    uncommitted `stm32n6xx_hal_hcd.c` + `stm32n6xx_ll_usb.c` diff applied here
    too → **29 whole 1280x720 frames/s**, hole=1/s, cutEOI=0, err=0, drop=0,
    ~15 LCD frames/s (decode 7 ms, convert 10.6 ms, scale 24 ms). Phase 2's
    numbers, reproduced.
  - **1080p capture failed with rc=-230 every time.** `psram_ycbcr` had been
    re-sized "to the byte" for 4:2:0; the camera's 1080p stream is 4:2:2 and
    the decoder writes in 32 KB chunks. Back to
    `(1920*1088*2) + 2*32768` = 4.24 MB → PSRAM 15.34 / 16 MB.
  - **The AOI thread waited 30 s for a capture that had already given up.** It
    only watched the success counter. `ux_host_video.c` now bumps
    `aoi_capture_attempts` on *every* attempt that ends (saved, failed, timed
    out, camera gone, decoder not ready) and publishes
    `AOI_Camera_HiresLastOk()`; main.c waits on the attempt counter with a 35 s
    backstop.

- 2026-09-18: **the whole pipeline runs on the board, driven from the host.**
  One `c` on the console now produces:
  `CAPTURE saved 1920x1080 RGB888 ... jpeg 111 945 B, decode+convert 77 ms` →
  `CAPTURE done after 510 ms` → `M1 dets/tile=6/12/12 merged=27 | lattice OK
  pitch=66 | present=21/21` → `Model 2 -> 21 NG [M1 202 ms + M2 179 ms]`, and a
  second `c` resumes the live preview. (The verdicts themselves are
  meaningless until the microscope lens is back on the camera — the scene is
  not a pad row. Step 7 still stands.)
  - **Console commands** (`video_uart_trigger_poll`, 921600 8N1): `c` = a
    virtual USER1 press — the AOI thread owns it, so the *whole* inspection
    runs, not a bare capture; `q` = quiesce the camera (stop the stream, alt 0)
    so the MCU can be reflashed without wedging the bridge; `v` = power-cycle
    VBUS. Every other byte is ignored on purpose: it used to trigger a capture,
    and opening the ST-LINK VCP glitches a byte onto the line (two unwanted
    1080p captures were logged that way).
  - **USBX "memory error 0x19" on every capture-mode switch: fixed.** It was a
    real double free, not log noise. `_ux_hcd_stm32_periodic_schedule()` marks
    every scheduled ISOC transfer `ALIGNED_BUFFER_PENDING_FREE`, but
    `_ux_hcd_stm32_request_trans_prepare()` only substitutes the HCD's own
    aligned buffer when the application's buffer is *unaligned*. The video
    class allocates its payload buffers with `UX_SAFE_ALIGN`, so
    `ux_stm32_ed_data` was the application's buffer and
    `_ux_hcd_stm32_endpoint_reset()` handed it back to the pool on every stream
    stop — while the class still owned it. `endpoint_reset` and
    `transfer_abort` now free an ISOC `ed_data` only when it *is*
    `ed_aligned_data`. (One 0x19 is still logged when the device is removed —
    a different path, not yet chased.)
  - **A wedged camera no longer needs a human.** After a reset underneath it,
    the HY-6110 enumerates, answers every control request and streams nothing
    at any resolution. `AOI_CameraPort_VbusOff()` opens the TCPP03 provider
    switch, which is electrically an unplug; the video thread cuts VBUS for
    1.2 s and restores it after `VIDEO_VBUS_RECOVER_ROUNDS` (3) capture modes
    in a row have produced no payload at all, or on demand with `v`.
  - **Scripted test loop** (no one at the board): `q` → wait 1 s →
    `STM32_Programmer_CLI -c port=SWD mode=UR reset=HWrst -hardRst -d <elf>
    --coreReg MSP=0x34100000 PC=<entry> -run` → reopen COM9 → `c` → read the
    log. Beware: the ST-LINK VCP hands over **stale buffered lines** when the
    port is opened, so timestamp the host side before believing a "connect=0".
  - Image after these fixes: entry 0x3403534D, AXISRAM1 924 / 1023 KB,
    AXISRAM6 381 / 448 KB, PSRAM 15.34 / 16 MB, 0 errors.
  - Still open: the 0x19 on device removal; two enumeration failures before the
    camera settles at boot.

- 2026-09-18 (later): **step 7 measured — and the limit of what software can do
  about a wedged camera.**
  - The capture was read back out of PSRAM (`STM32_Programmer_CLI -c port=SWD
    mode=HOTPLUG -r 0x9129EC00 0x5EEC00 <file>`, 20 s) and rendered. It is a
    real microscope image of the die, not the flat field the lens-less camera
    used to give: the bond-pad row is there, in focus.
  - **The pad row was 90 px above the strip.** Crossing-count profile along y
    (`scratchpad/roi_edges.py`): the pad row occupies **y 389..512, centre
    450**, while the strip covered 412..667 — the top 23 rows of every pad were
    cut off and 150 of the strip's 256 rows were die routing. That is the
    obvious suspect for `Model 2 -> 21 NG`.
    **This is a placement issue, not a firmware one** (the user's point, and he
    is right): the die had simply been put on the stage high. `AOI_ROI_CY` was
    briefly changed to 450 and then put back to `USB_HIRES_H / 2` — it is a
    *setpoint*, the same rectangle `AOI_Capture_DrawGuideBox()` paints on the
    live preview for the operator to align to, and Model 2's crops and the
    frozen-strip display are offset from it as well. Re-aiming it after every
    placement would defeat the guide box and quietly move three other things.
    Change it only if the optics or the stage height change for good; slide the
    die instead. The verification run is therefore still pending: put the pad
    row in the box, press `c`, read the `AOI:` lines.
  - **VBUS cycling cannot revive this camera.** The mechanism works (log shows
    `VBUS off (rc=0)` → `vbus switch=0` → `back on (rc=0)` → the device
    re-enumerates), but the HY-6110 is **self-powered from its own 12 V**, so
    losing bus VBUS resets its USB state machine and not its bridge firmware.
    It comes back and still answers every `frame_parameters_set` with
    **status=0x92**, then stops enumerating at all (HPRT connect=1, no video
    instance, USBX silent). Recovery is a human: unplug CN18 and power-cycle
    the camera's 12 V for ~10 s.
  - So the recovery is now **bounded and it tells the operator**: 4 automatic
    cycles with the off-time doubling (1.2 → 2.4 → 4.8 → 9.6 s), then one
    message naming the manual fix, and it stops. `v` on the console re-arms it.
    A device that is attached but never becomes a video instance for 15 s now
    also reports itself and spends the same budget — before this the board sat
    black and silent with nothing in the log but the health line.

- 2026-09-18 (evening): **three operator complaints, fixed in the tree —
  built (0 errors), NOT yet flashed/tested (no ST-LINK attached), NOT
  committed.**
  - **Preview stutter / fps drop when the die moves.** The preview decode used
    the same 300 ms deadline as the 1080p still. Every frame the camera
    truncates (it does, more often when the scene moves and frames grow) froze
    the panel ~300 ms + codec recovery — `LCDT show max ~600 ms` in the logs.
    `lcd_decode()` now takes the deadline: preview 60 ms (a good 720p decode is
    ~7 ms), still 300 ms. Check: `LCDT show max` should drop to ~70 ms.
  - **"Pad boxes are misaligned."** Measured, the result boxes are not: the
    verified run's detections sit at strip y 51..59, on the pads. What drifts is
    the debug overlay — magenta lattice lines (pitch fit ~1 % low, HANDOFF
    issue 2, ~20 px by pad 21) and gray raw-detection boxes incl. spurious ones
    in the routing. Now behind `AOI_DEBUG_OVERLAY 0` (HANDOFF issue 7). Red
    MISSING cells are still lattice-predicted, so they inherit the drift.
  - **Pad numbering.** FOV 2 printed 1..21. Console `1`/`2` now selects the
    window; every printed/drawn pad number is `i + pad_base` (1 or
    `AOI_FOV2_PAD_BASE` = 33 → 33..53), the log lines carry
    `[FOV n, pads a-b]` and the LCD shows `FOV n  pads a-b` above the result.
    **Open question to the user: FOV 2 = 33..53 (docs) or 33..52 (his
    message)?**
  - **Superseded the same day: the FOV is now decided automatically**
    (`classify_fov()` in `aoi_geometry.c`, result in `aoi_padrow_t.fov`), the
    user's requirement. Two independent cues: (a) wire scan over every pad in
    the row — dummies *lead* the wired run in FOV 2 (2 of them), *trail* it in
    FOV 1 (2-4); (b) the "+" template, searched left of the first pad and right
    of the last — it matches the "L" before pad 1 (FOV 1) and the "+" after
    pad 53 (FOV 2). Offline on the 387 training strips with the stored Model-1
    detections (`scratchpad/fov_offline.py`, `fov_mark.py`): **309/309
    agreement where both decided, 382/387 decided together, 0 conflicts**.
    Disagreement or no cue → `FOV ?` and slot labels `s1..s21`, never a guess.
    Console `0` = auto (default), `1`/`2` force.
  - **On the board (2026-09-18 15:40):** preview stutter fix confirmed — a
    truncated frame now costs `LCDT show max` 111-117 ms (was ~600). The first
    capture was REJECTED `pitch out of range`: **pitch 87 px, not 66** — the
    microscope magnification had been changed (die numbers 01..20 visible,
    only 20 pads fit the strip, dummies out of view, the "L" larger than the
    template). The FOV logic correctly returned "undecided". Everything
    downstream (Model 1's training scale, the 1732-px strip = ~26 pitches,
    pitch bounds 55-80, the mark template) assumes ~66 px; either restore that
    zoom or add scale normalisation. FOV auto-detection is therefore verified
    offline only, not yet on a correctly zoomed board capture.
  - Zoom back to 1x (the user had set 1.5x): **FOV 1 and FOV 2 both recognised
    automatically on the board** (FOV 1: wire trail=4 + "L" 0.84; confirmed
    by the user for FOV 2).
  - **"Pad boxes are misaligned" — real, and measured from the LCD itself**
    (both LTDC layers read back over SWD and composited,
    `scratchpad/box_vs_pad.py` vs pad edges in the capture). Cause: the three
    Model-1 tiles overlap (0-640, 546-1186, 1092-1732); a pad straddling a
    tile's inner edge gets a cut-off box in that tile, and NMS sometimes kept
    it — the pad on x=640 had a 22 px box for a 45 px pad. Fix in
    `aoi_merge_tiles()`: boxes touching an inner tile edge (4 px) get score
    x0.1, so the whole box from the neighbour (overlap 94 px > pad ~46 px)
    wins; the cut one still stands in if the neighbour missed the pad. After:
    every seam box within 4 px of its pad. Also `Draw_StripRect` rounds both
    corners instead of truncating (1 screen px = 2.2 strip px, was a
    systematic up/left shift). One box (seam 1092) still ~11 px high = Model
    1's own jitter.
  - **Pad numbering could shift by 3 in FOV 1** (board: `lead=3`, pad 4
    labelled 1; the same die seconds later `lead=0`): FOV 1 pads 1-3 have bent
    traces the wire test only sometimes sees. Anchor now, in order: (1) the
    printed mark — pad 1 = "L" + 0.797 pitch, "+" = pad 53 + 0.807 pitch,
    spread +-0.02 pitch over 142/162 training strips
    (`scratchpad/mark_offset.py`); (2) the dummy-side end of the wired run,
    only when a dummy is seen past it; (3) the old left-walk. Built, **not yet
    confirmed on the board**: the camera wedged on the reflash (status: no
    payload; the bounded VBUS cycles ran and could not revive it, as known).
  - **Boxes in the tile overlap came out ~10 px high** (pads 7/15 of FOV 1):
    both tiles see those pads whole and NMS kept the copy from the tile where
    the pad sits near the edge. `aoi_merge_tiles()` now also scales the score by
    distance to the inner edge (x0.5 at the edge -> x1 one overlap width in),
    so the more central copy wins.
  - **Verified on the board, both windows, by reading the LCD back** (commit
    after this entry): FOV 2 `auto, mark R=0.94`, die labels 33/43/53 on boxes
    1/11/21; FOV 1 `auto, mark L=0.83`, labels 01/10/20 on boxes 1/10/20; mark
    anchoring (`anchor=1`) in both; box heights uniform, seam boxes within 4 px.
    What remains is Model 1's own size jitter (a few boxes up to ~15 strip px
    wider than the pad).
  - **Found, not fixed: the recurring "camera wedge" today was often the
    HOST.** Whenever the camera drops off the bus while streaming (a USB
    "Removal" 0.4 s after the first stream start at boot, or a VBUS cycle),
    USBX logs `memory error 0x19` and after the re-insert the host completes
    no isochronous transfer at all (`payloads=0`, not the camera's usual
    ~8000 empty payloads), while PROBE/COMMIT still succeed. An MCU reset
    sometimes clears it. `ux_utility_memory_free.c` now records the refused
    pointer, the caller (LR) and which check failed, and the USBX error
    callback prints them (`free(%p) from %p check %u`) — look the caller up
    with addr2line the next time it fires, then fix that teardown path.
  - A board power loss mid-session (ST-LINK "Voltage 0.00V") looked like a
    firmware hang: the log simply stopped. The image runs from SRAM, so it has
    to be reloaded after any power cycle.
  - **The user still saw pads 4 5 6 8 9 10 13 15 16 17 21 misboxed — right, and
    not a tile problem.** Measured (`AOI/box_error_src.py`): errors were as
    large on pads seen by one tile only; Model 1's own boxes are off by up to
    8 px in centre and 13 px in width. The real pads are lithographic: centres
    on an equal-pitch line to 1.4 px (pitch 66.9), widths 45-48 px. So the
    boxes are now **fitted**: `fit_slot_boxes()` puts a least-squares line
    (x and y, keeps die tilt) through the present slots' centres, one
    outlier-rejection pass, median width/height; `aoi_slot_box()` returns it
    for drawing AND for Model 2's crop (missing slots get the same predicted
    box). Model 1 still decides which pads are present. On the board: centre
    error |max| 8.3 -> 4.9 px (uniform ~-2.8 px bias, no pad-to-pad scatter),
    width error |max| 12.9 -> 2.9 px.
  - **The USBX double free found and fixed.** The trace named it at once:
    `free(0x34353b38) from _ux_host_stack_device_resources_free check 3`.
    `_ux_host_class_video_deactivate()` freed its configuration descriptor, but
    that buffer is the DEVICE's packed configuration (the class only borrows
    it, keep_count++), which device_resources_free frees again; in between it
    was back in the pool. Now the class returns its borrow instead of freeing.
    After the fix the camera was unplugged/re-plugged (12 V + CN18) and
    streamed 30 fps again **without an MCU reset** — before, that case always
    ended at `payloads=0` until a reset.
  - **Model 1 re-quantised with the DFL box decode in float** (commit
    f66a43c, weights written to NOR): the board jitter was the INT8 DFL tail,
    not the model or the camera (float 0.8 px vs INT8 2.8 px on held-out hand
    labels AND on a board capture). On the board afterwards: raw centre
    scatter 2.96 -> 0.91 px, M1 182 -> 216 ms for 3 tiles; FOV 1 (NG 1 4 5) and
    FOV 2 (NG 35 40 47 48) both recognised automatically; drawn boxes within
    2.5 px of the pads, visually tight on all 21. A capture with the die placed
    low (pad centres at strip y~200) came back `FOV ?` - correct: the wires and
    most of the "L" were outside the strip.
- 2026-09-24: **boot from flash** — the board can now run the firmware on its
  own, without a PC, instead of being loaded into SRAM over SWD on every power
  cycle. **No firmware source changed**; the application at `9ed44ce` is
  byte-identical. The work was entirely in packaging, `Tools/flash_app_to_nor.bat`:
  - The FSBL loads the application to `0x34000400` and enters at
    `Reset_Handler` — the same address and entry point the SWD load already
    used (`STM32N657xx.ld` puts `.isr_vector` at the start of AXISRAM1_S), so
    the image needed nothing but the ST header.
  - **The signing command in ST's own `README.md` produces a dead image here.**
    Without `-ep` the tool does not take `Reset_Handler` from the vector table;
    on this build it wrote `0x34028F25`, which is `Default_Handler` — an
    infinite loop, so the board would come up silent with no clue why. It also
    leaves the load address as `0xFFFFFFFF`. The script reads both out of the
    ELF of the build being flashed (`readelf -h` for the entry point, `nm` for
    `g_pfnVectors`) and passes `-la`/`-ep` explicitly. Verified: header at
    offset 0x70 = `0x34028EC9`, 0x78 = `0x34000400`.
  - A size guard refuses an application that would not fit between
    `0x70100000` and the Model 1 weights at `0x70380000` (2.5 MB; the current
    image uses 0.6 MB). Without it a grown application silently corrupts the
    weights and Model 1 then returns 0 detections with nothing in the log.
  - Two tooling traps worth remembering: the signing tool prompts
    `replace this file? (y/n)` and loops for ever when run without a console
    (the script deletes the old output first), and cmd's `for /f` mis-parses a
    command that *starts* with a quote (the toolchain goes on `PATH` instead).
  - Only **SW1 (BOOT1)** moves: right = development (program the NOR, or load
    SRAM from the IDE), left = boot from flash. SW2 (BOOT0) never moves. Read
    off the two `_htmresc/STM32N6570-DK_*.png` photos by pixel-diffing them.
  - **Not yet run against the board** — no ST-LINK connected at the time. Every
    step up to the first `STM32_Programmer_CLI` call is verified (entry point
    extraction, size guard, signing, header contents); the four NOR writes are
    not.
