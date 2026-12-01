 /**
 ******************************************************************************
 * @file    main.h
 * @author  GPM Application Team
 *
 ******************************************************************************
 * @attention
 *
 * Copyright (c) 2023 STMicroelectronics.
 * All rights reserved.
 *
 * This software is licensed under terms that can be found in the LICENSE file
 * in the root directory of this software component.
 * If no LICENSE file comes with this software, it is provided AS-IS.
 *
 ******************************************************************************
 */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef MAIN_H
#define MAIN_H

/* Includes ------------------------------------------------------------------*/
#include "stm32n6xx_hal.h"

/* Exported types ------------------------------------------------------------*/
/* Exported constants --------------------------------------------------------*/
/* Exported macro ------------------------------------------------------------*/
/* Exported functions ------------------------------------------------------- */

/** @brief Unrecoverable init failure: logs and halts. Defined in main.c. */
void Error_Handler(void);

/** @brief Create the console mutex that serialises printf() between threads.
  *        Call from tx_application_define(), before any thread prints. */
void AOI_Console_RtosInit(void);

/* Nonzero while Capture_Hires owns USART1 RX and protocol TX. */
extern volatile uint32_t aoi_uart_injection_active;

#endif /* MAIN_H */

