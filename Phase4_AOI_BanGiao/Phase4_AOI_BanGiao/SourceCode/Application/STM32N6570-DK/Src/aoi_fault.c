/**
  ******************************************************************************
  * @file    aoi_fault.c
  * @brief   Fault handlers that say why before the board stops.
  *
  * Every fault used to be a bare `while (1)`: the board went silent and the
  * cause had to be dug out over SWD by hand (HardFault from assert_failed's
  * __BKPT, the NPU bus faults of the stack overflow, the camera-path hangs).
  * Now each fault prints one line on the console and leaves the same facts in
  * `aoi_fault_info`, readable over SWD even when the console was not open:
  *
  *   FATAL HardFault in 'AOI inspection': pc=0x34012A3C lr=0x34012A01
  *         cfsr=0x00008200 hfsr=0x40000000 bfar=0x00000000 ...
  *   -> arm-none-eabi-addr2line -e <elf> -f 0x34012A3C 0x34012A01
  *
  * The console is written register by register, not through printf/HAL: the
  * fault may have happened inside either, with the UART handle locked. The
  * board still halts afterwards, so a debugger can attach to the scene.
  ******************************************************************************
  */
#include "stm32n6xx_hal.h"
#include "tx_api.h"

/* ThreadX's own record of the running thread (tx_thread.h, internal). */
extern TX_THREAD *_tx_thread_current_ptr;

typedef struct
{
  uint32_t magic;          /* AOI_FAULT_MAGIC once filled in                 */
  uint32_t exception;      /* IPSR: 3 Hard, 4 MemManage, 5 Bus, 6 Usage,
                              7 Secure, >= 16 an interrupt (IAC)            */
  uint32_t pc, lr, xpsr;   /* stacked by the core at the fault              */
  uint32_t frame;          /* where that frame is                          */
  uint32_t exc_return;
  uint32_t cfsr, hfsr, mmfar, bfar;
  uint32_t sfsr, sfar;     /* SecureFault status / address                  */
  uint32_t iac_isr[5];     /* illegal-access flags per peripheral (IAC)     */
  char     thread[20];     /* ThreadX thread that was running               */
} aoi_fault_t;

#define AOI_FAULT_MAGIC  0xFA17FA17UL

/* Over SWD: `arm-none-eabi-nm <elf> | grep aoi_fault_info` for the address,
   then STM32_Programmer_CLI -c port=SWD mode=HOTPLUG -r32 <addr> 0x60. */
volatile aoi_fault_t aoi_fault_info;

static void fault_putc(char c)
{
  while ((USART1->ISR & USART_ISR_TXE_TXFNF) == 0U)
  {
  }
  USART1->TDR = (uint8_t)c;
}

static void fault_puts(const char *s)
{
  while (*s != '\0')
  {
    fault_putc(*s++);
  }
}

static void fault_hex(const char *label, uint32_t v)
{
  static const char digits[] = "0123456789ABCDEF";

  fault_puts(label);
  fault_puts("0x");
  for (int shift = 28; shift >= 0; shift -= 4)
  {
    fault_putc(digits[(v >> shift) & 0xFU]);
  }
}

static const char *fault_name(uint32_t exception)
{
  switch (exception)
  {
    case 3U:  return "HardFault";
    case 4U:  return "MemManage";
    case 5U:  return "BusFault";
    case 6U:  return "UsageFault";
    case 7U:  return "SecureFault";
    case 12U: return "DebugMonitor";
    default:  return (exception >= 16U) ? "IllegalAccess(IAC)" : "Exception";
  }
}

/* Called from the naked entry stubs below with the stacked frame (MSP or PSP,
   whichever was in use) and EXC_RETURN. Never returns. */
void aoi_fault_report(const uint32_t *frame, uint32_t exc_return)
{
  uint32_t f = (uint32_t)frame;

  __disable_irq();

  aoi_fault_info.exception  = __get_IPSR() & 0x1FFU;
  aoi_fault_info.frame      = f;
  aoi_fault_info.exc_return = exc_return;
  aoi_fault_info.cfsr       = SCB->CFSR;
  aoi_fault_info.hfsr       = SCB->HFSR;
  aoi_fault_info.mmfar      = SCB->MMFAR;
  aoi_fault_info.bfar       = SCB->BFAR;
#if defined(__ARM_FEATURE_CMSE) && (__ARM_FEATURE_CMSE == 3U)
  aoi_fault_info.sfsr       = SAU->SFSR;
  aoi_fault_info.sfar       = SAU->SFAR;
#endif
  if (__HAL_RCC_IAC_IS_CLK_ENABLED())   /* reading it unclocked would fault again */
  {
    for (int i = 0; i < 5; i++)
    {
      aoi_fault_info.iac_isr[i] = IAC->ISR[i];
    }
  }

  /* A corrupt stack pointer is itself a common cause (overflow); only read the
     frame when it is word-aligned and inside the internal SRAM. */
  if (((f & 3U) == 0U) && (f >= 0x34000000UL) && (f < (0x34400000UL - 32U)))
  {
    aoi_fault_info.lr   = frame[5];
    aoi_fault_info.pc   = frame[6];
    aoi_fault_info.xpsr = frame[7];
  }

  {
    const TX_THREAD *t = _tx_thread_current_ptr;
    const char *name   = ((t != TX_NULL) && (t->tx_thread_name != TX_NULL))
                         ? t->tx_thread_name : "(no thread)";
    unsigned n = 0U;

    while ((name[n] != '\0') && (n < sizeof(aoi_fault_info.thread) - 1U))
    {
      aoi_fault_info.thread[n] = name[n];
      n++;
    }
    aoi_fault_info.thread[n] = '\0';
  }
  aoi_fault_info.magic = AOI_FAULT_MAGIC;

  fault_puts("\nFATAL ");
  fault_puts(fault_name(aoi_fault_info.exception));
  fault_puts(" in '");
  fault_puts((const char *)aoi_fault_info.thread);
  fault_puts("':");
  fault_hex(" pc=", aoi_fault_info.pc);
  fault_hex(" lr=", aoi_fault_info.lr);
  fault_hex(" sp=", f);
  fault_hex("\n      cfsr=", aoi_fault_info.cfsr);
  fault_hex(" hfsr=", aoi_fault_info.hfsr);
  fault_hex(" mmfar=", aoi_fault_info.mmfar);
  fault_hex(" bfar=", aoi_fault_info.bfar);
  fault_hex(" sfsr=", aoi_fault_info.sfsr);
  fault_hex(" sfar=", aoi_fault_info.sfar);
  if (aoi_fault_info.exception >= 16U)
  {
    for (int i = 0; i < 5; i++)
    {
      fault_hex((i == 0) ? "\n      iac_isr=" : " ", aoi_fault_info.iac_isr[i]);
    }
  }
  fault_puts("\n-> arm-none-eabi-addr2line -e <elf> -f");
  fault_hex(" ", aoi_fault_info.pc);
  fault_hex(" ", aoi_fault_info.lr);
  fault_puts("\nHalted.\n");

  while ((USART1->ISR & USART_ISR_TC) == 0U)
  {
  }
  while (1)
  {
  }
}

/* Entry stubs: pick the stack the faulting code was using (EXC_RETURN bit 2:
   0 = MSP, 1 = PSP - the ThreadX threads run on PSP), pass it and EXC_RETURN
   on. Naked, so nothing is pushed before the frame is located. */
#define AOI_FAULT_ENTRY(handler)                   \
  __attribute__((naked)) void handler(void)        \
  {                                                \
    __asm volatile(                                \
        "tst   lr, #4          \n"                 \
        "ite   eq              \n"                 \
        "mrseq r0, msp         \n"                 \
        "mrsne r0, psp         \n"                 \
        "mov   r1, lr          \n"                 \
        "b     aoi_fault_report\n");               \
  }

AOI_FAULT_ENTRY(HardFault_Handler)
AOI_FAULT_ENTRY(MemManage_Handler)
AOI_FAULT_ENTRY(BusFault_Handler)
AOI_FAULT_ENTRY(UsageFault_Handler)
AOI_FAULT_ENTRY(SecureFault_Handler)
AOI_FAULT_ENTRY(DebugMon_Handler)
/* Illegal access trapped by the IAC (IAC_Config in main.c) - reported the same
   way, with the per-peripheral flags that say which bus slave was hit. */
AOI_FAULT_ENTRY(IAC_IRQHandler)
