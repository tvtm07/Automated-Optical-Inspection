/**
  ******************************************************************************
  * @file    usb_frame_rx.h
  * @brief   Assembles whole image frames out of the raw byte stream coming
  *          from USBX_CDC_Read() (see usbx_cdc.h). Two frame types share the
  *          same link, told apart by a 4-byte magic header:
  *
  *          LIVE preview  - magic AA 55 AA 55, then USB_LIVE_FRAME_SIZE bytes
  *                          (USB_LIVE_W x USB_LIVE_H x 3, uint8 RGB888,
  *                          row-major). Sent continuously by the PC
  *                          (Tools/pc_send_webcam.py) for the on-screen
  *                          alignment guide box / live view.
  *          HIRES capture - magic 1A 2B 3C 4D, then USB_HIRES_FRAME_SIZE
  *                          bytes (USB_HIRES_W x USB_HIRES_H x 3, uint8
  *                          RGB888, row-major - the camera's native 1920x1080
  *                          capture). Sent once per USBFrameRx_RequestCapture()
  *                          call - the PC pauses its live stream, sends this
  *                          one frame, then resumes.
  *
  *          Call USBFrameRx_Poll() once per main-loop iteration. It pumps one
  *          USB read and feeds the framing state machine.
  ******************************************************************************
  */
#ifndef __USB_FRAME_RX_H__
#define __USB_FRAME_RX_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* Live preview - full-FOV context for the on-screen alignment guide box.
 * Kept modest: the board drains this CDC stream in software (no DMA, one
 * 512-byte packet per poll); with the LCD now repainted only on a new frame
 * (not every loop) the drain keeps up with ~480x270 x3 = 389 KB/frame at a
 * few fps. All real work (strip ROI, geometry, Model 1/2) runs on the
 * 1920x1080 HIRES capture, not this. 16:9, exactly 1/4 of 1920x1080. */
#define USB_LIVE_W          (480)
#define USB_LIVE_H          (270)
#define USB_LIVE_FRAME_SIZE (USB_LIVE_W * USB_LIVE_H * 3)

/* Hi-res capture - the camera's native still resolution (config/project.yaml:
 * image.capture_width/height), sent on demand only. */
#define USB_HIRES_W          (1920)
#define USB_HIRES_H          (1080)
#define USB_HIRES_FRAME_SIZE ((uint32_t)USB_HIRES_W * USB_HIRES_H * 3)

void USBFrameRx_Init(void);

/* Call once per main-loop iteration. Returns 1 on the exact call where a new
 * complete LIVE frame just became available, 0 otherwise (this does not
 * report HIRES completion - poll USBFrameRx_HiresReady() for that). */
int USBFrameRx_Poll(void);

/* Latest fully-received LIVE frame (USB_LIVE_FRAME_SIZE bytes), or NULL
 * until the first one arrives. Only overwritten when the next LIVE frame
 * completes, so it's safe to read from between USBFrameRx_Poll() calls. */
uint8_t *USBFrameRx_GetLatestFrame(void);

/* Ask the PC for one hi-res still (sends the 1-byte request over the same
 * CDC link - see aoi_capture.c). Non-blocking; call once, then poll
 * USBFrameRx_HiresReady(). Returns 0 if the request byte couldn't be sent
 * this call (port not open / previous write still in flight) - caller
 * should retry. */
int USBFrameRx_RequestCapture(void);

/* 1 once a hi-res frame has fully arrived since the last
 * USBFrameRx_RequestCapture() call, 0 while still waiting. */
int USBFrameRx_HiresReady(void);

/* The completed hi-res frame (USB_HIRES_FRAME_SIZE bytes). Only meaningful
 * right after USBFrameRx_HiresReady() returns 1 - call this to consume it,
 * which also clears the ready flag for the next capture request. */
uint8_t *USBFrameRx_TakeHiresFrame(void);

#ifdef __cplusplus
}
#endif
#endif /* __USB_FRAME_RX_H__ */
