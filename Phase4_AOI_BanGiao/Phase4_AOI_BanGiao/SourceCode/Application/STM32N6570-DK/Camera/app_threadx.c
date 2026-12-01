/**
  ******************************************************************************
  * @file    app_threadx.c
  * @brief   ThreadX application init for the Phase 4 AOI firmware.
  *
  * Phase 3 ran the whole application as a superloop in main(). The USBX *host*
  * video class has no standalone (RTOS-less) mode, so Phase 4 runs under
  * ThreadX and the superloop body becomes AOI_Thread_Entry() (main.c).
  *
  * Call order at boot:
  *   main() -> Hardware_init() -> ... -> MX_ThreadX_Init() -> tx_kernel_enter()
  *   -> tx_application_define() (app_azure_rtos.c) -> App_ThreadX_Init() [here]
  *      and MX_USBX_Host_Init() (app_usbx_host.c, creates the USB threads)
  ******************************************************************************
  */

#include "app_threadx.h"
#include "aoi_lcd.h"
#include "main.h"

/* Static, not from the ThreadX byte pool: the pool is only 1 KB (see
   app_azure_rtos_config.h, TX_APP_MEM_POOL_SIZE) and this stack has to hold
   the AOI call chain - aoi_solve() -> aoi_fit_lattice() alone needs several KB,
   which is why the Phase 3 linker script carries a 24 KB main stack. Placed in
   AXISRAM6 with the rest of the camera path so AXISRAM1 keeps its headroom for
   the AI code and the NPU. */
static TX_THREAD aoi_thread;
static UCHAR aoi_thread_stack[AOI_THREAD_STACK_SIZE]
    __attribute__((section(".axisram6_bss"), aligned(8)));

UINT App_ThreadX_Init(VOID *memory_ptr)
{
  (VOID)memory_ptr;

  /* First thing: the USBX host thread (priority 10) runs as soon as this
     returns and prints its banner before the AOI thread ever starts. */
  AOI_Console_RtosInit();

  /* The LCD lock must exist before the AOI thread draws its first overlay,
     which can be long before the camera delivers a frame. */
  if (AOI_Lcd_RtosInit() != 0)
  {
    return TX_MUTEX_ERROR;
  }

  if (tx_thread_create(&aoi_thread,
                       "AOI inspection",
                       AOI_Thread_Entry,
                       0U,
                       aoi_thread_stack,
                       sizeof(aoi_thread_stack),
                       AOI_THREAD_PRIO,
                       AOI_THREAD_PRIO,
                       TX_NO_TIME_SLICE,
                       TX_AUTO_START) != TX_SUCCESS)
  {
    return TX_THREAD_ERROR;
  }

  return TX_SUCCESS;
}

void MX_ThreadX_Init(void)
{
  tx_kernel_enter();
}

/* ThreadX fills a new thread's stack with TX_STACK_FILL (0xEF bytes; stack
   filling is left on in tx_user.h), and the stack grows down from the top.
   Counting untouched bytes from the bottom gives the headroom the deepest
   call so far left over - the number to watch before adding arrays to the
   geometry, which is what overflowed the 16 KB Phase 3 stack. */
ULONG AOI_Thread_StackFree(VOID)
{
  ULONG n = 0U;

  while ((n < sizeof(aoi_thread_stack)) && (aoi_thread_stack[n] == 0xEFU))
  {
    n++;
  }
  return n;
}

ULONG AOI_Thread_StackSize(VOID)
{
  return (ULONG)sizeof(aoi_thread_stack);
}
