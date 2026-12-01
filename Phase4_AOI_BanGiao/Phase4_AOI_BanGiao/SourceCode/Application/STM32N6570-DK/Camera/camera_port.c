/**
  ******************************************************************************
  * @file    camera_port.c
  * @brief   Board plumbing for the USB host controller the camera hangs off.
  *
  * Ported from the Phase 2 Ux_Host_VIDEO application (Core/Src/main.c and
  * stm32n6xx_hal_msp.c), where this exact configuration ran 1280x720 MJPEG at
  * 29 whole frames/s. Phase 3's own USB code is the opposite direction (device
  * / CDC, Src/usb_otg.c) and is retired by the camera build.
  *
  * Differences from Phase 2 that matter:
  *   - dma_enable = ENABLE   : the host controller DMAs straight into the USBX
  *                             payload buffers. Phase 3's device path used FIFO
  *                             mode; do not copy that here.
  *   - Sof_enable = ENABLE   : HAL_HCD_SOF_Callback is what raises the USBX
  *                             scheduler flag, and isochronous transfers need
  *                             it. Without it periodic transfers are submitted
  *                             back-to-back from URB_DONE and miss slots.
  *   - the handle sits in .UsbHpcdSection, which the linker script puts in
  *     AXISRAM6 (non-AXISRAM1, see PHASE4_PLAN.md).
  ******************************************************************************
  */

#include "main.h"
#include "camera_port.h"
#include "stm32n6570_discovery_usbpd_pwr.h"

#include <string.h>

/* The HCD handle is touched by the controller's DMA; keep it out of AXISRAM1
   and in the region the camera path owns. */
#if defined ( __ICCARM__ ) /* IAR Compiler */
#pragma location = ".UsbHpcdSection"
#else /* GNU and AC6 Compiler */
__attribute__((section(".UsbHpcdSection")))
#endif
HCD_HandleTypeDef hhcd_USB1_OTG_HS;

void MX_USB1_OTG_HS_HCD_Init(void)
{
  memset(&hhcd_USB1_OTG_HS, 0x0, sizeof(HCD_HandleTypeDef));

  hhcd_USB1_OTG_HS.Instance = USB1_OTG_HS;
  hhcd_USB1_OTG_HS.Init.Host_channels = 16;
  hhcd_USB1_OTG_HS.Init.speed = HCD_SPEED_HIGH;
  hhcd_USB1_OTG_HS.Init.dma_enable = ENABLE;
  hhcd_USB1_OTG_HS.Init.phy_itface = USB_OTG_HS_EMBEDDED_PHY;
  hhcd_USB1_OTG_HS.Init.Sof_enable = ENABLE;
  hhcd_USB1_OTG_HS.Init.vbus_sensing_enable = DISABLE;

  if (HAL_HCD_Init(&hhcd_USB1_OTG_HS) != HAL_OK)
  {
    Error_Handler();
  }
}

void AOI_CameraPort_RifConfig(void)
{
  /* The OTG controller is an AXI master reading/writing the USBX payload
     buffers, and its registers are a secure slave. Both have to be opened to
     the application's compartment or every transfer faults. */
  RIMC_MasterConfig_t rimc = {0};

  rimc.MasterCID = RIF_CID_1;
  rimc.SecPriv   = RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV;

  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_OTG1, &rimc);
  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_OTG2, &rimc);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_OTG1HS,
                                        RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_OTG2HS,
                                        RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
}

/**
  * @brief  Make the USB DMA region non-cacheable for the CPU's D-cache.
  *
  * The OTG controller DMAs straight into the USBX pool, which lives in
  * AXISRAM6 (.axisram6_section). A bus master reads and writes the physical
  * memory, not the Cortex-M55 D-cache: a SETUP packet the CPU wrote can still
  * be sitting in the cache when the controller sends it, and IN data the
  * controller wrote can be hidden behind a stale cache line. Phase 3 enables
  * the D-cache (USE_DCACHE) and never configured the MPU, so the first Phase 4
  * boot with a camera attached connected at high speed and then failed
  * enumeration twice. Phase 2 marked its USBX region non-cacheable the same
  * way (MPU_Config in its main.c). PSRAM is left cached - Phase 3's code
  * cleans/invalidates its PSRAM buffers explicitly, and so does aoi_lcd.c.
  *
  * Call before the D-cache is enabled.
  */
extern uint8_t __usb_nocache_start__[];   /* STM32N657xx.ld, .axisram6_section */
extern uint8_t __usb_nocache_end__[];

void AOI_CameraPort_MpuConfig(void)
{
  MPU_Region_InitTypeDef     region = {0};
  MPU_Attributes_InitTypeDef attr   = {0};
  uint32_t primask = __get_PRIMASK();

  __disable_irq();
  HAL_MPU_Disable();

  attr.Attributes = INNER_OUTER(MPU_NOT_CACHEABLE);
  attr.Number     = MPU_ATTRIBUTES_NUMBER0;
  HAL_MPU_ConfigMemoryAttributes(&attr);

  /* Only the HCD handle + USBX pool (payload buffers, aligned ISO buffers),
     bounded by linker symbols. The first version covered all of AXISRAM6 and
     made the preview scaler 4-6x slower (band_buf lives there too). Both
     symbols are 32-byte aligned, which is the MPU's granularity. */
  region.Enable           = MPU_REGION_ENABLE;
  region.Number           = MPU_REGION_NUMBER0;
  region.BaseAddress      = (uint32_t)__usb_nocache_start__;
  region.LimitAddress     = (uint32_t)__usb_nocache_end__ - 1UL;
  region.DisableExec      = MPU_INSTRUCTION_ACCESS_DISABLE;   /* data + stacks only */
  region.AccessPermission = MPU_REGION_ALL_RW;
  region.IsShareable      = MPU_ACCESS_NOT_SHAREABLE;
  region.AttributesIndex  = MPU_ATTRIBUTES_NUMBER0;
  HAL_MPU_ConfigRegion(&region);

  /* Everything else keeps the default memory map for privileged code. */
  HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);

  __set_PRIMASK(primask);
}

static int vbus_ready;   /* TCPP03 initialised: status reads are allowed */

/**
  * @brief  Turn VBUS on at CN18.
  *
  * The HY-6110 is self-powered (12 V) but, like any compliant self-powered
  * device, only connects its D+ pull-up once it sees VBUS. On this board VBUS
  * at CN18 is switched by the TCPP03 protection chip (I2C2, enable on PA4).
  * Phase 2 got this from the full USB-PD stack (source role): on a Type-C
  * attach its CAD/PWR layers called exactly the BSP sequence below - that is
  * how its camera enumerated, even though its usbpd_pwr_user.c only held
  * weak stubs (the linker map shows the real BSP driver was used). Phase 4
  * has no USB-PD stack, so it sources VBUS unconditionally at start-up. The
  * first Phase 4 run without this: camera plugged in, HPRT line state SE0,
  * no connect interrupt, nothing enumerated.
  *
  * Consequence to keep in mind: CN18 now always drives 5 V. Plug only a
  * device into it, never a PC.
  * @retval 0, or -n = the step that failed (logged by the caller).
  */
int32_t AOI_CameraPort_VbusOn(void)
{
  /* Re-arming after AOI_CameraPort_VbusOff() only has to close the provider
     switch again: the chip keeps its role and NORMAL mode, and running the
     whole bring-up a second time would re-enter LOWPOWER on the way. */
  if (vbus_ready)
  {
    return (BSP_USBPD_PWR_VBUSOn(USBPD_PWR_TYPE_C_PORT_1) == BSP_ERROR_NONE) ? 0 : -5;
  }

  if (BSP_USBPD_PWR_Init(USBPD_PWR_TYPE_C_PORT_1) != BSP_ERROR_NONE)
  {
    return -1;   /* TCPP03 enable pin / I2C2 / chip identification */
  }
  /* Leave hibernate (dead-battery Rd on CC, provider switch forced off). */
  if (BSP_USBPD_PWR_SetPowerMode(USBPD_PWR_TYPE_C_PORT_1, USBPD_PWR_MODE_LOWPOWER) != BSP_ERROR_NONE)
  {
    return -2;
  }
  if (BSP_USBPD_PWR_SetRole(USBPD_PWR_TYPE_C_PORT_1, POWER_ROLE_SOURCE) != BSP_ERROR_NONE)
  {
    return -3;
  }
  /* What the USB-PD stack's CAD layer does on an attach, before enabling
     VBUS, is BSP_USBPD_PWR_VBUSInit(): TCPP03 to NORMAL mode, plus the ADC
     that measures VBUS. The first Phase 4 attempt skipped it and left the chip
     in LOWPOWER - the BSP reported success, the camera still saw no VBUS.
     Only the NORMAL-mode half is done here: VBUSInit's ADC set-up hands
     HAL_RCCEx_PeriphCLKConfig() a struct whose AdcDivider is never
     initialised, which trips assert_param under this firmware's
     USE_FULL_ASSERT (seen as a HardFault from the __BKPT in assert_failed).
     Phase 2 built without USE_FULL_ASSERT, so it never noticed. */
  if (BSP_USBPD_PWR_SetPowerMode(USBPD_PWR_TYPE_C_PORT_1, USBPD_PWR_MODE_NORMAL) != BSP_ERROR_NONE)
  {
    return -4;
  }
  /* Open the consumer gate, close the provider gate: 5 V out on CN18. */
  if (BSP_USBPD_PWR_VBUSOn(USBPD_PWR_TYPE_C_PORT_1) != BSP_ERROR_NONE)
  {
    return -5;
  }
  vbus_ready = 1;
  return 0;
}

/**
  * @brief  Open the provider switch: CN18 loses VBUS.
  *
  * Electrically the same thing as unplugging the camera - the HY-6110 drops
  * its D+ pull-up, the host controller reports a disconnect and USBX tears the
  * device down. That is the only way found to revive the camera's USB bridge
  * once it stops sending payloads (it enumerates, answers every control
  * request and streams nothing); before this, the recovery was a human pulling
  * the cable. Pair it with AOI_CameraPort_VbusOn() after ~1 s so the bridge
  * really powers down.
  */
int32_t AOI_CameraPort_VbusOff(void)
{
  if (!vbus_ready)
  {
    return -1;
  }
  if (BSP_USBPD_PWR_VBUSOff(USBPD_PWR_TYPE_C_PORT_1) != BSP_ERROR_NONE)
  {
    return -2;
  }
  return 0;
}

void AOI_CameraPort_Status(uint8_t *gdp_closed, uint32_t *hprt)
{
  uint8_t on = 0U;

  /* No VBUS voltage here: the BSP measures it through the ADC path that is
     deliberately not initialised (see AOI_CameraPort_VbusOn). The TCPP03's
     own acknowledge of its provider switch is read over I2C instead. */
  if (vbus_ready)
  {
    if (BSP_USBPD_PWR_VBUSIsOn(USBPD_PWR_TYPE_C_PORT_1, &on) != BSP_ERROR_NONE)
    {
      on = 0xFFU;
    }
  }
  *gdp_closed = on;
  /* HPRT (host port control/status, core offset 0x440): bit 0 = device
     connected, bit 2 = port enabled, bits 11:10 = D+/D- line state,
     bit 12 = port power, bits 18:17 = speed. */
  *hprt = *(uint32_t *)((uintptr_t)USB1_OTG_HS + 0x440UL);
}

/**
  * @brief HCD MSP init: VDDUSB, PHY clocks, resets and the interrupt.
  * @note  Verbatim from Phase 2. The PHY register write and the reset order are
  *        not optional - the controller does not enumerate without them.
  */
void HAL_HCD_MspInit(HCD_HandleTypeDef *hhcd)
{
  if (hhcd->Instance == USB1_OTG_HS)
  {
    RCC_PeriphCLKInitTypeDef PeriphClkInitStruct = {0};

    /* Enable VDDUSB */
    __HAL_RCC_PWR_CLK_ENABLE();
    HAL_PWREx_EnableVddUSBVMEN();
    while (__HAL_PWR_GET_FLAG(PWR_FLAG_USB33RDY))
    {
    }
    HAL_PWREx_EnableVddUSB();

    /* Phase 4: turn HSE on. The PHY is clocked from HSE, but this firmware
       inherits Phase 3's clock tree, which runs entirely on HSI and never
       starts HSE (Phase 2 got it from its SystemClock_Config). Without it
       HAL_HCD_Init() times out in the core reset and ends in Error_Handler -
       exactly what the first Phase 4 boot did (stack: USBX_APP_Host_Init ->
       MX_USB1_OTG_HS_HCD_Init). Same call as Phase 3's usb_otg.c: HSE only,
       every PLL left alone, so the CPU/NPU/display clocks are untouched. */
    {
      RCC_OscInitTypeDef hse = {0};

      hse.OscillatorType = RCC_OSCILLATORTYPE_HSE;
      hse.HSEState       = RCC_HSE_BYPASS_DIGITAL;
      hse.PLL1.PLLState  = RCC_PLL_NONE;
      hse.PLL2.PLLState  = RCC_PLL_NONE;
      hse.PLL3.PLLState  = RCC_PLL_NONE;
      hse.PLL4.PLLState  = RCC_PLL_NONE;
      if (HAL_RCC_OscConfig(&hse) != HAL_OK)
      {
        Error_Handler();
      }
    }

    PeriphClkInitStruct.PeriphClockSelection = RCC_PERIPHCLK_USBOTGHS1;
    PeriphClkInitStruct.UsbOtgHs1ClockSelection = RCC_USBOTGHS1CLKSOURCE_HSE_DIRECT;
    if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInitStruct) != HAL_OK)
    {
      Error_Handler();
    }

    /* USB OTG HS PHY1 reference clock */
    PeriphClkInitStruct.PeriphClockSelection = RCC_PERIPHCLK_USBPHY1;
    PeriphClkInitStruct.UsbPhy1ClockSelection = RCC_USBPHY1CLKSOURCE_HSE_DIRECT;
    if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInitStruct) != HAL_OK)
    {
      Error_Handler();
    }

    __HAL_RCC_GPIOA_CLK_ENABLE();

    LL_AHB5_GRP1_ForceReset(0x00800000);
    __HAL_RCC_USB1_OTG_HS_FORCE_RESET();
    __HAL_RCC_USB1_OTG_HS_PHY_FORCE_RESET();

    LL_RCC_HSE_SelectHSEDiv2AsDiv2Clock();
    LL_AHB5_GRP1_ReleaseReset(0x00800000);

    __HAL_RCC_USB1_OTG_HS_CLK_ENABLE();

    /* A few clock cycles are needed before the PHY registers answer. */
    HAL_Delay(1);

    USB1_HS_PHYC->USBPHYC_CR &= ~(0x7U << 0x4);
    USB1_HS_PHYC->USBPHYC_CR |= (0x1U << 16) |
                                (0x2U << 4)  |
                                (0x1U << 2)  |
                                 0x1U;

    __HAL_RCC_USB1_OTG_HS_PHY_RELEASE_RESET();
    HAL_Delay(1);
    __HAL_RCC_USB1_OTG_HS_RELEASE_RESET();

    __HAL_RCC_USB1_OTG_HS_PHY_CLK_ENABLE();

    HAL_NVIC_SetPriority(USB1_OTG_HS_IRQn, 7, 0);
    HAL_NVIC_EnableIRQ(USB1_OTG_HS_IRQn);
  }
}

void HAL_HCD_MspDeInit(HCD_HandleTypeDef *hhcd)
{
  if (hhcd->Instance == USB1_OTG_HS)
  {
    __HAL_RCC_USB1_OTG_HS_CLK_DISABLE();
    __HAL_RCC_USB1_OTG_HS_PHY_CLK_DISABLE();

    if (__HAL_RCC_PWR_IS_CLK_ENABLED())
    {
      HAL_PWREx_DisableVddUSB();
    }
    else
    {
      __HAL_RCC_PWR_CLK_ENABLE();
      HAL_PWREx_DisableVddUSB();
      __HAL_RCC_PWR_CLK_DISABLE();
    }

    HAL_NVIC_DisableIRQ(USB1_OTG_HS_IRQn);
  }
}
