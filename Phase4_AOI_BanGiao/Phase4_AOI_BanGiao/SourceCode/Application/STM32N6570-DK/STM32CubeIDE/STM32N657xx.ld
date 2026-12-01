/* Entry Point */
ENTRY(Reset_Handler)

/* Highest address of the user mode stack */
_estack = ORIGIN(AXISRAM1_S) + LENGTH(AXISRAM1_S); /* end of "AXISRAM1_S" Ram type memory */
_sstack = _estack - _Min_Stack_Size;

_Min_Heap_Size = 0x200; /* required amount of heap  */
_Min_Stack_Size = 0x6000; /* required amount of stack - bumped from 0x4000 after
                            a real stack overflow (large aoi_geometry.c call-chain
                            locals inside main()'s single frame corrupted state
                            badly enough to bus-fault the NPU on the next
                            stai_network_run() - confirmed on real hardware).
                            The offending locals are now static instead, but
                            keep the extra margin. */

/* Memories definition */
MEMORY
{
  AXISRAM1_S (xrw)      : ORIGIN = 0x34000400, LENGTH =  1023K
  /* Phase 4: AXISRAM6 is the one internal RAM neither NPU model uses (see the
     memory budget in PHASE4_PLAN.md). The camera path's USBX host pool, JPEG
     copy and scaler band buffer live here so they do not eat AXISRAM1, which
     the AI firmware already fills to ~95 %. Powered on by AOI_Lcd_MemInit(). */
  AXISRAM6 (xrw)        : ORIGIN = 0x34350000, LENGTH =  448K
  FLASH (xrw)           : ORIGIN = 0x71380000, LENGTH =  2M
  PSRAM (xrw)           : ORIGIN = 0x91000000, LENGTH =  16M
}

/* Sections */
SECTIONS
{
  /* The startup code into "RAM" Ram type memory */
  .isr_vector :
  {
    . = ALIGN(4);
    KEEP(*(.isr_vector)) /* Startup code */
    . = ALIGN(4);
  } >AXISRAM1_S

  /* The program code and other data into "RAM" Ram type memory */
  .text :
  {
    . = ALIGN(4);
    *(.text)           /* .text sections (code) */
    *(.text*)          /* .text* sections (code) */
    *(.glue_7)         /* glue arm to thumb code */
    *(.glue_7t)        /* glue thumb to arm code */
    *(.eh_frame)
    *(.RamFunc)        /* .RamFunc sections */
    *(.RamFunc*)       /* .RamFunc* sections */

    KEEP (*(.init))
    KEEP (*(.fini))
    KEEP (*(.keep_me))

    . = ALIGN(4);
    _etext = .;        /* define a global symbols at end of code */
  } >AXISRAM1_S

  .gnu.sgstubs :
  {
    . = ALIGN(4);
    *(.gnu.sgstubs*)   /* Secure Gateway stubs */
    . = ALIGN(4);
  } >AXISRAM1_S

  /* Constant data into "RAM" Ram type memory */
  .rodata :
  {
    . = ALIGN(4);
    *(.rodata)         /* .rodata sections (constants, strings, etc.) */
    *(.rodata*)        /* .rodata* sections (constants, strings, etc.) */
    . = ALIGN(4);
  } >AXISRAM1_S

  .ARM.extab   : {
    . = ALIGN(4);
    *(.ARM.extab* .gnu.linkonce.armextab.*)
    . = ALIGN(4);
  } >AXISRAM1_S

  .ARM : {
    . = ALIGN(4);
    __exidx_start = .;
    *(.ARM.exidx*)
    __exidx_end = .;
    . = ALIGN(4);
  } >AXISRAM1_S

  .preinit_array     :
  {
    . = ALIGN(4);
    PROVIDE_HIDDEN (__preinit_array_start = .);
    KEEP (*(.preinit_array*))
    PROVIDE_HIDDEN (__preinit_array_end = .);
    . = ALIGN(4);
  } >AXISRAM1_S

  .init_array :
  {
    . = ALIGN(4);
    PROVIDE_HIDDEN (__init_array_start = .);
    KEEP (*(SORT(.init_array.*)))
    KEEP (*(.init_array*))
    PROVIDE_HIDDEN (__init_array_end = .);
    . = ALIGN(4);
  } >AXISRAM1_S

  .fini_array :
  {
    . = ALIGN(4);
    PROVIDE_HIDDEN (__fini_array_start = .);
    KEEP (*(SORT(.fini_array.*)))
    KEEP (*(.fini_array*))
    PROVIDE_HIDDEN (__fini_array_end = .);
    . = ALIGN(4);
  } >AXISRAM1_S

  /* Used by the startup to initialize data */
  _sidata = LOADADDR(.data);

  /* Initialized data sections into "RAM" Ram type memory */
  .data :
  {
    . = ALIGN(4);
    _sdata = .;        /* create a global symbol at data start */
    *(.data)           /* .data sections */
    *(.data*)          /* .data* sections */

    . = ALIGN(4);
    _edata = .;        /* define a global symbol at data end */

  } >AXISRAM1_S

  /* Uninitialized data section into "RAM" Ram type memory */
  . = ALIGN(4);
  .bss :
  {
    /* This is used by the startup in order to initialize the .bss section */
    _sbss = .;         /* define a global symbol at bss start */
    __bss_start__ = _sbss;
    *(.bss)
    *(.bss*)
    *(COMMON)

    . = ALIGN(4);
    _ebss = .;         /* define a global symbol at bss end */
    __bss_end__ = _ebss;
  } >AXISRAM1_S

  /* ThreadX asks the linker where free RAM begins: _tx_initialize_low_level
     reads __RAM_segment_used_end__ and passes it to tx_application_define() as
     first_unused_memory. Phase 2 reserved 64 KB of ThreadX heap behind that
     symbol; Phase 4 reserves none. app_azure_rtos.c runs with
     USE_STATIC_ALLOCATION == 1, so it ignores first_unused_memory entirely -
     every byte pool and thread stack is a static array - and AXISRAM1 has only
     ~47 KB of headroom left, which a 64 KB heap would not fit anyway. The
     symbol still has to exist or the ThreadX port does not link. */
  ._threadx_heap (NOLOAD) :
  {
    . = ALIGN(8);
    __RAM_segment_used_end__ = .;
    . = ALIGN(8);
  } >AXISRAM1_S

  /* User_heap_stack section, used to check that there is enough "RAM" Ram  type memory left */
  ._user_heap_stack :
  {
    . = ALIGN(8);
    PROVIDE ( end = . );
    PROVIDE ( _end = . );
    . = . + _Min_Heap_Size;
    . = . + _Min_Stack_Size;
    . = ALIGN(8);
  } >AXISRAM1_S

  .flash_section :
  {
     . = ALIGN(32);
    *(.flash_blob)
    . = ALIGN(32);
  } >FLASH

  .psram_section (NOLOAD):
  {
     . = ALIGN(32);
    *(.psram_bss)
    /* Phase 4: the camera path's 640 KB JPEG assembly buffer
       (ux_host_video.c, video_jpeg_buffer). Without this rule the linker
       places the orphan section in AXISRAM1, which it overflows by ~500 KB.
       NOT the Phase 2 placement: Phase 2 (STM32N657X0HXQ_AXISRAM2_fsbl.ld)
       kept it in a dedicated 768 KB region of internal SRAM, and its
       29 fps / 720p figure was measured that way. Here internal RAM has no
       640 KB to spare (AXISRAM1 ~128 KB free, AXISRAM6 ~67 KB), so it lives
       in PSRAM - fine on paper (~2.4 MB/s of payload copies at 720p against
       tens of MB/s of XSPI throughput) but unmeasured. If the preview's STAT
       line shows fewer whole frames than Phase 2, this buffer is the first
       suspect. */
    . = ALIGN(32);
    *(.capture_bss)
    *(.capture_bss*)
    . = ALIGN(32);
  } >PSRAM

  /* Phase 4 camera path, all of it in AXISRAM6 so AXISRAM1 keeps its ~47 KB of
     headroom for the AI code:
       .UsbHpcdSection  - the HCD handle (USB DMA reads it; kept off AXISRAM1)
       .UsbxPoolSection - the 116 KB USBX host byte pool (payload buffers)
       .axisram6_bss    - the preview JPEG copy and the scaler band buffer
     NOLOAD: never cleared at boot, written before it is read. */
  .axisram6_section (NOLOAD):
  {
    . = ALIGN(32);
    /* Everything the OTG controller DMAs into, and only that: the MPU makes
       [__usb_nocache_start__, __usb_nocache_end__) non-cacheable
       (AOI_CameraPort_MpuConfig). Keep the rest of AXISRAM6 cached - the
       preview scaler reads band_buf ~600k times a frame and ran 4-6x slower
       when the whole region was non-cacheable. */
    __usb_nocache_start__ = .;
    *(.UsbHpcdSection)
    . = ALIGN(32);
    *(.UsbxPoolSection)
    . = ALIGN(32);
    __usb_nocache_end__ = .;
    *(.axisram6_bss)
    . = ALIGN(32);
  } >AXISRAM6

  /* Remove information from the compiler libraries */
  /DISCARD/ :
  {
    libc.a ( * )
    libm.a ( * )
    libgcc.a ( * )
  }

  .ARM.attributes 0 : { *(.ARM.attributes) }
}
