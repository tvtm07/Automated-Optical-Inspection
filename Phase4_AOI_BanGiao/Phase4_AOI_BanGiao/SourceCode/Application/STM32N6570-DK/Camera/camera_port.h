/**
  ******************************************************************************
  * @file    camera_port.h
  * @brief   USB host controller plumbing for the on-board camera (see
  *          camera_port.c). Call AOI_CameraPort_RifConfig() once before
  *          MX_USB1_OTG_HS_HCD_Init(), and MX_USB1_OTG_HS_HCD_Init() before
  *          USBX starts (MX_USBX_Host_Init / tx_kernel_enter).
  ******************************************************************************
  */
#ifndef __CAMERA_PORT_H__
#define __CAMERA_PORT_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32n6xx_hal.h"

/* The handle the USBX STM32 HCD driver and the USB1_OTG_HS interrupt use. */
extern HCD_HandleTypeDef hhcd_USB1_OTG_HS;

/** @brief Open the OTG master/slave RIF attributes to this compartment. */
void AOI_CameraPort_RifConfig(void);

/** @brief Mark AXISRAM6 (USBX pool, DMA buffers) non-cacheable. Call before
  *        SCB_EnableDCache(). */
void AOI_CameraPort_MpuConfig(void);

/** @brief Bring up USB1 OTG HS as a high-speed host with DMA and SOF on. */
void MX_USB1_OTG_HS_HCD_Init(void);

/**
  * @brief  Source 5 V on CN18's VBUS through the board's TCPP03.
  * @retval 0 on success, negative = which step failed (see camera_port.c).
  * @note   Call from thread context (I2C), before HAL_HCD_Start().
  */
int32_t AOI_CameraPort_VbusOn(void);

/**
  * @brief  Cut 5 V on CN18's VBUS (the camera sees an unplug).
  * @retval 0 on success, -1 if VBUS was never sourced, -2 on an I2C failure.
  * @note   Thread context only. Leave it off for ~1 s, then AOI_CameraPort_
  *         VbusOn(): that is the firmware's way out of a wedged camera bridge.
  */
int32_t AOI_CameraPort_VbusOff(void);

/**
  * @brief  Diagnostics for the console: whether the TCPP03 acknowledges its
  *         VBUS provider switch closed (1 = yes, 0 = open or not yet enabled,
  *         0xFF = I2C error), and the raw HPRT (host port) register.
  * @note   Thread context only (I2C).
  */
void AOI_CameraPort_Status(uint8_t *gdp_closed, uint32_t *hprt);

#ifdef __cplusplus
}
#endif

#endif /* __CAMERA_PORT_H__ */
