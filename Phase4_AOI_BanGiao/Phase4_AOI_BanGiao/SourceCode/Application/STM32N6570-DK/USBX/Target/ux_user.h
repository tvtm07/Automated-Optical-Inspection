/**
  ******************************************************************************
  * @file    ux_user.h
  * @brief   USBX standalone (no RTOS) configuration for the AOI pad-inspection
  *          image-receive CDC-ACM device. Adapted from the in-repo reference
  *          at Middlewares/stm32-mw-camera/ISP_Library/isp/USBX/Inc/ux_user.h
  *          (the ISP tuning tool's CDC-only, non-UVC variant) - trimmed of
  *          host-side, MTP, storage and other unused options.
  ******************************************************************************
  */

#ifndef UX_USER_H
#define UX_USER_H

#define UX_PERIODIC_RATE 1000

/* One CDC-ACM class instance only. */
#define UX_MAX_CLASSES  1
#define UX_MAX_SLAVE_CLASS_DRIVER 1

/* Endpoint buffers owned by the class (not core stack) - required for the
 * standalone read_run()/write_run() API used from the bare-metal superloop. */
#define UX_DEVICE_ENDPOINT_BUFFER_OWNER 1

/* Max bytes per USB transfer request. 1024 comfortably covers the 512-byte
 * HS bulk endpoint max packet size used by the CDC-ACM descriptor
 * (ux_device_descriptors.c, USBD_CDCACM_EPIN/OUT_HS_MPS). */
#define UX_SLAVE_REQUEST_DATA_MAX_LENGTH (1024)

/* Device-only - no USB host stack needed. */
#define UX_DEVICE_SIDE_ONLY

/* REQUIRED for CDC-ACM: its bulk IN (0x81) and bulk OUT (0x01) endpoints
 * share endpoint NUMBER 1 (only the direction bit differs) - standard and
 * mandatory for CDC-ACM. Without this, ux_dcd_stm32's endpoint tracking
 * aliases IN and OUT onto the same slot, so creating the second endpoint
 * fails and _ux_device_stack_interface_set() aborts before ever reaching
 * ACTIVATE - the device still enumerates fine (SET_CONFIGURATION ACKs at
 * the protocol level) but USBD_CDC_ACM_Activate() never fires, cdc_acm
 * stays NULL, and no data ever flows. Confirmed missing vs. the proven
 * Phase4_USB_Image_Display reference, which has this defined. */
#define UX_DEVICE_BIDIRECTIONAL_ENDPOINT_SUPPORT

/* The whole point: run USBX without ThreadX, pumped from the PCD SOF
 * device-stack callback (see usbx_cdc.c) instead of an RTOS thread. */
#define UX_STANDALONE

#define UX_DEBUG_LOG_SIZE (1024 * 4)

#define UX_ENABLE_ASSERT

#endif /* UX_USER_H */
