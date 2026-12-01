/**
  ******************************************************************************
  * @file    aoi_lcd.c
  * @brief   Camera preview and still decode on the STM32N6570-DK 800x480 LCD.
  *
  * Preview (720p MJPEG, ~7 ms decode): HW JPEG codec over HPDMA -> YCbCr in
  * PSRAM -> DMA2D converts 48-row bands to RGB565 in AXISRAM6 -> CPU 2x2-box
  * downscale 1280 -> 800 into main.c's background layer (letterboxed 800x450).
  * Still (1080p, USER1): the same decode, then DMA2D straight to RGB888 in
  * PSRAM for the AOI pipeline (AOI_Lcd_JpegToRgb888).
  *
  * Buffers are linker-placed (.psram_bss / .axisram6_bss) - see below. The
  * codec + DMA2D are shared by the preview thread and the AOI thread, so both
  * run under lcd_mutex (AOI_Lcd_Lock).
  ******************************************************************************
  */

#include "main.h"
#include "tx_api.h"
#include "aoi_lcd.h"
#include "stm32n6570_discovery_lcd.h"
#include "stm32n6570_discovery_xspi.h"
#include "stm32n6xx_hal_jpeg.h"
#include "jpeg_utils.h"
#include <string.h>

#define SRC_W   AOI_LCD_PREVIEW_WIDTH      /* 1920 */
#define SRC_H   AOI_LCD_PREVIEW_HEIGHT     /* 1080 */
#define FB_W    800U
#define FB_H    480U

/* Phase 4: every big buffer is a linker-placed array, not a hard-coded address.
   Phase 2 could hard-code 0x90000000 because nothing else used PSRAM; here
   0x90000000-0x90FFFFFF is the NPU's hyperRAM pool (a bigger model spills into
   it) and the application's PSRAM window starts at 0x91000000. .psram_bss is
   that window, shared with the AOI firmware's LCD layers and strip buffer.
   Size: the worst chroma layout the camera may send at 1080p is 4:2:2
   (2 bytes/pixel, MCU-aligned to 1088 rows), and HAL_JPEG_DataReadyCallback()
   below only hands the codec another output chunk if a whole JPG_OUT_CHUNK
   still fits - so allow one extra chunk on top. An earlier "sized to the
   byte" 4:2:0 buffer (3.13 MB) made every 1080p USER1 decode fail with
   rc=-230 on the board; Phase 2's 4 MB happened to be just enough. */
static uint8_t  psram_ycbcr[(1920U * 1088U * 2U) + (2U * 32768U)]   /* 4.24 MB */
    __attribute__((section(".psram_bss"), aligned(32)));

/* Only the software fallback in lcd_present() writes this; both DMA2D paths go
   straight to the panel or to the caller's RGB888 buffer. Sized for the preview
   resolution alone (1280x720) - lcd_present() refuses the fallback above that,
   and the 1080p USER1 capture never takes it. */
static uint16_t psram_rgb[1280U * 720U]                  /* 1.76 MB */
    __attribute__((section(".psram_bss"), aligned(32)));

/* The USER1 capture: one 1920x1080 RGB888 frame. This is the buffer the whole
   AOI pipeline consumes (strip crop -> Model 1 -> geometry -> Model 2), i.e.
   the direct replacement for Phase 3's usb_frame_rx.c hires_frame - same size,
   same layout (R,G,B, row-major, top-left first), filled by the camera instead
   of by the PC. Phase 2 hard-coded it at 0x90A00000, inside what is the NPU's
   hyperRAM pool here. */
uint8_t pc_hires_frame[1920U * 1080U * 3U]              /* shared 6.22 MB */
    __attribute__((section(".psram_bss"), aligned(32)));

#define PSRAM_YCBCR      (psram_ycbcr)
#define PSRAM_RGB        (psram_rgb)
#define PSRAM_YCBCR_CAP  (sizeof(psram_ycbcr))

/* Private copy of the JPEG under preview + the scaler's band buffer, both in
   AXISRAM6 via .axisram6_bss (the USBX host pool shares that region, which is
   why these are no longer at fixed addresses). */
uint8_t aoi_lcd_jpeg_copy[AOI_LCD_JPEG_COPY_CAP]
    __attribute__((section(".axisram6_bss"), aligned(32)));

/* Full-screen downscale: DMA2D converts the decoded YCbCr a band of source rows
   at a time into this internal-RAM buffer, and the CPU box-scales from there
   into the panel. Converting a whole 1280x720 frame at once would need 1.8 MB
   of fast RAM; one 48-row band is 120 KB. 48 rows is a whole number of MCU rows
   for 4:2:0 and 4:2:2. The preview never exceeds 1280 wide (720p); a wider
   frame falls back to the software path. */
#define BAND_LINES   48U
#define BAND_MAX_W   1280U
static uint16_t band_buf[BAND_MAX_W * BAND_LINES]
    __attribute__((section(".axisram6_bss"), aligned(32)));
#define BAND_BUF     (band_buf)

/* Serialises the JPEG codec + DMA2D between the preview thread and the USER1
   capture path, which run in different threads. In Phase 4 it also guards the
   AOI thread's own drawing: the BSP's BSP_LCD_FillRect/FillRGBRect program the
   same global hlcd_dma2d that dma2d_ycbcr_setup() does, so text and boxes on
   the overlay layer must never interleave with a preview conversion. */
static TX_MUTEX lcd_mutex;
static int      lcd_rtos_ready;   /* lcd_mutex + jdec_sem exist               */
static int      lcd_paused;       /* AOI_Lcd_SetPaused(): skip live frames    */

/* Phase 4 does not own the panel. main.c's LCD_init() already brings up LTDC
   with an 800x480 RGB565 background layer (lcd_bg_buffer, in PSRAM) and an
   ARGB4444 overlay above it for the pad boxes and verdicts. The preview draws
   into that existing background layer - main.c hands it over with
   AOI_Lcd_SetFramebuffer() - instead of configuring a second one, which is what
   Phase 2 did when it owned the display. */
static uint16_t *lcd_fb;
#define FB_BYTES  (FB_W * FB_H * 2U)

void AOI_Lcd_SetFramebuffer(void *fb)
{
  lcd_fb = (uint16_t *)fb;
}

static JPEG_HandleTypeDef hjpeg_lcd;
static DMA_HandleTypeDef  hdma_jpeg_in;   /* memory -> JPEG (HPDMA1 Ch0)  */
static DMA_HandleTypeDef  hdma_jpeg_out;  /* JPEG -> memory (HPDMA1 Ch1)  */
static int lcd_ready;

/* Diagnostics, read back over the debugger / printed by the caller. */
volatile uint32_t aoi_lcd_dbg_psram   = 0xFFFFFFFFU; /* PSRAM self-test result */
volatile uint32_t aoi_lcd_dbg_jpeg_cr = 0U;
volatile uint32_t aoi_lcd_dbg_jpeg_sr = 0U;
volatile uint32_t aoi_lcd_dbg_jin_pos = 0U;
volatile uint32_t aoi_lcd_dbg_jout    = 0U;
volatile uint32_t aoi_lcd_dbg_decodes = 0U;
volatile uint32_t aoi_lcd_dbg_timeouts = 0U;
volatile uint32_t aoi_lcd_dbg_ipresets = 0U;   /* hard JPEG-IP resets done   */
volatile uint32_t aoi_lcd_dbg_dmareinits = 0U; /* HPDMA channel rebuilds done */
volatile uint32_t aoi_lcd_dbg_dma2d_frames = 0U; /* frames drawn by DMA2D     */
volatile uint32_t aoi_lcd_dbg_dma2d_fail   = 0U; /* last DMA2D path error code */

/* Pipeline stage timing in microseconds (DWT cycle counter, enabled in
   AOI_Lcd_Init). *_us = most recent frame, *_max_us = worst since the caller
   last cleared it (ux_host_video.c does, once per STAT line). Decode is wall
   time including the 1-tick poll in AOI_Lcd_ShowJpeg, not just codec work. */
volatile uint32_t aoi_lcd_t_decode_us  = 0U, aoi_lcd_t_decode_max_us  = 0U;
volatile uint32_t aoi_lcd_t_convert_us = 0U, aoi_lcd_t_convert_max_us = 0U;
volatile uint32_t aoi_lcd_t_scale_us   = 0U, aoi_lcd_t_scale_max_us   = 0U;

/* Store one stage duration from two DWT CYCCNT samples. CYCCNT wraps every
   ~7 s at 600 MHz; unsigned subtraction absorbs a single wrap. */
static void lcd_stage_record(volatile uint32_t *last_us,
                             volatile uint32_t *max_us,
                             uint32_t c0, uint32_t c1)
{
  uint32_t us = (uint32_t)(((uint64_t)(uint32_t)(c1 - c0) * 1000000ULL) /
                           (uint64_t)SystemCoreClock);

  *last_us = us;
  if (us > *max_us)
  {
    *max_us = us;
  }
}

/* --- HW JPEG (DMA) plumbing --------------------------------------------- */
/* Largest input block per HPDMA transfer: the channel's BNDT field is 16 bits,
   so stay under 0x10000 on a multiple of 16. Also used for the follow-on blocks
   handed out from HAL_JPEG_GetDataCallback. */
#define JPG_IN_BLOCK   0xFFF0U
#define JPG_IN_CHUNK   JPG_IN_BLOCK
#define JPG_OUT_CHUNK  32768U

/* Frames that fell through to the slow software convert + scale path. */
volatile uint32_t aoi_lcd_dbg_sw_frames = 0U;

/* Decode timeouts: input length of the last one, and how many hit frames that
   needed one DMA block (<= JPG_IN_BLOCK) versus several. */
volatile uint32_t aoi_lcd_dbg_jin_len  = 0U;
volatile uint32_t aoi_lcd_dbg_to_small = 0U;
volatile uint32_t aoi_lcd_dbg_to_big   = 0U;

#ifndef TX_TIMER_TICKS_PER_SECOND
#define TX_TIMER_TICKS_PER_SECOND 100U
#endif

static const uint8_t *jin_base;
static uint32_t       jin_len;
static uint32_t       jin_pos;
static uint8_t       *jout_base;
static uint32_t       jout_cap;
static uint32_t       jout_written;
static volatile int   jdec_done;
static volatile int   jdec_error;
static TX_SEMAPHORE   jdec_sem;       /* put by the decode-complete/error IRQ */


void JPEG_IRQHandler(void)              { HAL_JPEG_IRQHandler(&hjpeg_lcd); }
void HPDMA1_Channel0_IRQHandler(void)   { HAL_DMA_IRQHandler(&hdma_jpeg_in); }
void HPDMA1_Channel1_IRQHandler(void)   { HAL_DMA_IRQHandler(&hdma_jpeg_out); }

void HAL_JPEG_InfoReadyCallback(JPEG_HandleTypeDef *hjpeg, JPEG_ConfTypeDef *pInfo)
{
  (void)hjpeg; (void)pInfo;
}

void HAL_JPEG_GetDataCallback(JPEG_HandleTypeDef *hjpeg, uint32_t NbDecodedData)
{
  uint32_t n;
  jin_pos += NbDecodedData;
  if (jin_pos >= jin_len)
  {
    HAL_JPEG_ConfigInputBuffer(hjpeg, NULL, 0);
    return;
  }
  n = jin_len - jin_pos;
  if (n > JPG_IN_CHUNK) { n = JPG_IN_CHUNK; }
  HAL_JPEG_ConfigInputBuffer(hjpeg, (uint8_t *)(uintptr_t)(jin_base + jin_pos), n);
}

void HAL_JPEG_DataReadyCallback(JPEG_HandleTypeDef *hjpeg, uint8_t *pDataOut,
                                uint32_t OutDataLength)
{
  (void)pDataOut;
  jout_written += OutDataLength;
  if (jout_written + JPG_OUT_CHUNK <= jout_cap)
  {
    HAL_JPEG_ConfigOutputBuffer(hjpeg, jout_base + jout_written, JPG_OUT_CHUNK);
  }
  else
  {
    jdec_error = 1;
  }
}

void HAL_JPEG_DecodeCpltCallback(JPEG_HandleTypeDef *hjpeg)
{
  (void)hjpeg;
  jdec_done = 1;
  (void)tx_semaphore_put(&jdec_sem);
}

void HAL_JPEG_ErrorCallback(JPEG_HandleTypeDef *hjpeg)
{
  (void)hjpeg;
  jdec_error = 1;
  jdec_done  = 1;
  (void)tx_semaphore_put(&jdec_sem);
}

/* --- JPEG + HPDMA1 MSP ------------------------------------------------- */

/* Build (or rebuild) the two HPDMA1 channels the JPEG codec streams through.
   Split out of HAL_JPEG_MspInit so the decode-recovery path can rebuild them
   without calling HAL_JPEG_DeInit/Init - that would re-enter MspInit on top of
   itself and wedge the handles permanently. */
static void jpeg_dma_init(JPEG_HandleTypeDef *hjpeg)
{
  DMA_IsolationConfigTypeDef iso;

  iso.CidFiltering = DMA_ISOLATION_ON;
  iso.StaticCid    = DMA_CHANNEL_STATIC_CID_1;

  /* JPEG -> memory */
  hdma_jpeg_out.Instance                 = HPDMA1_Channel1;
  hdma_jpeg_out.Init.Request             = HPDMA1_REQUEST_JPEG_TX;
  hdma_jpeg_out.Init.BlkHWRequest        = DMA_BREQ_SINGLE_BURST;
  hdma_jpeg_out.Init.Direction           = DMA_PERIPH_TO_MEMORY;
  hdma_jpeg_out.Init.SrcInc              = DMA_SINC_FIXED;
  hdma_jpeg_out.Init.DestInc             = DMA_DINC_INCREMENTED;
  hdma_jpeg_out.Init.SrcDataWidth        = DMA_SRC_DATAWIDTH_WORD;
  hdma_jpeg_out.Init.DestDataWidth       = DMA_DEST_DATAWIDTH_WORD;
  hdma_jpeg_out.Init.Priority            = DMA_LOW_PRIORITY_LOW_WEIGHT;
  hdma_jpeg_out.Init.SrcBurstLength      = 8;
  hdma_jpeg_out.Init.DestBurstLength     = 8;
  hdma_jpeg_out.Init.TransferAllocatedPort = DMA_SRC_ALLOCATED_PORT1 | DMA_DEST_ALLOCATED_PORT0;
  hdma_jpeg_out.Init.TransferEventMode   = DMA_TCEM_BLOCK_TRANSFER;
  hdma_jpeg_out.Init.Mode                = DMA_NORMAL;
  (void)HAL_DMA_Init(&hdma_jpeg_out);
  __HAL_LINKDMA(hjpeg, hdmaout, hdma_jpeg_out);
  (void)HAL_DMA_ConfigChannelAttributes(&hdma_jpeg_out,
        DMA_CHANNEL_PRIV | DMA_CHANNEL_SEC | DMA_CHANNEL_SRC_SEC | DMA_CHANNEL_DEST_SEC);
  (void)HAL_DMA_SetIsolationAttributes(&hdma_jpeg_out, &iso);

  /* memory -> JPEG */
  hdma_jpeg_in.Instance                  = HPDMA1_Channel0;
  hdma_jpeg_in.Init.Request              = HPDMA1_REQUEST_JPEG_RX;
  hdma_jpeg_in.Init.BlkHWRequest         = DMA_BREQ_SINGLE_BURST;
  hdma_jpeg_in.Init.Direction            = DMA_MEMORY_TO_PERIPH;
  hdma_jpeg_in.Init.SrcInc               = DMA_SINC_INCREMENTED;
  hdma_jpeg_in.Init.DestInc              = DMA_DINC_FIXED;
  hdma_jpeg_in.Init.SrcDataWidth         = DMA_SRC_DATAWIDTH_WORD;
  hdma_jpeg_in.Init.DestDataWidth        = DMA_DEST_DATAWIDTH_WORD;
  hdma_jpeg_in.Init.Priority             = DMA_LOW_PRIORITY_LOW_WEIGHT;
  hdma_jpeg_in.Init.SrcBurstLength       = 8;
  hdma_jpeg_in.Init.DestBurstLength      = 8;
  hdma_jpeg_in.Init.TransferAllocatedPort = DMA_SRC_ALLOCATED_PORT0 | DMA_DEST_ALLOCATED_PORT1;
  hdma_jpeg_in.Init.TransferEventMode    = DMA_TCEM_BLOCK_TRANSFER;
  hdma_jpeg_in.Init.Mode                 = DMA_NORMAL;
  (void)HAL_DMA_Init(&hdma_jpeg_in);
  __HAL_LINKDMA(hjpeg, hdmain, hdma_jpeg_in);
  (void)HAL_DMA_ConfigChannelAttributes(&hdma_jpeg_in,
        DMA_CHANNEL_PRIV | DMA_CHANNEL_SEC | DMA_CHANNEL_SRC_SEC | DMA_CHANNEL_DEST_SEC);
  (void)HAL_DMA_SetIsolationAttributes(&hdma_jpeg_in, &iso);
}

void HAL_JPEG_MspInit(JPEG_HandleTypeDef *hjpeg)
{
  if (hjpeg->Instance != JPEG) { return; }

  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_JPEG,
                                        RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
  __HAL_RCC_JPEG_CLK_ENABLE();
  __HAL_RCC_HPDMA1_CLK_ENABLE();

  jpeg_dma_init(hjpeg);

  HAL_NVIC_SetPriority(HPDMA1_Channel0_IRQn, 8, 0);
  HAL_NVIC_EnableIRQ(HPDMA1_Channel0_IRQn);
  HAL_NVIC_SetPriority(HPDMA1_Channel1_IRQn, 8, 0);
  HAL_NVIC_EnableIRQ(HPDMA1_Channel1_IRQn);
  HAL_NVIC_SetPriority(JPEG_IRQn, 8, 0);
  HAL_NVIC_EnableIRQ(JPEG_IRQn);
}

/* --- public API -------------------------------------------------------- */

int AOI_Lcd_RtosInit(void)
{
  if (lcd_rtos_ready)
  {
    return 0;
  }
  /* Decode completion is signalled from the JPEG IRQ (see the callbacks), so
     the caller sleeps on this instead of polling one 10 ms tick at a time -
     measured: the poll alone made every decode cost exactly one tick. */
  if (tx_semaphore_create(&jdec_sem, "jpeg dec", 0U) != TX_SUCCESS)
  {
    return -1;
  }
  if (tx_mutex_create(&lcd_mutex, "lcd codec", TX_INHERIT) != TX_SUCCESS)
  {
    return -2;
  }
  lcd_rtos_ready = 1;
  return 0;
}

void AOI_Lcd_Lock(void)
{
  if (lcd_rtos_ready)
  {
    (void)tx_mutex_get(&lcd_mutex, TX_WAIT_FOREVER);
  }
}

void AOI_Lcd_Unlock(void)
{
  if (lcd_rtos_ready)
  {
    (void)tx_mutex_put(&lcd_mutex);
  }
}

int AOI_Lcd_Init(void)
{
  RIMC_MasterConfig_t rimc = {0};

  /* Phase 4 does not bring up PSRAM here. Hardware_init() in main.c already
     clocks XSPI1 and puts the APS256 into memory-mapped mode for the AI
     firmware's own framebuffers, and doing it twice would pull the memory out
     from under live LTDC layers. Phase 2's PSRAM self-test went with it: it
     wrote a pattern across 8 MB from 0x90000000, which in this image is the
     NPU's hyperRAM pool - not free memory. */

  /* --- RIF: LTDC is an AXI master fetching the framebuffer ------------- */
  rimc.MasterCID = RIF_CID_1;
  rimc.SecPriv   = RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV;
  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_LTDC1, &rimc);
  /* DMA2D is an AXI master too: it reads the codec's YCbCr out of PSRAM and
     writes RGB565 straight into lcd_fb. Same compartment as LTDC and HPDMA. */
  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_DMA2D, &rimc);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_DMA2D,
                                        RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_LTDC,
                                        RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_LTDCL1,
                                        RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_JPEG,
                                        RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);

  /* --- LCD panel + LTDC ------------------------------------------------
     Also main.c's job (LCD_init): it configures the panel, the RGB565
     background layer the preview draws into, and the ARGB4444 overlay above it
     that carries the pad boxes and the verdict text. All this path needs is
     the background buffer, handed over by AOI_Lcd_SetFramebuffer().

     (Phase 2's note, kept because it still applies to main.c's LCD_init: the
     layer must be configured with the BSP constant LCD_PIXEL_FORMAT_RGB565,
     not the HAL's LTDC_PIXEL_FORMAT_RGB565, which is 4 on N6 and collides with
     LCD_PIXEL_FORMAT_ARGB4444 - it silently programs the wrong format and the
     colours come out wrong in a brightness-dependent way.) */
  if (lcd_fb == NULL)
  {
    return -4;
  }

  /* --- JPEG codec --------------------------------------------------- */
  hjpeg_lcd.Instance = JPEG;
  if (HAL_JPEG_Init(&hjpeg_lcd) != HAL_OK)
  {
    return -6;
  }
  JPEG_InitColorTables();

  /* Normally already done from tx_application_define() - see
     AOI_Lcd_RtosInit(); harmless to repeat. */
  if (AOI_Lcd_RtosInit() != 0)
  {
    return -10;
  }

  __HAL_RCC_DMA2D_CLK_ENABLE();

  /* Cycle counter for the pipeline stage timers (aoi_lcd_t_*). */
  DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
  DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;

  lcd_ready = 1;
  return 0;
}

int AOI_Lcd_Ready(void) { return lcd_ready; }

/* Force the JPEG handle back to a usable state after a stalled decode.
   The camera truncates the entropy data of many frames (writes EOI early), so
   the HW codec runs out of MCUs and hangs with COF=1 / EOCF=0. HAL_JPEG_Abort
   then busy-waits up to 1 s for COF and can leave State=ERROR; clear both. */
static void jpeg_force_ready(void)
{
  uint32_t deadline;

  hjpeg_lcd.Instance->CONFR0 &= ~JPEG_CONFR0_START;   /* stop the codec first */
  (void)HAL_JPEG_Abort(&hjpeg_lcd);
  hjpeg_lcd.Instance->CR |= JPEG_CR_IFF | JPEG_CR_OFF; /* flush both FIFOs */

  /* What actually freezes the panel is not the JPEG core but the two HPDMA
     channels. After a decode timeout they latch HAL_DMA_STATE_ERROR, and from
     then on every HAL_JPEG_Decode_DMA() is refused up front with
     HAL_ERROR | HAL_JPEG_ERROR_DMA (seen on the wire as "rc=-220" repeating
     forever, aoi_lcd_dbg_decodes frozen, USB still delivering clean 640x480
     frames). Aborting a channel does not clear a latched error, so once that
     happens the channel has to be torn down and rebuilt. */
  (void)HAL_DMA_Abort(&hdma_jpeg_in);
  (void)HAL_DMA_Abort(&hdma_jpeg_out);

  if ((hdma_jpeg_in.State  != HAL_DMA_STATE_READY) ||
      (hdma_jpeg_out.State != HAL_DMA_STATE_READY) ||
      (hdma_jpeg_in.ErrorCode  != HAL_DMA_ERROR_NONE) ||
      (hdma_jpeg_out.ErrorCode != HAL_DMA_ERROR_NONE))
  {
    (void)HAL_DMA_DeInit(&hdma_jpeg_in);
    (void)HAL_DMA_DeInit(&hdma_jpeg_out);
    jpeg_dma_init(&hjpeg_lcd);
    aoi_lcd_dbg_dmareinits++;
  }

  /* IFF/OFF are self-clearing once the core performs the flush. If they are
     still set the core itself is wedged too, and only a peripheral reset gets
     it back. Not HAL_JPEG_DeInit/Init - that re-enters MspInit on top of
     itself and wedges the DMA handles permanently. */
  deadline = HAL_GetTick() + 5U;
  while (((hjpeg_lcd.Instance->CR & (JPEG_CR_IFF | JPEG_CR_OFF)) != 0U) &&
         ((int32_t)(HAL_GetTick() - deadline) < 0))
  {
    /* wait for the flush to retire */
  }

  if ((hjpeg_lcd.Instance->CR & (JPEG_CR_IFF | JPEG_CR_OFF)) != 0U)
  {
    __HAL_RCC_JPEG_FORCE_RESET();
    __HAL_RCC_JPEG_RELEASE_RESET();
    __HAL_JPEG_ENABLE(&hjpeg_lcd);
    aoi_lcd_dbg_ipresets++;
  }

  __HAL_JPEG_CLEAR_FLAG(&hjpeg_lcd, JPEG_FLAG_ALL);
  hjpeg_lcd.State     = HAL_JPEG_STATE_READY;
  hjpeg_lcd.ErrorCode = HAL_JPEG_ERROR_NONE;
  hjpeg_lcd.Context   = 0U;
}

/* Hardware path: DMA2D converts the codec's MCU-ordered YCbCr (still in PSRAM)
   to RGB565 and writes it straight into lcd_fb, centred on the panel. Replaces
   both software stages for any frame that fits the panel without scaling.
   Measured before this at 640x480: jpeg_utils convert 122 ms + nearest-neighbour
   scale/AWB 133 ms per frame, because both loops walk non-cacheable external
   PSRAM a pixel at a time at -O0. No white balance here: the camera now runs
   its own auto-WB (UVC SET_CUR at stream start), which is what the software
   white-patch was compensating for.
   Pattern follows ST's JPEG+DMA2D examples: foreground layer in
   DMA2D_INPUT_YCBCR with the JPEG's chroma subsampling, and InputOffset = the
   per-line padding up to the MCU width. Returns <0 to fall back to software. */
/* Size of the last frame painted, so a smaller frame clears the old border. */
static uint32_t lcd_last_w = 0U, lcd_last_h = 0U;

/* MCU layout of the codec's YCbCr output: rows per MCU and bytes per MCU.
   Returns the DMA2D chroma-subsampling code, or -1 if DMA2D cannot take it. */
static int ycbcr_layout(const JPEG_ConfTypeDef *info, uint32_t *mcu_h,
                        uint32_t *mcu_bytes)
{
  if (info->ChromaSubsampling == JPEG_420_SUBSAMPLING)
  {
    *mcu_h     = 16U;
    *mcu_bytes = 6U * 64U;   /* 4 Y + Cb + Cr blocks */
    return (int)DMA2D_CSS_420;
  }
  if (info->ChromaSubsampling == JPEG_422_SUBSAMPLING)
  {
    *mcu_h     = 8U;
    *mcu_bytes = 4U * 64U;   /* 2 Y + Cb + Cr blocks */
    return (int)DMA2D_CSS_422;
  }
  return -1;
}

/* Program DMA2D for M2M_PFC from the codec's YCbCr to @p out_mode. InputOffset
   is the per-line padding up to the MCU width; @p out_offset skips pixels at
   the end of each output line (LOM_PIXELS). */
static int dma2d_ycbcr_setup(const JPEG_ConfTypeDef *info, uint32_t out_mode,
                             uint32_t out_rb_swap, uint32_t out_offset)
{
  uint32_t mcu_h, mcu_bytes, in_off;
  int css = ycbcr_layout(info, &mcu_h, &mcu_bytes);

  if (css < 0)
  {
    return -1;
  }

  in_off = info->ImageWidth % 16U;
  if (in_off != 0U)
  {
    in_off = 16U - in_off;
  }

  hlcd_dma2d.Instance            = DMA2D;
  hlcd_dma2d.Init.Mode           = DMA2D_M2M_PFC;
  hlcd_dma2d.Init.ColorMode      = out_mode;
  hlcd_dma2d.Init.OutputOffset   = out_offset;
  hlcd_dma2d.Init.AlphaInverted  = DMA2D_REGULAR_ALPHA;
  hlcd_dma2d.Init.RedBlueSwap    = out_rb_swap;
  hlcd_dma2d.Init.BytesSwap      = DMA2D_BYTES_REGULAR;
  hlcd_dma2d.Init.LineOffsetMode = DMA2D_LOM_PIXELS;

  hlcd_dma2d.LayerCfg[1].InputOffset       = in_off;
  hlcd_dma2d.LayerCfg[1].InputColorMode    = DMA2D_INPUT_YCBCR;
  hlcd_dma2d.LayerCfg[1].AlphaMode         = DMA2D_REPLACE_ALPHA;
  hlcd_dma2d.LayerCfg[1].InputAlpha        = 0xFFU;
  hlcd_dma2d.LayerCfg[1].AlphaInverted     = DMA2D_REGULAR_ALPHA;
  hlcd_dma2d.LayerCfg[1].RedBlueSwap       = DMA2D_RB_REGULAR;
  hlcd_dma2d.LayerCfg[1].ChromaSubSampling = (uint32_t)css;

  if (HAL_DMA2D_Init(&hlcd_dma2d) != HAL_OK)
  {
    return -2;
  }
  if (HAL_DMA2D_ConfigLayer(&hlcd_dma2d, 1U) != HAL_OK)
  {
    return -3;
  }
  return 0;
}

static int lcd_present_dma2d(const JPEG_ConfTypeDef *info)
{
  uint32_t x0, y0, dst;
  int rc;

  /* A smaller frame than last time leaves stale pixels in the border. */
  if ((info->ImageWidth != lcd_last_w) || (info->ImageHeight != lcd_last_h))
  {
    memset(lcd_fb, 0, FB_BYTES);
    lcd_last_w = info->ImageWidth;
    lcd_last_h = info->ImageHeight;
  }

  x0  = (FB_W - info->ImageWidth)  / 2U;
  y0  = (FB_H - info->ImageHeight) / 2U;
  dst = (uint32_t)lcd_fb + (((y0 * FB_W) + x0) * 2U);

  rc = dma2d_ycbcr_setup(info, DMA2D_OUTPUT_RGB565, DMA2D_RB_REGULAR,
                         FB_W - info->ImageWidth);  /* skip to next row */
  if (rc != 0)
  {
    return rc;
  }
  if (HAL_DMA2D_Start(&hlcd_dma2d, (uint32_t)PSRAM_YCBCR, dst,
                      info->ImageWidth, info->ImageHeight) != HAL_OK)
  {
    return -4;
  }
  if (HAL_DMA2D_PollForTransfer(&hlcd_dma2d, 100U) != HAL_OK)
  {
    return -5;
  }
  return 0;
}

/* Bilinear source taps for every panel column at the current source width:
   left/right column and a 4-bit fraction. Rebuilt when the width changes. */
static uint16_t scale_x0[FB_W];
static uint16_t scale_x1[FB_W];
static uint8_t  scale_fx[FB_W];
static uint32_t scale_lut_w  = 0U;   /* source width the LUT was built for */
static uint32_t scale_lut_dw = 0U;   /* destination width it was built for  */

static void scale_lut_build(uint32_t src_w, uint32_t dst_w)
{
  uint32_t x;

  for (x = 0U; x < dst_w; x++)
  {
    /* Centre-aligned: src = (x + 0.5) * src_w / dst_w - 0.5, in 1/16 pixel. */
    uint32_t pos = (((2U * x) + 1U) * src_w * 8U) / dst_w;
    uint32_t i;

    pos = (pos >= 8U) ? (pos - 8U) : 0U;
    i   = pos >> 4;
    if (i >= src_w)
    {
      i = src_w - 1U;
    }
    scale_x0[x] = (uint16_t)i;
    scale_x1[x] = (uint16_t)(((i + 1U) < src_w) ? (i + 1U) : i);
    scale_fx[x] = (uint8_t)(pos & 15U);
  }
  scale_lut_w  = src_w;
  scale_lut_dw = dst_w;
}

/* @p n panel pixels from two RGB565 source rows (a above, b below, weight fy/16
   on b). The optimize attributes on the scalers date from Phase 2's -O0 build;
   this project builds at -O2 anyway, they only pin it. */
__attribute__((optimize("O2")))
static void scale_row(uint16_t *d, const uint16_t *a, const uint16_t *b,
                      uint32_t fy, uint32_t n)
{
  uint32_t x;
  uint32_t wy0 = 16U - fy;

  for (x = 0U; x < n; x++)
  {
    uint32_t fx  = scale_fx[x];
    uint32_t wx0 = 16U - fx;
    uint32_t w00 = wx0 * wy0, w01 = fx * wy0, w10 = wx0 * fy, w11 = fx * fy;
    uint32_t p00 = a[scale_x0[x]], p01 = a[scale_x1[x]];
    uint32_t p10 = b[scale_x0[x]], p11 = b[scale_x1[x]];
    uint32_t r, g, bl;

    r  = ((((p00 >> 11) & 0x1FU) * w00) + (((p01 >> 11) & 0x1FU) * w01) +
          (((p10 >> 11) & 0x1FU) * w10) + (((p11 >> 11) & 0x1FU) * w11) + 128U) >> 8;
    g  = ((((p00 >>  5) & 0x3FU) * w00) + (((p01 >>  5) & 0x3FU) * w01) +
          (((p10 >>  5) & 0x3FU) * w10) + (((p11 >>  5) & 0x3FU) * w11) + 128U) >> 8;
    bl = (((p00 & 0x1FU) * w00) + ((p01 & 0x1FU) * w01) +
          ((p10 & 0x1FU) * w10) + ((p11 & 0x1FU) * w11) + 128U) >> 8;

    d[x] = (uint16_t)((r << 11) | (g << 5) | bl);
  }
}

/* Average of two RGB565 pixels without unpacking the channels: a & b keeps the
   common bits, (a ^ b) >> 1 adds half of the differing ones. 0xF7DE clears the
   low bit of each field (B bit 0, G bit 5, R bit 11) so the shift cannot carry
   one channel into the next. Rounds down; ~5 instructions instead of ~25. */
#define AVG565(a, b)  ((((a) & (b)) + ((((a) ^ (b)) & 0xF7DEU) >> 1)) & 0xFFFFU)

/* 2x2 box average: the two nearest source columns of the two nearest rows, as
   the average of two pairwise averages. For a 1.6x downscale this anti-aliases
   as well as the bilinear taps. Benchmarked at boot on the 600 MHz M55
   (720p -> 800x450, no USB load): bilinear 54 ms, box with per-channel
   unpacking 30 ms, this unpack-free box 22 ms, nearest 7 ms. Dropping the
   unpacking saved only a quarter, so most of the cost is the memory reads
   (4 source pixels + 2 LUT entries per output pixel, versus 1 + 1 for
   nearest). Used by the preview. */
__attribute__((optimize("O2")))
static void scale_row_box(uint16_t *d, const uint16_t *a, const uint16_t *b,
                          uint32_t n)
{
  uint32_t x;

  for (x = 0U; x < n; x++)
  {
    uint32_t i0  = scale_x0[x], i1 = scale_x1[x];
    uint32_t top = AVG565((uint32_t)a[i0], (uint32_t)a[i1]);
    uint32_t bot = AVG565((uint32_t)b[i0], (uint32_t)b[i1]);

    d[x] = (uint16_t)AVG565(top, bot);
  }
}

/* Same 2x2 box for the exact 8:5 case (1280 -> 800, i.e. 720p on the panel):
   every 8 source columns give 5 panel columns with fixed taps (0,1)(1,2)(3,4)
   (5,6)(6,7) - the same taps scale_lut_build() produces for this ratio. No LUT
   reads, and the 8 pixels of each row are read once per block instead of 4
   pixels + 2 LUT entries per output pixel. @p n must be a multiple of 5. */
__attribute__((optimize("O2")))
static void scale_row_box85(uint16_t *d, const uint16_t *a, const uint16_t *b,
                            uint32_t n)
{
  uint32_t k;

  for (k = 0U; k < (n / 5U); k++)
  {
    uint32_t a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
    uint32_t a4 = a[4], a5 = a[5], a6 = a[6], a7 = a[7];
    uint32_t b0 = b[0], b1 = b[1], b2 = b[2], b3 = b[3];
    uint32_t b4 = b[4], b5 = b[5], b6 = b[6], b7 = b[7];

    d[0] = (uint16_t)AVG565(AVG565(a0, a1), AVG565(b0, b1));
    d[1] = (uint16_t)AVG565(AVG565(a1, a2), AVG565(b1, b2));
    d[2] = (uint16_t)AVG565(AVG565(a3, a4), AVG565(b3, b4));
    d[3] = (uint16_t)AVG565(AVG565(a5, a6), AVG565(b5, b6));
    d[4] = (uint16_t)AVG565(AVG565(a6, a7), AVG565(b6, b7));

    a += 8U;
    b += 8U;
    d += 5U;
  }
}

/* Nearest neighbour: one source pixel per panel pixel (benchmark reference). */
__attribute__((optimize("O2")))
static void scale_row_nearest(uint16_t *d, const uint16_t *a, uint32_t n)
{
  uint32_t x;

  for (x = 0U; x < n; x++)
  {
    d[x] = a[scale_x0[x]];
  }
}

uint32_t AOI_Lcd_ScaleBench(uint32_t mode)
{
  /* Pure compute cost of one 720p preview frame (1280 -> 800 wide, 450 rows)
     on synthetic data, before USB or the panel run: separates "the scaler is
     slow" from "the preview thread is not getting the CPU". Writes lcd_fb, so
     call it before AOI_Lcd_Init() paints the panel. */
  uint32_t i, y, c0, c;

  if (lcd_fb == NULL)
  {
    return 0U;   /* main.c has not handed the background layer over yet */
  }

  for (i = 0U; i < (1280U * BAND_LINES); i++)
  {
    BAND_BUF[i] = (uint16_t)((i * 2654435761U) >> 16);
  }
  scale_lut_build(1280U, FB_W);

  DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
  DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;

  c0 = DWT->CYCCNT;
  for (y = 0U; y < 450U; y++)
  {
    const uint16_t *a = BAND_BUF + ((y % (BAND_LINES - 1U)) * 1280U);
    const uint16_t *b = a + 1280U;

    if (mode == 0U)
    {
      scale_row(lcd_fb + ((15U + y) * FB_W), a, b, y & 15U, FB_W);
    }
    else if (mode == 1U)
    {
      scale_row_box85(lcd_fb + ((15U + y) * FB_W), a, b, FB_W);  /* what 720p uses */
    }
    else
    {
      scale_row_nearest(lcd_fb + ((15U + y) * FB_W), a, FB_W);
    }
  }
  c = DWT->CYCCNT - c0;

  return (uint32_t)(((uint64_t)c * 1000000ULL) / (uint64_t)SystemCoreClock);
}

/* Path for frames larger than the panel (the 1280x720 preview): fit the whole
   frame inside 800x480 keeping its aspect ratio - 800x450 with 15 black rows
   above and below for 16:9. DMA2D converts BAND_LINES source rows at a time
   into BAND_BUF (fast internal RAM, not PSRAM), and the CPU box-scales the
   rows it needs from there. Returns -13 on a partial decode. */
static int lcd_present_scaled(const JPEG_ConfTypeDef *info, uint32_t ycbcr_len)
{
  uint32_t w = info->ImageWidth, h = info->ImageHeight;
  uint32_t mcu_h, mcu_bytes, h_aligned, bytes_per_mcu_row;
  uint32_t band_first = 0U, band_lines = 0U, y, c0;
  uint32_t t_conv = 0U, t_scale = 0U;
  int rc;

  if (ycbcr_layout(info, &mcu_h, &mcu_bytes) < 0)
  {
    return -11;
  }
  if (w > BAND_MAX_W)
  {
    return -12;
  }

  bytes_per_mcu_row = ((w + 15U) / 16U) * mcu_bytes;
  h_aligned         = ((h + mcu_h - 1U) / mcu_h) * mcu_h;

  /* A truncated frame only decoded its top rows - do not paint garbage. */
  if (ycbcr_len < ((h_aligned / mcu_h) * bytes_per_mcu_row))
  {
    return -13;
  }

  rc = dma2d_ycbcr_setup(info, DMA2D_OUTPUT_RGB565, DMA2D_RB_REGULAR, 0U);
  if (rc != 0)
  {
    return rc - 20;
  }

  /* Keep the source aspect ratio (operator's choice): fit inside the panel,
     centred, black bars on the short side. 1280x720 -> 800x450 with 15 black
     rows above and below, the same framing as the camera on a 16:9 laptop. */
  uint32_t dst_w = FB_W;
  uint32_t dst_h = ((FB_W * h) + (w / 2U)) / w;
  uint32_t x0, y0;

  if (dst_h > FB_H)
  {
    dst_h = FB_H;
    dst_w = ((FB_H * w) + (h / 2U)) / h;
  }
  x0 = (FB_W - dst_w) / 2U;
  y0 = (FB_H - dst_h) / 2U;

  if ((w != lcd_last_w) || (h != lcd_last_h))
  {
    memset(lcd_fb, 0, FB_BYTES);   /* paint the bars once per geometry */
  }

  if ((scale_lut_w != w) || (scale_lut_dw != dst_w))
  {
    scale_lut_build(w, dst_w);
  }

  for (y = 0U; y < dst_h; y++)
  {
    uint32_t pos = (((2U * y) + 1U) * h * 8U) / dst_h;
    uint32_t sy, sy1, fy;

    pos = (pos >= 8U) ? (pos - 8U) : 0U;
    sy  = pos >> 4;
    if (sy >= h)
    {
      sy = h - 1U;
    }
    sy1 = ((sy + 1U) < h) ? (sy + 1U) : sy;
    fy  = pos & 15U;

    /* Both taps must sit in the converted band; start a new band (aligned to a
       whole MCU row) when they do not. */
    if ((band_lines == 0U) || (sy < band_first) ||
        (sy1 >= (band_first + band_lines)))
    {
      band_first = (sy / mcu_h) * mcu_h;
      band_lines = h_aligned - band_first;
      if (band_lines > BAND_LINES)
      {
        band_lines = BAND_LINES;
      }

      c0 = DWT->CYCCNT;
      if (HAL_DMA2D_Start(&hlcd_dma2d,
                          (uint32_t)PSRAM_YCBCR + ((band_first / mcu_h) * bytes_per_mcu_row),
                          (uint32_t)BAND_BUF, w, band_lines) != HAL_OK)
      {
        return -14;
      }
      if (HAL_DMA2D_PollForTransfer(&hlcd_dma2d, 100U) != HAL_OK)
      {
        return -15;
      }
      /* DMA2D wrote behind the CPU cache's back. */
      SCB_InvalidateDCache_by_Addr((uint32_t *)BAND_BUF, (int32_t)(w * band_lines * 2U));
      t_conv += DWT->CYCCNT - c0;
    }

    c0 = DWT->CYCCNT;
    (void)fy;   /* the box filters need no fraction */
    if (((w * 5U) == (dst_w * 8U)) && ((dst_w % 5U) == 0U))
    {
      /* 720p on the panel: fixed 8:5 taps, no LUT. */
      scale_row_box85(lcd_fb + ((y0 + y) * FB_W) + x0,
                      BAND_BUF + ((sy  - band_first) * w),
                      BAND_BUF + ((sy1 - band_first) * w), dst_w);
    }
    else
    {
      scale_row_box(lcd_fb + ((y0 + y) * FB_W) + x0,
                    BAND_BUF + ((sy  - band_first) * w),
                    BAND_BUF + ((sy1 - band_first) * w), dst_w);
    }
    t_scale += DWT->CYCCNT - c0;
  }

  SCB_CleanDCache_by_Addr((uint32_t *)lcd_fb, (int32_t)FB_BYTES);

  lcd_stage_record(&aoi_lcd_t_convert_us, &aoi_lcd_t_convert_max_us, 0U, t_conv);
  lcd_stage_record(&aoi_lcd_t_scale_us, &aoi_lcd_t_scale_max_us, 0U, t_scale);
  lcd_last_w = w;
  lcd_last_h = h;
  return 0;
}

/* jpeg_utils YCbCr(PSRAM) -> RGB565(PSRAM) -> nearest-neighbour downscale into
   the LTDC framebuffer. ycbcr_len may be a partial frame (top rows valid, rest
   stale) when called on a timed-out decode. */
static int lcd_present(uint32_t ycbcr_len)
{
  JPEG_ConfTypeDef info;
  JPEG_YCbCrToRGB_Convert_Function convert;
  uint32_t nb_mcu = 0U, converted = 0U, dx, dy, sw, sh;
  uint32_t c_conv0, c_conv1;
  uint32_t valid_dst_rows = FB_H;
  const uint16_t *rgb = PSRAM_RGB;

  if (HAL_JPEG_GetInfo(&hjpeg_lcd, &info) != HAL_OK) { return -7; }
  if (info.ImageWidth == 0U || info.ImageHeight == 0U ||
      info.ImageWidth > SRC_W || info.ImageHeight > SRC_H)
  {
    return -(int)(300U + (info.ImageWidth >> 4));
  }
  if (JPEG_GetDecodeColorConvertFunc(&info, &convert, &nb_mcu) != HAL_OK) { return -8; }

  if ((info.ImageWidth > FB_W) || (info.ImageHeight > FB_H))
  {
    int sc_rc = lcd_present_scaled(&info, ycbcr_len);

    if (sc_rc == 0)
    {
      aoi_lcd_dbg_dma2d_frames++;
      return 0;
    }
    aoi_lcd_dbg_dma2d_fail = (uint32_t)(-sc_rc);
    if (sc_rc == -13)
    {
      return -9;   /* truncated frame: keep the previous picture */
    }
    /* anything else: fall through to the software path */
  }

  if ((info.ImageWidth <= FB_W) && (info.ImageHeight <= FB_H))
  {
    uint32_t c_d2d0 = DWT->CYCCNT;
    int d2d_rc = lcd_present_dma2d(&info);

    if (d2d_rc == 0)
    {
      lcd_stage_record(&aoi_lcd_t_convert_us, &aoi_lcd_t_convert_max_us,
                       c_d2d0, DWT->CYCCNT);
      aoi_lcd_t_scale_us = 0U;
      aoi_lcd_dbg_dma2d_frames++;
      return 0;
    }
    aoi_lcd_dbg_dma2d_fail = (uint32_t)(-d2d_rc);
    /* fall through to the software path */
  }

  /* The fallback converts the whole frame into psram_rgb, which is only sized
     for the preview resolution (see its declaration). Above that, keep the
     previous picture rather than overrun the buffer. */
  if (((uint32_t)info.ImageWidth * info.ImageHeight * 2U) > sizeof(psram_rgb))
  {
    return -18;
  }

  aoi_lcd_dbg_sw_frames++;
  /* The codec's HPDMA wrote the YCbCr; the CPU is about to read it. */
  SCB_InvalidateDCache_by_Addr((uint32_t *)PSRAM_YCBCR, (int32_t)ycbcr_len);
  c_conv0 = DWT->CYCCNT;
  (void)convert(PSRAM_YCBCR, (uint8_t *)PSRAM_RGB, 0U, ycbcr_len, &converted);
  c_conv1 = DWT->CYCCNT;
  lcd_stage_record(&aoi_lcd_t_convert_us, &aoi_lcd_t_convert_max_us, c_conv0, c_conv1);

  sw = info.ImageWidth;
  sh = info.ImageHeight;

  /* How many source rows the codec actually produced. On a frame the camera
     truncated (partial), only repaint the valid top rows and leave the rest of
     the panel showing the previous frame - much calmer than flashing grey. */
  {
    uint32_t src_rows = sh;
    if (converted != 0U)
    {
      uint32_t px = converted / 2U;              /* RGB565 bytes -> pixels */
      src_rows = px / sw;
    }
    else if (ycbcr_len != 0U)
    {
      src_rows = (ycbcr_len * 2U) / (sw * 3U);   /* 4:2:0: 1.5 B/px */
    }
    if (src_rows > sh) { src_rows = sh; }
    valid_dst_rows = (src_rows >= sh) ? FB_H : ((src_rows * FB_H) / sh);
    if (valid_dst_rows > FB_H) { valid_dst_rows = FB_H; }
  }

  /* White-patch auto white balance. A bond-pad field is genuinely coloured
     (teal passivation, dark substrate) so gray-world is wrong here; instead
     anchor on the brightest region - the pad metal, which should read white -
     and scale each channel so its near-peak lands at full scale. Peaks and the
     resulting gains are measured on this frame and applied to the next (one
     frame of lag, single pass). Q8 fixed point, gains clamped +-50%, slewed. */
  {
    static uint32_t wb_gain_r = 256U;   /* Q8: 256 == x1.0 */
    static uint32_t wb_gain_g = 256U;
    static uint32_t wb_gain_b = 256U;
    /* per-channel histograms, 5-bit bins (G downshifted to match) */
    uint32_t hist_r[32] = {0}, hist_g[32] = {0}, hist_b[32] = {0};
    uint32_t total = 0U;

    for (dy = 0U; dy < valid_dst_rows; dy++)
    {
      const uint16_t *srow = rgb + ((dy * sh) / FB_H) * sw;
      uint16_t *drow = lcd_fb + dy * FB_W;
      for (dx = 0U; dx < FB_W; dx++)
      {
        uint16_t p = srow[(dx * sw) / FB_W];
        uint32_t r = (uint32_t)((p >> 11) & 0x1FU);
        uint32_t g = (uint32_t)((p >>  5) & 0x3FU);
        uint32_t b = (uint32_t)( p        & 0x1FU);

        hist_r[r]++;
        hist_g[g >> 1]++;
        hist_b[b]++;
        total++;

        r = (r * wb_gain_r) >> 8;
        g = (g * wb_gain_g) >> 8;
        b = (b * wb_gain_b) >> 8;
        if (r > 0x1FU) { r = 0x1FU; }
        if (g > 0x3FU) { g = 0x3FU; }
        if (b > 0x1FU) { b = 0x1FU; }

        drow[dx] = (uint16_t)((r << 11) | (g << 5) | b);
      }
    }

    if (total > 8192U)
    {
      /* 98th-percentile level per channel = "white" reference */
      uint32_t cut = total / 50U;
      uint32_t pr = 31U, pg = 31U, pb = 31U, acc;
      uint32_t gr, gg, gb;
      int i;
      acc = 0; for (i = 31; i > 0; i--) { acc += hist_r[i]; if (acc >= cut) { pr = (uint32_t)i; break; } }
      acc = 0; for (i = 31; i > 0; i--) { acc += hist_g[i]; if (acc >= cut) { pg = (uint32_t)i; break; } }
      acc = 0; for (i = 31; i > 0; i--) { acc += hist_b[i]; if (acc >= cut) { pb = (uint32_t)i; break; } }

      if ((pr >= 6U) && (pg >= 6U) && (pb >= 6U))
      {
        /* A real highlight exists: white-patch - scale each channel so its
           near-peak lands at full scale. */
        gr = (31U * 256U) / pr;
        gg = (31U * 256U) / pg;
        gb = (31U * 256U) / pb;
      }
      else
      {
        /* No highlight (e.g. a flat, evenly lit field like the HY-6110's
           orange-cast view): fall back to gray-world - make the channel means
           equal, anchored on green. This is what pulls the strong orange cast
           out. All three histograms are on the same 5-bit scale (G was packed
           with >>1), so the means are directly comparable. */
        uint32_t sr = 0U, sg = 0U, sb = 0U;
        for (i = 1; i < 32; i++) { sr += hist_r[i] * (uint32_t)i; }
        for (i = 1; i < 32; i++) { sg += hist_g[i] * (uint32_t)i; }
        for (i = 1; i < 32; i++) { sb += hist_b[i] * (uint32_t)i; }
        if (sr == 0U) { sr = 1U; }
        if (sg == 0U) { sg = 1U; }
        if (sb == 0U) { sb = 1U; }
        gr = (sg * 256U) / sr;
        gg = 256U;
        gb = (sg * 256U) / sb;
      }

      /* Clamp x0.25 .. x4.0 (Q8) - wide enough to neutralise a heavy cast. */
      if (gr <  64U) { gr =  64U; } else if (gr > 1024U) { gr = 1024U; }
      if (gg <  64U) { gg =  64U; } else if (gg > 1024U) { gg = 1024U; }
      if (gb <  64U) { gb =  64U; } else if (gb > 1024U) { gb = 1024U; }
      wb_gain_r = (uint32_t)((int32_t)wb_gain_r + (((int32_t)gr - (int32_t)wb_gain_r) >> 3));
      wb_gain_g = (uint32_t)((int32_t)wb_gain_g + (((int32_t)gg - (int32_t)wb_gain_g) >> 3));
      wb_gain_b = (uint32_t)((int32_t)wb_gain_b + (((int32_t)gb - (int32_t)wb_gain_b) >> 3));
    }
  }

  lcd_stage_record(&aoi_lcd_t_scale_us, &aoi_lcd_t_scale_max_us, c_conv1, DWT->CYCCNT);

  SCB_CleanDCache_by_Addr((uint32_t *)lcd_fb, (int32_t)FB_BYTES);
  return 0;
}

/* Deadlines for one hardware decode. A healthy 720p preview frame decodes in
   ~7 ms and a 1080p still in ~40 ms, so neither deadline is ever reached by a
   good frame - it only bounds the frames the camera truncates (EOI written
   early, the codec starves and never raises end-of-conversion). The preview
   used to share the 300 ms still deadline: each truncated frame then froze
   the panel for 300 ms + the codec recovery (LCDT show max ~600 ms, logged
   once or twice a second), which is the stutter seen on screen - and the
   camera truncates more often when the scene moves and the frames grow. A
   dropped preview frame costs nothing; a dropped still costs a capture, so it
   keeps the long one. */
#define LCD_DECODE_PREVIEW_MS   60U
#define LCD_DECODE_STILL_MS     300U

/* Run the HW codec over one JPEG into PSRAM_YCBCR. Caller holds lcd_mutex.
   Returns 0 when complete (jout_written bytes of YCbCr), -9 on a timed-out
   (truncated) frame with jout_written holding what did decode. */
static int lcd_decode(const uint8_t *jpeg, uint32_t len, uint32_t timeout_ms)
{
  HAL_StatusTypeDef st;
  uint32_t c_dec0;

  /* image_buffer was filled by CPU memcpy - flush it so the JPEG codec's
     input reads (and anything else) see current data. */
  SCB_CleanDCache_by_Addr((uint32_t *)(uintptr_t)jpeg, (int32_t)((len + 31U) & ~31U));

  jin_base     = jpeg;
  jin_len      = len;
  jin_pos      = 0U;
  jout_base    = PSRAM_YCBCR;
  jout_cap     = PSRAM_YCBCR_CAP;
  jout_written = 0U;
  jdec_done    = 0;
  jdec_error   = 0;

  /* Feed the frame in DMA blocks of at most JPG_IN_BLOCK bytes. An HPDMA
     transfer length is 16 bits (DMA_CBR1_BNDT): HAL_DMA_Start_IT keeps only
     len & 0xFFFF, yet the HAL's input-complete callback then reports the FULL
     length as consumed. An 80 KB 720p frame therefore had ~14 KB sent before its
     input was declared finished, and the codec waited out the 300 ms timeout
     (~60 % of 720p decodes). Frames up to 64 KB are still one block - the case
     that always worked; larger ones continue from HAL_JPEG_GetDataCallback with
     further full-size blocks. (4 KB chunks once raced the codec at end-of-stream;
     a few 64 KB blocks end exactly like the single-block case.) */
  jin_len = (len + 3U) & ~3U;

  /* Drop any token left behind by a decode abandoned on timeout. */
  while (tx_semaphore_get(&jdec_sem, TX_NO_WAIT) == TX_SUCCESS)
  {
  }

  c_dec0 = DWT->CYCCNT;
  st = HAL_JPEG_Decode_DMA(&hjpeg_lcd, (uint8_t *)(uintptr_t)jpeg,
                           (jin_len > JPG_IN_BLOCK) ? JPG_IN_BLOCK : jin_len,
                           PSRAM_YCBCR, JPG_OUT_CHUNK);
  if (st != HAL_OK)
  {
    int rc = -(int)(200 + (uint32_t)st * 16U + (hjpeg_lcd.ErrorCode & 0x0FU));

    /* Unlike the timeout/error paths below, HAL_JPEG_Decode_DMA() can fail
       here (typically HAL_BUSY) while hjpeg_lcd.State is left stuck at
       something other than READY - e.g. a prior transfer's completion
       interrupt never landed. Without recovering here, every subsequent
       call hits this same branch forever and the preview freezes for good
       (aoi_lcd_dbg_decodes/timeouts stop advancing, unlike a genuine
       per-frame timeout or decode error). */
    jpeg_force_ready();
    return rc;
  }

  aoi_lcd_dbg_decodes++;
  {
    uint32_t deadline = HAL_GetTick() + timeout_ms;
    while (!jdec_done)
    {
      /* Sleep until the decode-complete/error IRQ, bounded by the deadline. */
      (void)tx_semaphore_get(&jdec_sem,
                             ((timeout_ms * TX_TIMER_TICKS_PER_SECOND) + 999U) / 1000U);
      if (!jdec_done && ((int32_t)(HAL_GetTick() - deadline) >= 0))
      {
        uint32_t partial = jout_written;

        aoi_lcd_dbg_jpeg_cr = hjpeg_lcd.Instance->CR;
        aoi_lcd_dbg_jpeg_sr = hjpeg_lcd.Instance->SR;
        aoi_lcd_dbg_jin_pos = jin_pos;
        aoi_lcd_dbg_jout    = partial;
        aoi_lcd_dbg_jin_len = jin_len;
        aoi_lcd_dbg_timeouts++;
        if (jin_len > JPG_IN_BLOCK)
        {
          aoi_lcd_dbg_to_big++;
        }
        else
        {
          aoi_lcd_dbg_to_small++;
        }

        jpeg_force_ready();

        /* The camera truncated this frame's scan data; jout_written still
           tells the caller how much (the top rows) did decode. */
        return -9;
      }
    }
  }
  lcd_stage_record(&aoi_lcd_t_decode_us, &aoi_lcd_t_decode_max_us, c_dec0, DWT->CYCCNT);
  if (jdec_error)
  {
    jpeg_force_ready();
    return -(int)(230 + (hjpeg_lcd.ErrorCode & 0x0FU));
  }

  return 0;
}

int AOI_Lcd_ShowJpeg(const uint8_t *jpeg, uint32_t len)
{
  int rc;

  if (!lcd_ready || jpeg == NULL || len < 4U)
  {
    return -1;
  }

  (void)tx_mutex_get(&lcd_mutex, TX_WAIT_FOREVER);

  /* A frozen inspection result owns the background layer (AOI_Lcd_SetPaused).
     Checked under the mutex, so once the AOI thread has set the flag no live
     frame can still be half-way through painting. */
  if (lcd_paused)
  {
    (void)tx_mutex_put(&lcd_mutex);
    return 2;
  }

  rc = lcd_decode(jpeg, len, LCD_DECODE_PREVIEW_MS);
  if (rc == 0)
  {
    rc = lcd_present(jout_written);
  }
  else if ((rc == -9) && (jout_written >= (64U * 1024U)))
  {
    /* Truncated frame. One that fits the panel still shows its valid top rows
       (software path); the full-screen path refuses and keeps the previous
       picture (lcd_present returns -9). */
    rc = (lcd_present(jout_written) == 0) ? 1 : -9;
  }

  (void)tx_mutex_put(&lcd_mutex);
  return rc;
}

int AOI_Lcd_JpegToRgb888(const uint8_t *jpeg, uint32_t len, uint8_t *dst,
                         uint32_t cap, uint32_t *w, uint32_t *h)
{
  JPEG_ConfTypeDef info;
  int rc;

  if (!lcd_ready || (jpeg == NULL) || (dst == NULL) || (len < 4U))
  {
    return -1;
  }

  (void)tx_mutex_get(&lcd_mutex, TX_WAIT_FOREVER);

  rc = lcd_decode(jpeg, len, LCD_DECODE_STILL_MS);
  if (rc == 0)
  {
    if (HAL_JPEG_GetInfo(&hjpeg_lcd, &info) != HAL_OK)
    {
      rc = -7;
    }
    else if ((info.ImageWidth * info.ImageHeight * 3U) > cap)
    {
      rc = -14;
    }
    /* DMA2D's RGB888 pixel is the word 0xRRGGBB stored little-endian, i.e.
       B,G,R in memory; with the output red/blue swap it lands as R,G,B. */
    else if (dma2d_ycbcr_setup(&info, DMA2D_OUTPUT_RGB888, DMA2D_RB_SWAP, 0U) != 0)
    {
      rc = -15;
    }
    else if (HAL_DMA2D_Start(&hlcd_dma2d, (uint32_t)PSRAM_YCBCR, (uint32_t)dst,
                             info.ImageWidth, info.ImageHeight) != HAL_OK)
    {
      rc = -16;
    }
    else if (HAL_DMA2D_PollForTransfer(&hlcd_dma2d, 1000U) != HAL_OK)
    {
      rc = -17;
    }
    else
    {
      /* DMA2D wrote the RGB888 frame behind the CPU cache's back, and the
         caller (the AOI thread) reads it straight away. Phase 2 got away
         without this because its PSRAM was non-cacheable; here it is not. */
      SCB_InvalidateDCache_by_Addr((uint32_t *)dst,
                                   (int32_t)(info.ImageWidth * info.ImageHeight * 3U));
      if (w != NULL)
      {
        *w = info.ImageWidth;
      }
      if (h != NULL)
      {
        *h = info.ImageHeight;
      }
    }
  }

  (void)tx_mutex_put(&lcd_mutex);
  return rc;
}

void AOI_Lcd_MemInit(void)
{
  /* Same sequence as the Phase 3 firmware's NPURam_enable(), for AXISRAM6
     only. HAL_RAMCFG is not built into this project, so clear the shutdown bit
     directly (that is all HAL_RAMCFG_EnableAXISRAM does). */
  __HAL_RCC_AXISRAM6_MEM_CLK_ENABLE();
  __HAL_RCC_RAMCFG_CLK_ENABLE();
  CLEAR_BIT(RAMCFG_SRAM6_AXI->CR, RAMCFG_CR_SRAMSD);
}

void AOI_Lcd_SetPaused(int paused)
{
  AOI_Lcd_Lock();
  lcd_paused = (paused != 0);
  if (!lcd_paused)
  {
    /* The frozen strip was drawn over the top rows, where the live view keeps
       its letterbox bar. Forget the last geometry so the next live frame
       clears the whole buffer instead of repainting the picture area only. */
    lcd_last_w = 0U;
    lcd_last_h = 0U;
  }
  AOI_Lcd_Unlock();
}
