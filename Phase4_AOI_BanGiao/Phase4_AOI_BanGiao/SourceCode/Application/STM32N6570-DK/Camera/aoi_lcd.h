/**
  ******************************************************************************
  * @file    aoi_lcd.h
  * @brief   Live preview of the camera stream on the STM32N6570-DK LCD.
  *
  * Decodes a captured MJPEG frame with the STM32N6 hardware JPEG codec and
  * shows it on the on-board RK050HR18 800x480 panel through LTDC. Independent
  * of the acquisition path: it takes a JPEG blob + length and nothing else.
  *
  * Enabled by defining AOI_LCD_PREVIEW at build time. When enabled the camera
  * is committed at 640x480 (a full-res frame will not fit the decode buffers in
  * internal RAM - that needs the PSRAM build) and every few complete frames are
  * pushed to the panel.
  ******************************************************************************
  */
#ifndef __AOI_LCD_H__
#define __AOI_LCD_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* Largest frame the decoder accepts. The HW-JPEG-decode and RGB buffers live in
   external PSRAM (0x90000000), so 1080p fits. */
#define AOI_LCD_PREVIEW_WIDTH   1920U
#define AOI_LCD_PREVIEW_HEIGHT  1080U

/* Private copy of the JPEG being previewed: the USB thread keeps assembling the
   next frame while the preview thread decodes this one. It lives in AXISRAM6
   (0x34350000, 448 KB) - the one internal RAM neither NPU model uses - together
   with the USBX host pool and the scaler band buffer. Phase 2 hard-coded the
   addresses; here the linker places all three in .axisram6_bss (see
   STM32N657xx.ld), because the pool needs 116 KB of the same region.
   128 KB is ample: 720p frames from the HY-6110 measure 50-110 KB. */
#define AOI_LCD_JPEG_COPY_CAP   (128U * 1024U)
extern uint8_t aoi_lcd_jpeg_copy[AOI_LCD_JPEG_COPY_CAP];
#define AOI_LCD_JPEG_COPY_ADDR  (aoi_lcd_jpeg_copy)

/* USER1 capture: one 1920x1080 frame, RGB888, byte order R,G,B, row-major,
   top-left first, in external PSRAM. This is what the AOI pipeline inspects -
   the replacement for the frame the PC used to send (usb_frame_rx.c), so the
   geometry is identical: USB_HIRES_W x USB_HIRES_H x 3. Placed by the linker in
   .psram_bss (the application window at 0x91000000), NOT at Phase 2's
   0x90A00000, which lands in the NPU's hyperRAM pool in this image. */
#define AOI_CAPTURE_RGB888_CAP  (1920U * 1080U * 3U)
extern uint8_t pc_hires_frame[AOI_CAPTURE_RGB888_CAP];
/* UART injection and camera capture are mutually exclusive producers. */
#define aoi_capture_rgb888 pc_hires_frame
#define AOI_CAPTURE_RGB888_ADDR (aoi_capture_rgb888)

/**
  * @brief  Power up AXISRAM6. Call once before touching AOI_LCD_JPEG_COPY_ADDR.
  */
void AOI_Lcd_MemInit(void);

/**
  * @brief  Hand the preview the LTDC background layer to draw into: 800x480
  *         RGB565, owned by main.c (lcd_bg_buffer). Call before AOI_Lcd_Init().
  * @note   Phase 4 only. Phase 2 owned the panel and allocated its own buffer.
  */
void AOI_Lcd_SetFramebuffer(void *fb);

/**
  * @brief  Create the codec mutex and decode semaphore. Call once from
  *         tx_application_define() (App_ThreadX_Init) so AOI_Lcd_Lock() works
  *         before the camera has delivered its first frame. Idempotent.
  * @retval 0 on success.
  */
int AOI_Lcd_RtosInit(void);

/**
  * @brief  Take / release the LCD+codec lock. Any other thread that draws with
  *         the BSP/UTIL_LCD functions must hold it: they reprogram the same
  *         DMA2D the preview uses for its colour conversion.
  */
void AOI_Lcd_Lock(void);
void AOI_Lcd_Unlock(void);

/**
  * @brief  Stop (1) or restart (0) painting live frames into the background
  *         layer, e.g. while an inspection result is shown there. Returns once
  *         no live frame is being painted. Restarting also forces the next
  *         live frame to repaint the whole buffer.
  */
void AOI_Lcd_SetPaused(int paused);

/**
  * @brief  Bring up external PSRAM, the LCD (LTDC + panel + clock) and the
  *         JPEG decoder. Call once, from a thread (uses HAL_Delay).
  * @retval 0 on success, negative on failure.
  */
int AOI_Lcd_Init(void);

/**
  * @brief  Decode one MJPEG frame and show it on the 800x480 panel. A frame
  *         larger than the panel (e.g. 1280x720) is scaled to fill every pixel
  *         (no crop, no bars); a smaller one is centred.
  * @param  jpeg  pointer to the JPEG (starting at SOI); length must already be
  *               a multiple of 4 (the HW codec's input DMA rounds down)
  * @param  len   length in bytes
  * @retval 0 on success, 1 on a partial frame shown, negative on failure.
  * @note   Blocking. Thread-safe against AOI_Lcd_JpegToRgb888().
  */
int AOI_Lcd_ShowJpeg(const uint8_t *jpeg, uint32_t len);

/**
  * @brief  Decode one MJPEG frame into RGB888 (R,G,B byte order).
  * @param  jpeg  JPEG, length a multiple of 4 (see AOI_Lcd_ShowJpeg)
  * @param  dst   destination, at least width*height*3 bytes (@p cap)
  * @param  w,h   filled with the decoded size on success
  * @retval 0 on success, negative on failure (-9 = truncated frame).
  */
int AOI_Lcd_JpegToRgb888(const uint8_t *jpeg, uint32_t len, uint8_t *dst,
                         uint32_t cap, uint32_t *w, uint32_t *h);

/**
  * @brief  Time one 720p -> 800x450 preview scale on synthetic data.
  * @param  mode  0 = bilinear, 1 = 2x2 box, fixed 8:5 taps (what the 720p
  *               preview uses), 2 = nearest
  * @retval microseconds. Call after AOI_Lcd_MemInit(), before AOI_Lcd_Init().
  */
uint32_t AOI_Lcd_ScaleBench(uint32_t mode);

/** @brief True once AOI_Lcd_Init() has succeeded. */
int AOI_Lcd_Ready(void);

#ifdef __cplusplus
}
#endif

#endif /* __AOI_LCD_H__ */
