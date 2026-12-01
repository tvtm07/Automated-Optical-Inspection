/**
  ******************************************************************************
  * @file    usbx_cdc.h
  * @brief   Standalone (no RTOS) USBX CDC-ACM app glue - receives images from
  *          a PC over a virtual COM port. Pattern adapted from the in-repo
  *          reference at
  *          Middlewares/stm32-mw-camera/ISP_Library/isp/USBX/Src/usbx/usbx.c
  *          (currently-unused ISP tuning tool CDC path), which already
  *          demonstrates UX_STANDALONE + ux_device_class_cdc_acm_read_run()
  *          on this exact board family.
  ******************************************************************************
  */
#ifndef __USBX_CDC_H__
#define __USBX_CDC_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* Bring up USBX standalone + CDC-ACM class + the USB1_OTG_HS controller.
 * Call once from Hardware_init()/main(). Returns 0 on success. */
int USBX_CDC_Init(void);

/* Snapshot of the CDC RX link for a ~1 Hz health print from the app.
 * Any pointer may be NULL. `rx_total` = bytes received since boot;
 * `rx_rate` = bytes since the previous call (≈ B/s if called once a second);
 * `configured` = port open + class active; `dropped` = total bytes lost
 * because the superloop did not drain the SOF-ISR ring fast enough (should
 * stay 0 - if it climbs, the assembler will desync). */
void USBX_CDC_GetStats(uint32_t *rx_total, uint32_t *rx_rate,
                       int *configured, int *dropped);

/* Non-blocking: try to read up to `max_len` bytes into `dst`.
 * Returns the number of bytes actually copied this call (0 if nothing
 * available yet, or the port isn't open). Call every superloop iteration -
 * matches the existing in-repo usbx_read() pattern. */
uint32_t USBX_CDC_Read(uint8_t *dst, uint32_t max_len);

/* Non-blocking: try to write `len` bytes from `src`. Returns 1 if the whole
 * buffer was handed to the class driver this call, 0 otherwise (port not
 * open yet, or the previous write is still in flight - caller should retry
 * next superloop iteration). Used for the small capture-request byte sent
 * back to the PC (see aoi_capture.c) - the PC->board image stream is by far
 * the bigger direction, this is just a 1-byte trigger the other way. */
uint32_t USBX_CDC_Write(const uint8_t *src, uint32_t len);

#ifdef __cplusplus
}
#endif
#endif /* __USBX_CDC_H__ */
