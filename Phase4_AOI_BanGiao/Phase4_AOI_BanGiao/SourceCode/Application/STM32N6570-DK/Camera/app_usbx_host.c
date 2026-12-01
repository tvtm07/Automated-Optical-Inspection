/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    app_usbx_host.c
  * @author  MCD Application Team
  * @brief   USBX host applicative file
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

/* Includes ------------------------------------------------------------------*/
#include "app_usbx_host.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
/* Phase 4: the HCD handle and MX_USB1_OTG_HS_HCD_Init() moved out of main.c
   (where the Phase 2 example kept them) into the camera path's own port file. */
#include "camera_port.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define APP_QUEUE_SIZE  1U
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */
/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
static TX_THREAD ux_host_app_thread;

/* USER CODE BEGIN PV */
TX_THREAD video_app_thread;
UX_HOST_CLASS_VIDEO *video = UX_NULL;


TX_SEMAPHORE video_transfer_semaphore;
TX_EVENT_FLAGS_GROUP ux_app_EventFlag;
TX_QUEUE ux_app_MsgQueue_UCPD;

#if defined(__ICCARM__)
#pragma data_alignment=4
#endif
__ALIGN_BEGIN USB_MODE_STATE USB_Host_State_Msg __ALIGN_END;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
static VOID app_ux_host_thread_entry(ULONG thread_input);
static UINT ux_host_event_callback(ULONG event,
                                   UX_HOST_CLASS *current_class,
                                   VOID *current_instance);
static VOID ux_host_error_callback(UINT system_level,
                                   UINT system_context,
                                   UINT error_code);

/* USER CODE BEGIN PFP */
extern HCD_HandleTypeDef hhcd_USB1_OTG_HS;
extern video_streaming_stateTypeDef video_streaming_state;
/* USER CODE END PFP */

/**
  * @brief  Application USBX Host Initialization.
  * @param  memory_ptr memory pointer
  * @retval status
  */
UINT MX_USBX_Host_Init(VOID *memory_ptr)
{
  UINT ret = UX_SUCCESS;
  UCHAR *pointer;
  TX_BYTE_POOL *byte_pool = (TX_BYTE_POOL *)memory_ptr;

  /* USER CODE BEGIN MX_USBX_Host_Init0 */
  /* USER CODE END MX_USBX_Host_Init0 */

  /* Allocate the stack for USBX memory. */
  if (tx_byte_allocate(byte_pool,
                       (VOID **)&pointer,
                       USBX_HOST_MEMORY_STACK_SIZE,
                       TX_NO_WAIT) != TX_SUCCESS)
  {
    return TX_POOL_ERROR;
  }

  /* Initialize USBX memory. */
  if (ux_system_initialize(pointer,
                           USBX_HOST_MEMORY_STACK_SIZE,
                           UX_NULL,
                           0U) != UX_SUCCESS)
  {
    return UX_ERROR;
  }

  /* Install the host portion of USBX. */
  if (ux_host_stack_initialize(ux_host_event_callback) != UX_SUCCESS)
  {
    return UX_ERROR;
  }

  /* Register USBX error callback. */
  ux_utility_error_callback_register(&ux_host_error_callback);

  /* Initialize the host video class. */
  if (ux_host_stack_class_register(_ux_system_host_class_video_name,
                                   ux_host_class_video_entry) != UX_SUCCESS)
  {
    return UX_ERROR;
  }

  /* USER CODE BEGIN MX_USBX_Host_Init1 */

  /*
   * Create all synchronization objects BEFORE auto-starting worker threads.
   * This avoids races where the video thread or host thread runs before the
   * semaphore / queue it depends on exists.
   */

  if (tx_semaphore_create(&video_transfer_semaphore,
                          "video_transfer_semaphore",
                          0U) != TX_SUCCESS)
  {
    return TX_SEMAPHORE_ERROR;
  }

  /* Allocate memory for the UCPD message queue. */
  if (tx_byte_allocate(byte_pool,
                       (VOID **)&pointer,
                       APP_QUEUE_SIZE * sizeof(ULONG),
                       TX_NO_WAIT) != TX_SUCCESS)
  {
    return TX_POOL_ERROR;
  }

  /* Create the UCPD message queue. */
  if (tx_queue_create(&ux_app_MsgQueue_UCPD,
                      "Message Queue UCPD",
                      TX_1_ULONG,
                      pointer,
                      APP_QUEUE_SIZE * sizeof(ULONG)) != TX_SUCCESS)
  {
    return TX_QUEUE_ERROR;
  }

  /* Phase 4: in Phase 2 the USB-PD stack posted START_USB_HOST on a Type-C
     attach (usbpd_usb_if.c). This firmware has no USB-PD stack, so queue the
     start here - app_ux_host_thread_entry() picks it up right after the HCD is
     registered and calls HAL_HCD_Start(). Without it the host controller is
     never started and nothing ever enumerates. */
  {
    ULONG start_msg = (ULONG)START_USB_HOST;

    if (tx_queue_send(&ux_app_MsgQueue_UCPD, &start_msg, TX_NO_WAIT) != TX_SUCCESS)
    {
      return TX_QUEUE_ERROR;
    }
  }

  /* Create the event flags group. */
  if (tx_event_flags_create(&ux_app_EventFlag,
                            "Event Flag") != TX_SUCCESS)
  {
    return TX_GROUP_ERROR;
  }

  /* Allocate the stack for host application main thread. */
  if (tx_byte_allocate(byte_pool,
                       (VOID **)&pointer,
                       UX_HOST_APP_THREAD_STACK_SIZE,
                       TX_NO_WAIT) != TX_SUCCESS)
  {
    return TX_POOL_ERROR;
  }

  /* Create the host application main thread. */
  if (tx_thread_create(&ux_host_app_thread,
                       UX_HOST_APP_THREAD_NAME,
                       app_ux_host_thread_entry,
                       0U,
                       pointer,
                       UX_HOST_APP_THREAD_STACK_SIZE,
                       UX_HOST_APP_THREAD_PRIO,
                       UX_HOST_APP_THREAD_PREEMPTION_THRESHOLD,
                       UX_HOST_APP_THREAD_TIME_SLICE,
                       UX_HOST_APP_THREAD_START_OPTION) != TX_SUCCESS)
  {
    return TX_THREAD_ERROR;
  }

  /* Video thread stack: a dedicated static buffer, not the 110 KB USBX pool
     (which has almost no slack). 1 KB was enough for the acquisition path but
     the LCD preview calls HAL_JPEG_Init from this thread and that alone uses
     ~1 KB of stack for Huffman-table locals - hence 8 KB. */
  {
    static UCHAR video_thread_stack[8192] __attribute__((aligned(8)));

    if (tx_thread_create(&video_app_thread,
                         "VID App thread",
                         video_thread_entry,
                         0U,
                         video_thread_stack,
                         sizeof(video_thread_stack),
                         30U,
                         30U,
                         UX_HOST_APP_THREAD_TIME_SLICE,
                         TX_AUTO_START) != TX_SUCCESS)
    {
      return TX_THREAD_ERROR;
    }
  }

  /* USER CODE END MX_USBX_Host_Init1 */

  return ret;
}

/**
  * @brief  Function implementing app_ux_host_thread_entry.
  * @param  thread_input user thread input parameter
  * @retval none
  */
static VOID app_ux_host_thread_entry(ULONG thread_input)
{
  /* USER CODE BEGIN app_ux_host_thread_entry */
  UX_PARAMETER_NOT_USED(thread_input);

  USBX_APP_Host_Init();

  while (1)
  {
    if (tx_queue_receive(&ux_app_MsgQueue_UCPD,
                         &USB_Host_State_Msg,
                         TX_WAIT_FOREVER) != TX_SUCCESS)
    {
      Error_Handler();
    }

    if (USB_Host_State_Msg == START_USB_HOST)
    {
      /* Phase 4: VBUS first - the camera will not connect without it. */
      int32_t vbus_rc = AOI_CameraPort_VbusOn();

      if (vbus_rc == 0)
      {
        uint32_t hprt = 0U;
        uint8_t  gdp = 0U;

        AOI_CameraPort_Status(&gdp, &hprt);
        USBH_UsrLog("CN18 VBUS on (TCPP03 normal mode, source): provider switch %s",
                    (gdp == 1U) ? "closed" : ((gdp == 0xFFU) ? "UNREADABLE" : "NOT closed"));
      }
      else
      {
        USBH_ErrLog("CN18 VBUS enable failed at step %d - camera may not connect",
                    (int)(-vbus_rc));
      }
      HAL_HCD_Start(&hhcd_USB1_OTG_HS);
    }
    else if (USB_Host_State_Msg == STOP_USB_HOST)
    {
      HAL_HCD_Stop(&hhcd_USB1_OTG_HS);
    }
    else
    {
      Error_Handler();
    }

    tx_thread_sleep(MS_TO_TICK(10));
  }
  /* USER CODE END app_ux_host_thread_entry */
}

/**
  * @brief  USBX host event callback.
  * @param  event event code
  * @param  current_class pointer to class
  * @param  current_instance pointer to class instance
  * @retval status
  */
UINT ux_host_event_callback(ULONG event,
                            UX_HOST_CLASS *current_class,
                            VOID *current_instance)
{
  UINT status = UX_SUCCESS;

  /* USER CODE BEGIN ux_host_event_callback0 */
  /* USER CODE END ux_host_event_callback0 */

  switch (event)
  {
    case UX_DEVICE_INSERTION:
      /* USER CODE BEGIN UX_DEVICE_INSERTION */
      if ((current_class != UX_NULL) &&
          (current_class->ux_host_class_entry_function == ux_host_class_video_entry))
      {
        if (video == UX_NULL)
        {
          video = (UX_HOST_CLASS_VIDEO *)current_instance;
          video_streaming_state = VIDEO_IDLE;

          USBH_UsrLog("\nUSB Video Device Inserted");
        }
      }
      /* USER CODE END UX_DEVICE_INSERTION */
      break;

    case UX_DEVICE_REMOVAL:
      /* USER CODE BEGIN UX_DEVICE_REMOVAL */
      if ((VOID *)video == current_instance)
      {
        /*
         * Stop the application state machine immediately, but DO NOT free the
         * payload buffers here. The completion callback or the video thread
         * may still be using them. The video thread releases them once it
         * observes that no LIVE instance is left.
         */
        video_streaming_state = VIDEO_IDLE;
        video = UX_NULL;

        USBH_UsrLog("\nUSB Video Device Removal");

        /* Wake the video thread if it is waiting for a transfer completion. */
        tx_semaphore_put(&video_transfer_semaphore);
      }
      /* USER CODE END UX_DEVICE_REMOVAL */
      break;

    case UX_DEVICE_CONNECTION:
      /* USER CODE BEGIN UX_DEVICE_CONNECTION */
      if (video != UX_NULL)
      {
        USBH_UsrLog("\nPID: %#x ",
                    (UINT)_ux_system_host->ux_system_host_device_array
                        ->ux_device_descriptor.idProduct);

        USBH_UsrLog("VID: %#x ",
                    (UINT)_ux_system_host->ux_system_host_device_array
                        ->ux_device_descriptor.idVendor);

        USBH_UsrLog("USB Video Host App...");
        USBH_UsrLog("Video Device is ready...\n");
      }
      /* USER CODE END UX_DEVICE_CONNECTION */
      break;

    case UX_DEVICE_DISCONNECTION:
      /* USER CODE BEGIN UX_DEVICE_DISCONNECTION */
      /* No additional application action is required here. */
      /* USER CODE END UX_DEVICE_DISCONNECTION */
      break;

    default:
      /* USER CODE BEGIN EVENT_DEFAULT */
      /* USER CODE END EVENT_DEFAULT */
      break;
  }

  /* USER CODE BEGIN ux_host_event_callback1 */
  /* USER CODE END ux_host_event_callback1 */

  return status;
}

/**
  * @brief  USBX host error callback.
  * @param  system_level system level parameter
  * @param  system_context system context code
  * @param  error_code error event code
  * @retval none
  */
VOID ux_host_error_callback(UINT system_level,
                            UINT system_context,
                            UINT error_code)
{
  /* USER CODE BEGIN ux_host_error_callback0 */
  UX_PARAMETER_NOT_USED(system_level);
  UX_PARAMETER_NOT_USED(system_context);
  /* USER CODE END ux_host_error_callback0 */

  switch (error_code)
  {
    case UX_DEVICE_ENUMERATION_FAILURE:
      /* USER CODE BEGIN UX_DEVICE_ENUMERATION_FAILURE */
      USBH_UsrLog("USB Device Enumeration Failure");
      /* USER CODE END UX_DEVICE_ENUMERATION_FAILURE */
      break;

    case UX_NO_DEVICE_CONNECTED:
      /* USER CODE BEGIN UX_NO_DEVICE_CONNECTED */
      USBH_UsrLog("USB Device disconnected");
      /* USER CODE END UX_NO_DEVICE_CONNECTED */
      break;

    default:
      /* USER CODE BEGIN ERROR_DEFAULT */
      /* Pool errors only: a double free (USBX detects it and ignores the free)
         or an exhausted pool. Transfer errors are left out on purpose - on an
         isochronous stream they can arrive every microframe. */
      if ((error_code == UX_MEMORY_CORRUPTED) || (error_code == UX_MEMORY_INSUFFICIENT))
      {
        /* Optional diagnostics require an instrumented USBX allocator.
           The bundled upstream allocator does not export these symbols. */
#ifdef AOI_USBX_ALLOCATOR_DIAGNOSTICS
        /* Set by ux_utility_memory_free.c just before it reports: the pointer
           it refused, the code that asked (look it up with addr2line), and
           which check failed (1 outside the pools, 2 unknown pool, 3 already
           free, 4 NULL). */
        extern VOID * volatile _ux_dbg_bad_free_ptr;
        extern VOID * volatile _ux_dbg_bad_free_lr;
        extern volatile UINT   _ux_dbg_bad_free_site;
        USBH_ErrLog("USBX memory error 0x%02X (level %u, context %u) free(%p) from %p check %u",
                    error_code, system_level, system_context,
                    _ux_dbg_bad_free_ptr, _ux_dbg_bad_free_lr, _ux_dbg_bad_free_site);
#else
        USBH_ErrLog("USBX memory error 0x%02X (level %u, context %u)",
                    error_code, system_level, system_context);
#endif
      }
      /* USER CODE END ERROR_DEFAULT */
      break;
  }

  /* USER CODE BEGIN ux_host_error_callback1 */
  /* USER CODE END ux_host_error_callback1 */
}

/* USER CODE BEGIN 1 */

/**
  * @brief  USBX_APP_Host_Init
  *         Initialization of USB Host.
  * @retval none
  */
VOID USBX_APP_Host_Init(VOID)
{
  /* USER CODE BEGIN USB_Host_Init_PreTreatment_0 */
  /* USER CODE END USB_Host_Init_PreTreatment_0 */

  /* Initialize the LL driver. */
  MX_USB1_OTG_HS_HCD_Init();

  /* Register the STM32 USB host controller. */
  ux_host_stack_hcd_register(_ux_system_host_hcd_stm32_name,
                             _ux_hcd_stm32_initialize,
                             USB1_OTG_HS_BASE,
                             (ULONG)&hhcd_USB1_OTG_HS);

  /* USER CODE BEGIN USB_Host_Init_PreTreatment1 */
  USBH_UsrLog(" **** USB OTG HS in HS VIDEO Host **** \n");
  USBH_UsrLog("USB Host Video library started.\n");
  USBH_UsrLog("Starting VIDEO Application");
  USBH_UsrLog("Connect your VIDEO Device");
  /* USER CODE END USB_Host_Init_PreTreatment1 */
}

/* USER CODE END 1 */
