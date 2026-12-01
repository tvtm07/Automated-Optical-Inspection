/**
  ******************************************************************************
  * @file    usbx_cdc.c
  * @brief   Standalone (no RTOS) USBX CDC-ACM app glue.
  *
  *          USBX device stack is pumped from the PCD SOF interrupt
  *          (usbx_device_cb -> ux_system_tasks_run x2). The superloop reads
  *          and writes the CDC pipes via USBX_CDC_Read()/Write(). This is the
  *          arrangement that enumerates + streams the live preview reliably.
  *          The capture path in main.c must keep calling USBFrameRx_Poll()
  *          while it waits, so the bulk-OUT endpoint is never left un-drained
  *          long enough to back the PC up / wedge.
  ******************************************************************************
  */
#include <string.h>
#include <stdio.h>

#include "usbx_cdc.h"
#include "main.h"
#include "ux_api.h"
#include "ux_dcd_stm32.h"
#include "ux_device_class_cdc_acm.h"
#include "ux_device_descriptors.h"

extern PCD_HandleTypeDef hpcd_USB_OTG_HS1;
void MX_USB1_OTG_HS_PCD_Init(void);

#define USBX_MEM_SIZE (24 * 1024)
__ALIGN_BEGIN static uint8_t usbx_mem_pool[USBX_MEM_SIZE] __ALIGN_END;

#define RX_PACKET_SIZE 512

static UX_SLAVE_CLASS_CDC_ACM * volatile cdc_acm;

/* The bulk-OUT endpoint is drained from the SOF interrupt (every 125 us) into
 * this lock-free SPSC ring; the superloop's USBX_CDC_Read() only copies from
 * the ring and never calls USBX. That way a blocking printf / LCD blit /
 * inference in the superloop cannot leave the RxFIFO un-serviced long enough
 * to overflow (which drops packets and desyncs the frame assembler - exactly
 * what broke the capture). ux_system_tasks_run() x2 (the enumeration path,
 * unchanged) still runs first; the drain is a no-op until the port is open. */
#define CDC_RX_RING_SZ   (128u * 1024u)
#define CDC_RX_RING_MASK (CDC_RX_RING_SZ - 1u)
static uint8_t           cdc_rx_ring[CDC_RX_RING_SZ];
static volatile uint32_t cdc_rx_head;   /* ISR writes  */
static volatile uint32_t cdc_rx_tail;   /* loop writes */
static uint8_t           cdc_isr_buf[RX_PACKET_SIZE];

/* Instrumentation for the periodic health print (USBX_CDC_GetStats). */
static volatile uint32_t s_rx_total;       /* bytes pushed to the ring       */
static volatile uint32_t s_rx_dropped;     /* bytes lost to a full ring      */
static volatile uint32_t s_rx_stall_evts;
static volatile int      s_last_read_ret;

/* Board -> PC: a single request byte, sent from the SOF ISR (so the whole
 * USBX device stack stays in one context - the thread never calls USBX). */
static volatile uint8_t  cdc_tx_pending;
static volatile uint8_t  cdc_tx_byte;

static void cdc_isr_pump(void)
{
  UX_SLAVE_DEVICE *device = &_ux_system_slave->ux_system_slave_device;
  if (!cdc_acm || device->ux_slave_device_state != UX_DEVICE_CONFIGURED)
  {
    return;
  }

  /* Flush a pending 1-byte request on bulk IN. */
  if (cdc_tx_pending)
  {
    ULONG a = 0;
    if (ux_device_class_cdc_acm_write_run(cdc_acm, (UCHAR *)&cdc_tx_byte, 1, &a) == UX_STATE_NEXT)
    {
      cdc_tx_pending = 0;
    }
  }

  for (int i = 0; i < 12; i++)
  {
    ULONG n = 0;
    UINT  ret = ux_device_class_cdc_acm_read_run(cdc_acm, cdc_isr_buf,
                                                 RX_PACKET_SIZE, &n);
    s_last_read_ret = (int)ret;
    if (ret != UX_STATE_NEXT || n == 0)
    {
      break;
    }

    uint32_t head = cdc_rx_head;
    uint32_t freeb = CDC_RX_RING_SZ - (head - cdc_rx_tail);
    if (n > freeb)
    {
      s_rx_dropped += n;
      continue;
    }
    uint32_t h = head & CDC_RX_RING_MASK;
    uint32_t first = CDC_RX_RING_SZ - h;
    if (n <= first)
    {
      memcpy(&cdc_rx_ring[h], cdc_isr_buf, n);
    }
    else
    {
      memcpy(&cdc_rx_ring[h], cdc_isr_buf, first);
      memcpy(&cdc_rx_ring[0], cdc_isr_buf + first, n - first);
    }
    __DMB();
    cdc_rx_head = head + n;
    s_rx_total += n;
  }
}

static UINT usbx_device_cb(ULONG cb_evt)
{
#if defined(UX_DEVICE_STANDALONE)
  if (cb_evt == UX_DCD_STM32_SOF_RECEIVED)
  {
    ux_system_tasks_run();
    ux_system_tasks_run();
    cdc_isr_pump();
  }
#endif
  return 0;
}

static VOID USBD_CDC_ACM_Activate(VOID *cdc_acm_instance)
{
  cdc_acm = (UX_SLAVE_CLASS_CDC_ACM *)cdc_acm_instance;
  printf("USBX-CDC: PC connected (COM port opened)\n");
}

static VOID USBD_CDC_ACM_Deactivate(VOID *cdc_acm_instance)
{
  UX_PARAMETER_NOT_USED(cdc_acm_instance);
  cdc_acm = UX_NULL;
  printf("USBX-CDC: PC disconnected (COM port closed)\n");
}

static VOID USBD_CDC_ACM_ParameterChange(VOID *cdc_acm_instance)
{
  UX_PARAMETER_NOT_USED(cdc_acm_instance);
}

uint32_t USBX_CDC_Read(uint8_t *dst, uint32_t max_len)
{
  uint32_t head = cdc_rx_head;
  __DMB();
  uint32_t tail = cdc_rx_tail;
  uint32_t avail = head - tail;
  if (avail == 0 || max_len == 0)
  {
    return 0;
  }

  uint32_t n = (avail < max_len) ? avail : max_len;
  uint32_t t = tail & CDC_RX_RING_MASK;
  uint32_t first = CDC_RX_RING_SZ - t;
  if (n <= first)
  {
    memcpy(dst, &cdc_rx_ring[t], n);
  }
  else
  {
    memcpy(dst, &cdc_rx_ring[t], first);
    memcpy(dst + first, &cdc_rx_ring[0], n - first);
  }
  __DMB();
  cdc_rx_tail = tail + n;
  return n;
}

/* Queue a 1-byte request for the SOF ISR to send. Returns 1 once the ISR has
 * actually put it on the wire (the host reads it within a frame or two). */
uint32_t USBX_CDC_Write(const uint8_t *src, uint32_t len)
{
  if (len == 0 || !cdc_acm)
  {
    return 0;
  }
  cdc_tx_byte = src[0];
  __DMB();
  cdc_tx_pending = 1;

  uint32_t t0 = HAL_GetTick();
  while (cdc_tx_pending && (HAL_GetTick() - t0) < 100u)
  {
    /* spin - the SOF ISR flushes it */
  }
  return cdc_tx_pending ? 0u : 1u;
}

/* Call ~once per second. Snapshot + byte rate since the previous call.
 * `dropped` = total bytes lost because the superloop did not drain the ring
 * fast enough (should stay 0). */
void USBX_CDC_GetStats(uint32_t *rx_total, uint32_t *rx_rate,
                       int *configured, int *dropped)
{
  static uint32_t prev_total;
  UX_SLAVE_DEVICE *device = &_ux_system_slave->ux_system_slave_device;
  uint32_t total = s_rx_total;
  uint32_t rate  = total - prev_total;
  prev_total = total;
  if (rate == 0 && total > 0) { s_rx_stall_evts++; }

  if (rx_total)      *rx_total      = total;
  if (rx_rate)       *rx_rate       = rate;
  if (dropped)       *dropped       = (int)s_rx_dropped;
  if (configured)    *configured    = (device->ux_slave_device_state == UX_DEVICE_CONFIGURED) && (cdc_acm != UX_NULL);
  (void)s_last_read_ret;
}

int USBX_CDC_Init(void)
{
  ULONG desc_hs_len, desc_fs_len, str_len, langid_len;
  uint8_t *desc_hs, *desc_fs, *str, *langid;
  UINT ret;

  ret = ux_system_initialize(usbx_mem_pool, USBX_MEM_SIZE, UX_NULL, 0);
  if (ret != UX_SUCCESS)
  {
    return (int)ret;
  }

  desc_hs = USBD_Get_Device_Framework_Speed(USBD_HIGH_SPEED, &desc_hs_len);
  desc_fs = USBD_Get_Device_Framework_Speed(USBD_FULL_SPEED, &desc_fs_len);
  str = USBD_Get_String_Framework(&str_len);
  langid = USBD_Get_Language_Id_Framework(&langid_len);

  ret = ux_device_stack_initialize(desc_hs, desc_hs_len, desc_fs, desc_fs_len,
                                   str, str_len, langid, langid_len, usbx_device_cb);
  if (ret != UX_SUCCESS)
  {
    return (int)ret;
  }

  UX_SLAVE_CLASS_CDC_ACM_PARAMETER cdc_acm_parameter;
  cdc_acm_parameter.ux_slave_class_cdc_acm_instance_activate   = USBD_CDC_ACM_Activate;
  cdc_acm_parameter.ux_slave_class_cdc_acm_instance_deactivate = USBD_CDC_ACM_Deactivate;
  cdc_acm_parameter.ux_slave_class_cdc_acm_parameter_change    = USBD_CDC_ACM_ParameterChange;

  ret = ux_device_stack_class_register(_ux_system_slave_class_cdc_acm_name,
                                       ux_device_class_cdc_acm_entry,
                                       USBD_Get_Configuration_Number(CLASS_TYPE_CDC_ACM, 0),
                                       USBD_Get_Interface_Number(CLASS_TYPE_CDC_ACM, 0),
                                       &cdc_acm_parameter);
  if (ret != UX_SUCCESS)
  {
    return (int)ret;
  }

  MX_USB1_OTG_HS_PCD_Init();

  ret = ux_dcd_stm32_initialize((ULONG)USB1_OTG_HS, (ULONG)&hpcd_USB_OTG_HS1);
  if (ret != UX_SUCCESS)
  {
    return (int)ret;
  }

  /* Without this the peripheral never signals its presence to the host (no
   * pull-up) - the board simply never enumerates as a USB device. */
  HAL_PCD_Start(&hpcd_USB_OTG_HS1);
  return 0;
}

/* USBX standalone interrupt-lock primitives (no ThreadX) - PRIMASK based. */
ALIGN_TYPE _ux_utility_interrupt_disable(VOID)
{
  ALIGN_TYPE ret = __get_PRIMASK();
  __disable_irq();
  return ret;
}

VOID _ux_utility_interrupt_restore(ALIGN_TYPE flags)
{
  if (!flags)
  {
    __enable_irq();
  }
}
