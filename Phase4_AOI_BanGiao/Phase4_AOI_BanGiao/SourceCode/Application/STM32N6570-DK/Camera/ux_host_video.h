/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    ux_host_video.h
  * @author  MCD Application Team
  * @brief   USBX Host applicative header file
  ******************************************************************************
    * @attention
  *
  * Copyright (c) 2024 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __UX_HOST_VIDEO_H__
#define __UX_HOST_VIDEO_H__

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "ux_api.h"
#include "ux_host_class_video.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "main.h"
/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

/* Exported functions prototypes ---------------------------------------------*/

/* USER CODE BEGIN EFP */
VOID video_thread_entry(ULONG thread_input);

/* Isochronous completion callback registered with
   ux_host_class_video_transfer_callback_set(). It may run in interrupt
   context, so it only queues the completed payload and wakes the video
   thread. */
VOID video_transfer_callback(UX_TRANSFER *transfer_request);

/* Latest fully assembled JPEG frame.
   video_frame_ready is set by the video thread and must be cleared by the
   consumer once the frame has been read out. */
extern UCHAR       *image_buffer;
extern ULONG        video_frame_size;
extern volatile UINT video_frame_ready;

/* Phase 4 capture API, used by the AOI inspection thread (main.c). The camera
   streams 1280x720 to the LCD continuously; a capture switches it to 1920x1080
   for one whole frame, decodes that to RGB888 in PSRAM and switches back
   (~0.5 s). Only available in the preview build (AOI_LCD_PREVIEW). */
UINT     AOI_Camera_RequestHires(VOID);   /* 0 ok, 1 busy, 2 not streaming */
UINT     AOI_Camera_CancelHires(VOID);    /* drop a not-yet-started request;
                                             1 if one is already running    */
ULONG    AOI_Camera_HiresCount(VOID);     /* successful captures since boot  */
ULONG    AOI_Camera_HiresAttempts(VOID);  /* attempts ended (ok or not)      */
UINT     AOI_Camera_HiresLastOk(VOID);    /* 1 = last ended attempt saved     */
UINT     AOI_Camera_HiresBusy(VOID);      /* 1 while one is in flight        */
uint8_t *AOI_Camera_HiresFrame(ULONG *width, ULONG *height);
/* Console 'c' = a USER1 press, so the whole inspection can be driven from the
   host over the debug UART (scripted tests, board with nobody in front of it).
   Monotonic counter; the AOI thread acts on every change. */
ULONG    AOI_Camera_UartPress(VOID);
/* Console field-of-view override: 0 = automatic (default - aoi_solve decides),
   '1' / '2' force pads 1-21 / 33-53, '0' returns to automatic. */
ULONG    AOI_Camera_UartFov(VOID);
/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
/* USER CODE BEGIN PD */
typedef enum {
  VIDEO_IDLE = 0,
  VIDEO_START,
  VIDEO_READ,
  VIDEO_WAIT,
}video_streaming_stateTypeDef;

/* USER CODE END PD */

/* USER CODE BEGIN 1 */

/* USER CODE END 1 */

#ifdef __cplusplus
}
#endif
#endif  /* __UX_HOST_VIDEO_H__ */