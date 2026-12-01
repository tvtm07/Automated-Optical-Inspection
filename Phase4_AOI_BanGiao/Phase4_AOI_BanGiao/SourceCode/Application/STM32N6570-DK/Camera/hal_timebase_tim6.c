/**
  ******************************************************************************
  * @file    hal_timebase_tim6.c
  * @brief   HAL time base on TIM6 instead of SysTick.
  *
  * Why this file exists in Phase 4
  * ------------------------------
  * SysTick can only have one owner and ThreadX claims it: the Cortex-M55 port
  * programs the SysTick reload in _tx_initialize_low_level and defines
  * SysTick_Handler itself (threadx/ports/cortex_m55/gnu/src/
  * tx_initialize_low_level.S). Phase 3 had no RTOS, so its stm32n6xx_it.c
  * owned SysTick_Handler and called HAL_IncTick() - keeping both is a
  * duplicate symbol at link time, and giving SysTick to HAL alone would leave
  * ThreadX without a tick.
  *
  * HAL_GetTick() cannot simply be dropped either: the AOI pipeline times every
  * inference with it, HAL_Delay() runs inside the BSP bring-up, and the JPEG
  * decode deadline in aoi_lcd.c is expressed in HAL ticks. So HAL moves to
  * TIM6 at 1 kHz, which is exactly what the Phase 2 camera application does
  * (Core/Src/stm32n6xx_hal_timebase_tim.c there) - this is that file, kept
  * byte-identical in behaviour, with the interrupt handler living in
  * Src/stm32n6xx_it.c.
  *
  * Overriding the __weak HAL_InitTick() is all it takes: HAL_Init() and every
  * HAL_RCC_ClockConfig() call it, so the tick follows the clock changes made
  * in SystemClock_Config().
  ******************************************************************************
  */

#include "stm32n6xx_hal.h"
#include "stm32n6xx_hal_tim.h"

/* Referenced by TIM6_IRQHandler() in Src/stm32n6xx_it.c. */
TIM_HandleTypeDef htim6;

/**
  * @brief  Configure TIM6 as the HAL time base source, 1 ms per tick.
  * @param  TickPriority  interrupt priority for the tick
  * @retval HAL status
  */
HAL_StatusTypeDef HAL_InitTick(uint32_t TickPriority)
{
  RCC_ClkInitTypeDef clkconfig;
  uint32_t           uwTimclock = 0;
  uint32_t           uwPrescalerValue = 0;
  HAL_StatusTypeDef  status;

  __HAL_RCC_TIM6_CLK_ENABLE();

  HAL_RCC_GetClockConfig(&clkconfig);

  /* The N6 clocks its timers from TIMG = system bus clock >> TIMPRE, not from
     PCLK1 as the generic CubeMX template assumes. In this clock tree the bus
     clock is 400 MHz (IC2) while PCLK1 is 200 MHz (AHB /2), so the template
     ran the HAL tick at 2 kHz - measured on the board: uwTick 37 959 against
     ThreadX's 1 895 ticks at 100 Hz. */
  uwTimclock = HAL_RCCEx_GetTIMGFreq();

  /* Prescale to a 1 MHz counter clock, then count 1000 of them per tick. */
  uwPrescalerValue = (uint32_t)((uwTimclock / 1000000U) - 1U);

  htim6.Instance           = TIM6;
  htim6.Init.Period        = (1000000U / 1000U) - 1U;
  htim6.Init.Prescaler     = uwPrescalerValue;
  htim6.Init.ClockDivision = 0;
  htim6.Init.CounterMode   = TIM_COUNTERMODE_UP;

  status = HAL_TIM_Base_Init(&htim6);
  if (status == HAL_OK)
  {
    status = HAL_TIM_Base_Start_IT(&htim6);
    if (status == HAL_OK)
    {
      if (TickPriority < (1UL << __NVIC_PRIO_BITS))
      {
        HAL_NVIC_SetPriority(TIM6_IRQn, TickPriority, 0U);
        uwTickPrio = TickPriority;
      }
      else
      {
        status = HAL_ERROR;
      }
    }
  }

  HAL_NVIC_EnableIRQ(TIM6_IRQn);

  return status;
}

/**
  * @brief  TIM6 update interrupt -> the HAL tick.
  * @note   Without this the timer runs and its interrupt is serviced, but
  *         HAL's __weak callback is empty: uwTick stays 0 and the first
  *         HAL_Delay() in Hardware_init() never returns (seen on the first
  *         Phase 4 boot: UART initialised, then silence, TIM6 CNT counting,
  *         SR cleared, uwTick = 0). Phase 2 had this callback in its main.c,
  *         which is why copying only its timebase file was not enough.
  *         If another TIM ever needs a period callback, extend this one -
  *         a second definition would not link.
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM6)
  {
    HAL_IncTick();
  }
}

/**
  * @brief  Suspend the tick by masking the TIM6 update interrupt.
  */
void HAL_SuspendTick(void)
{
  __HAL_TIM_DISABLE_IT(&htim6, TIM_IT_UPDATE);
}

/**
  * @brief  Resume the tick.
  */
void HAL_ResumeTick(void)
{
  __HAL_TIM_ENABLE_IT(&htim6, TIM_IT_UPDATE);
}
