 /**
 ******************************************************************************
 * @file    stm32n6xx_it.c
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

/* Includes ------------------------------------------------------------------*/
#include "stm32n6xx_hal.h"
#include "stm32n6xx_it.h"

/**
  * @brief   This function handles NMI exception.
  * @param  None
  * @retval None
  */
void NMI_Handler(void)
{
}

/* HardFault, MemManage, BusFault, UsageFault, SecureFault and DebugMon live in
   Src/aoi_fault.c: they print the cause on the console and leave it in
   aoi_fault_info before halting, instead of spinning silently.
   (Not a duplicate of ThreadX: the middleware copy of tx_initialize_low_level.S
   exports HardFault/UsageFault handlers, but the app-local copy this project
   builds, Camera/tx_initialize_low_level.S, does not.)

   Phase 4: SVC belongs to ThreadX too - tx_thread_schedule.S defines
   SVC_Handler (it is how the kernel starts the first thread). Phase 3's empty
   one would be a duplicate symbol. */

/* Phase 4: PendSV belongs to ThreadX, like SysTick.
   PendSV is how the scheduler switches threads - the port defines
   PendSV_Handler in tx_thread_schedule.S. Phase 3's version (an infinite loop,
   since a no-RTOS build never takes the exception) would be a duplicate symbol,
   and if it somehow won the link every context switch would hang the CPU. */

/* Phase 4: SysTick belongs to ThreadX.
   The ThreadX Cortex-M55 port defines SysTick_Handler itself (see
   threadx/ports/cortex_m55/gnu/src/tx_initialize_low_level.S) and programs
   SysTick for TX_TIMER_TICKS_PER_SECOND (100 Hz). Keeping Phase 3's
   SysTick_Handler here would be a duplicate symbol at link time - and letting
   HAL own SysTick instead would starve the RTOS of ticks.

   HAL_GetTick() must stay at 1 kHz: the AOI pipeline times inference with it
   and the JPEG decode deadline is 300 ms. So HAL is moved onto TIM6, exactly
   as the Phase 2 camera application does - see HAL_InitTick() in
   Camera/hal_timebase_tim6.c. */
extern TIM_HandleTypeDef htim6;

void TIM6_IRQHandler(void)
{
  HAL_TIM_IRQHandler(&htim6);
}

/******************************************************************************/
/*                 STM32N6xx Peripherals Interrupt Handlers                   */
/*  Add here the Interrupt Handler for the used peripheral(s) (PPP), for the  */
/*  available peripheral interrupt handler's name please refer to the startup */
/*  file (startup_stm32n6xx.s).                                               */
/******************************************************************************/
/* Phase 4: no CSI / DCMIPP handlers. The image comes from the USB camera, the
   on-board sensor path is never initialised, so those interrupts are never
   enabled - and their handlers were the last thing pulling the CSI camera
   middleware into the image. */

/* Phase 4: the board is the USB HOST for the camera, so this interrupt goes to
   the host controller driver. Phase 3's device (PCD) path is retired - see
   Camera/camera_port.c and PHASE4_PLAN.md. */
extern HCD_HandleTypeDef hhcd_USB1_OTG_HS;

/* Time spent in the USB host ISR (DWT cycles), read and cleared once per STAT
   line by Camera/ux_host_video.c. The isochronous completion callback and the
   HCD's resubmission run in here and preempt every thread, including the AOI
   inference thread - so this is the number to watch if inference timings
   drift once the camera is streaming. Ported from the Phase 2 application. */
volatile uint32_t aoi_usb_isr_max_c = 0U;
volatile uint64_t aoi_usb_isr_sum_c = 0U;

void USB1_OTG_HS_IRQHandler(void)
{
  uint32_t isr_c0 = DWT->CYCCNT;

  HAL_HCD_IRQHandler(&hhcd_USB1_OTG_HS);

  {
    uint32_t isr_c = DWT->CYCCNT - isr_c0;

    aoi_usb_isr_sum_c += isr_c;
    if (isr_c > aoi_usb_isr_max_c)
    {
      aoi_usb_isr_max_c = isr_c;
    }
  }
}

/* TCPP03 FLGn (PD10, EXTI10): fault / VBUS events of the chip that switches
   VBUS on CN18. BSP_USBPD_PWR_Init() enables this interrupt, so it must have a
   handler - otherwise the first over-current or over-voltage flag lands in
   the default handler and hangs the board. Same body as Phase 2's. */
#include "stm32n6570_discovery_usbpd_pwr.h"
void TCPP0203_PORT0_FLG_EXTI_IRQHANDLER(void)
{
  if (TCPP0203_PORT0_FLG_EXTI_IS_ACTIVE_FLAG() != RESET)
  {
    BSP_USBPD_PWR_EventCallback(USBPD_PWR_TYPE_C_PORT_1);
    TCPP0203_PORT0_FLG_EXTI_CLEAR_FLAG();
  }
}