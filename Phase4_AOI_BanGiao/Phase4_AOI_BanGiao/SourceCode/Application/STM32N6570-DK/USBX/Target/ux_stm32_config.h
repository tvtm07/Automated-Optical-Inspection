/**
  ******************************************************************************
  * @file    ux_stm32_config.h
  * @brief   USBX/STM32 port glue config. Pulls in stm32n6xx_hal.h so the CMSIS
  *          compiler macros (__PACKED, __ALIGN_BEGIN/__ALIGN_END) used by
  *          ux_device_descriptors.h/.c are defined regardless of include
  *          order. Adapted from the in-repo reference at
  *          Middlewares/stm32-mw-camera/ISP_Library/isp/USBX/Inc/ux_stm32_config.h
  *          (itself copied from the proven-working Phase4_USB_Image_Display
  *          USBX/Target/ux_stm32_config.h).
  ******************************************************************************
  */
#ifndef __UX_STM32_CONFIG_H__
#define __UX_STM32_CONFIG_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32n6xx_hal.h"

/* Matches hpcd_USB_OTG_HS1.Init.dev_endpoints = 9 in usb_otg.c. */
#define UX_DCD_STM32_MAX_ED 9

#define USBD_HAL_ISOINCOMPLETE_CALLBACK

#ifdef __cplusplus
}
#endif
#endif  /* __UX_STM32_CONFIG_H__ */
