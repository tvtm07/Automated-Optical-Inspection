/**
  ******************************************************************************
  * @file    jpeg_utils_conf.h
  * @brief   Configuration for Utilities/JPEG/jpeg_utils.c - decode only, RGB565.
  *          Used by the AOI LCD preview path (aoi_lcd.c) to colour-convert the
  *          HW-JPEG-decoded YCbCr blocks into the LTDC framebuffer.
  ******************************************************************************
  */
#ifndef __JPEG_UTILS_CONF_H__
#define __JPEG_UTILS_CONF_H__

#include "stm32n6xx_hal.h"
#include "stm32n6xx_hal_jpeg.h"

#define JPEG_ARGB8888   0
#define JPEG_RGB888     1
#define JPEG_RGB565     2

#define USE_JPEG_DECODER   1
#define USE_JPEG_ENCODER   0          /* preview only decodes */

#define JPEG_RGB_FORMAT    JPEG_RGB565
#define JPEG_SWAP_RB       0

#endif /* __JPEG_UTILS_CONF_H__ */
