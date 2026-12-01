/**
  ******************************************************************************
  * @file    usb_otg.c
  * @brief   USB1_OTG_HS PCD init - copied from the proven-working
  *          Phase4_USB_Image_Display configuration (same board, same
  *          peripheral, already validated end-to-end on real hardware).
  ******************************************************************************
  */
#include "main.h"
#include <string.h>

/* PHY/controller reset sequence for USB1_OTG_HS - copied from the
 * proven-working Phase4_USB_Image_Display usb_otg.h (RESET_USB_MACRO). */
#define RESET_USB_MACRO() do { \
    LL_AHB5_GRP1_ForceReset(0x00800000); \
    __HAL_RCC_USB1_OTG_HS_FORCE_RESET(); \
    __HAL_RCC_USB1_OTG_HS_PHY_FORCE_RESET(); \
    LL_RCC_HSE_SelectHSEDiv2AsDiv2Clock(); \
    LL_AHB5_GRP1_ReleaseReset(0x00800000); \
} while(0)

PCD_HandleTypeDef hpcd_USB_OTG_HS1;

void MX_USB1_OTG_HS_PCD_Init(void)
{
  memset(&hpcd_USB_OTG_HS1, 0x0, sizeof(PCD_HandleTypeDef));
  hpcd_USB_OTG_HS1.Instance = USB1_OTG_HS;
  hpcd_USB_OTG_HS1.Init.dev_endpoints = 9;
  hpcd_USB_OTG_HS1.Init.speed = PCD_SPEED_HIGH;
  hpcd_USB_OTG_HS1.Init.phy_itface = USB_OTG_HS_EMBEDDED_PHY;
  hpcd_USB_OTG_HS1.Init.Sof_enable = ENABLE; /* standalone USBX pumps tasks from SOF - see usbx_cdc.c */
  hpcd_USB_OTG_HS1.Init.low_power_enable = DISABLE;
  hpcd_USB_OTG_HS1.Init.lpm_enable = DISABLE;
  hpcd_USB_OTG_HS1.Init.use_dedicated_ep1 = DISABLE;
  hpcd_USB_OTG_HS1.Init.vbus_sensing_enable = DISABLE;
  hpcd_USB_OTG_HS1.Init.dma_enable = DISABLE;
  if (HAL_PCD_Init(&hpcd_USB_OTG_HS1) != HAL_OK)
  {
    while (1) {}
  }

  HAL_PCDEx_SetRxFiFo(&hpcd_USB_OTG_HS1, 0x200);
  HAL_PCDEx_SetTxFiFo(&hpcd_USB_OTG_HS1, 0, 0x10);
  HAL_PCDEx_SetTxFiFo(&hpcd_USB_OTG_HS1, 1, 0x80);
  HAL_PCDEx_SetTxFiFo(&hpcd_USB_OTG_HS1, 2, 0x20);
}

void HAL_PCD_MspInit(PCD_HandleTypeDef* pcdHandle)
{
  RCC_PeriphCLKInitTypeDef PeriphClkInitStruct = {0};
  if(pcdHandle->Instance==USB1_OTG_HS)
  {
    /* The USB1 HS PHY needs HSE as its clock source (HSE_DIV2 below), but
     * this project otherwise runs entirely off HSI (see Hardware_init() in
     * main.c) and never turns HSE on. Without this, HAL_RCCEx_PeriphCLKConfig
     * below silently fails to produce a valid PHY clock and the app hangs
     * here forever with no UART output - confirmed the hard way by seeing
     * the boot banner print but nothing from USBX_CDC_Init() after it.
     * This only enables the HSE oscillator itself (PLLState = NONE for all
     * PLLs) - it does NOT touch the system/CPU clock, which stays on HSI as
     * configured elsewhere for the NPU/camera/display pipeline. */
    RCC_OscInitTypeDef HSE_OscInitStruct = {0};
    HSE_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    HSE_OscInitStruct.HSEState = RCC_HSE_BYPASS_DIGITAL;
    HSE_OscInitStruct.PLL1.PLLState = RCC_PLL_NONE;
    HSE_OscInitStruct.PLL2.PLLState = RCC_PLL_NONE;
    HSE_OscInitStruct.PLL3.PLLState = RCC_PLL_NONE;
    HSE_OscInitStruct.PLL4.PLLState = RCC_PLL_NONE;
    if (HAL_RCC_OscConfig(&HSE_OscInitStruct) != HAL_OK)
    {
      while (1) {}
    }

    PeriphClkInitStruct.PeriphClockSelection = RCC_PERIPHCLK_USBOTGHS1;
    PeriphClkInitStruct.UsbPhy1ClockSelection = RCC_USBPHY1CLKSOURCE_HSE_DIV2;
    PeriphClkInitStruct.UsbOtgHs1ClockSelection = RCC_USBOTGHS1CLKSOURCE_HSE_DIRECT;
    if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInitStruct) != HAL_OK)
    {
      while (1) {}
    }

    HAL_PWREx_EnableVddUSB();
    __HAL_RCC_USB1_OTG_HS_CLK_ENABLE();
    __HAL_RCC_USB1_OTG_HS_PHY_CLK_ENABLE();

    HAL_NVIC_SetPriority(USB1_OTG_HS_IRQn, 7, 0);
    HAL_NVIC_EnableIRQ(USB1_OTG_HS_IRQn);

    RESET_USB_MACRO();
    HAL_Delay(1);

    USB1_HS_PHYC->USBPHYC_CR &= ~(0x7 << 0x4);
    USB1_HS_PHYC->USBPHYC_CR |= (0x1 << 16) |
                                (0x2 << 4)  |
                                (0x1 << 2)  |
                                 0x1U;

    __HAL_RCC_USB1_OTG_HS_PHY_RELEASE_RESET();
    HAL_Delay(1);
    __HAL_RCC_USB1_OTG_HS_RELEASE_RESET();
  }
}

void HAL_PCD_MspDeInit(PCD_HandleTypeDef* pcdHandle)
{
  if(pcdHandle->Instance==USB1_OTG_HS)
  {
    __HAL_RCC_USB1_OTG_HS_CLK_DISABLE();
    __HAL_RCC_USB1_OTG_HS_PHY_CLK_DISABLE();
    HAL_PWREx_DisableVddUSB();
    HAL_NVIC_DisableIRQ(USB1_OTG_HS_IRQn);
  }
}
