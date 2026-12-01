 /**
 ******************************************************************************
 * @file    main.c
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
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>

#include "stm32n6570_discovery_bus.h"
#include "stm32n6570_discovery_lcd.h"
#include "stm32n6570_discovery_xspi.h"
#include "stm32n6570_discovery.h"
#include "stm32_lcd.h"
#include "app_fuseprogramming.h"
#include "stm32_lcd_ex.h"
#include "app_postprocess.h"
#include "stai.h"
#include "stai_network.h"
#include "aoi_model2_config.h"
#include "main.h"
#include <stdio.h>
#include "app_config.h"

/* Phase 4: the image no longer comes from a PC over USB CDC, nor from an
   on-board CSI sensor. The board is the USB host and reads the HY-6110 itself.
   See PHASE4_PLAN.md and docs/PHASE4_FIRMWARE.md. */
#include "app_threadx.h"      /* AOI_Thread_Entry, MX_ThreadX_Init, stack use */
#include "ux_host_video.h"    /* AOI_Camera_RequestHires / HiresFrame        */
#include "aoi_lcd.h"          /* AOI_Lcd_SetFramebuffer, the preview target  */
#include "camera_port.h"      /* AOI_CameraPort_Status (CN18 VBUS / port)     */

/* USB_HIRES_W/H still come from usb_frame_rx.h (via aoi_capture.h): the frame
   geometry did not change when the source did. The camera's native 1080p
   readout is exactly what the PC used to send, so the strip ROI and both models
   see what they saw in Phase 3. Only the header survives - usb_frame_rx.c is
   out of the build. */

/* Stage 2 (Model 2 GOOD/NG). Its weights are flashed separately to NOR
 * (Model/cls/network_cls_atonbuf.xSPI2.raw @ 0x70700000) via a network_cls regenerated
 * with aoi_model2.mpool - matches Model 1, nothing in the
 * ELF's .rodata. Set to 0 to build Stage-1-only. */
#define AOI_ENABLE_MODEL2 1

/* Gray raw-detection boxes + magenta lattice lines on the frozen strip. Debug
 * aids only; off because the ~1 % low lattice pitch makes the magenta lines
 * drift and look like misplaced pad boxes. */
#define AOI_DEBUG_OVERLAY 0

#include "aoi_capture.h"
#include "aoi_geometry.h"
#if AOI_ENABLE_MODEL2
#include "aoi_model2.h"
#include "stai_network_cls.h"
#endif

/* The RK050HR18 panel. (These used to arrive through app_camerapipeline.h, the
 * on-board sensor path; same tokens, so the two can coexist.) */
#ifndef SCREEN_WIDTH
#define SCREEN_HEIGHT (480)
#define SCREEN_WIDTH  (800)
#endif

#define LCD_FG_WIDTH  SCREEN_WIDTH
#define LCD_FG_HEIGHT SCREEN_HEIGHT
#define LCD_FG_FRAMEBUFFER_SIZE  (LCD_FG_WIDTH * LCD_FG_HEIGHT * 2)

/* Live preview: fill the screen width, keep 16:9 aspect (1920x1080), centred
 * vertically. 800 x 450 on the 800x480 panel. */
#define AOI_LIVE_DISP_W   SCREEN_WIDTH            /* 800 */
#define AOI_LIVE_DISP_H   ((SCREEN_WIDTH * 9) / 16)  /* 450 */

/* The camera preview fills the whole 800x480 background layer and letterboxes
 * the 16:9 picture itself, so the picture sits at (0,15) 800x450 inside it.
 * The guide box must be mapped into that picture rectangle, not into the
 * layer. */
#define AOI_LIVE_IMG_X0   ((SCREEN_WIDTH  - AOI_LIVE_DISP_W) / 2)   /* 0  */
#define AOI_LIVE_IMG_Y0   ((SCREEN_HEIGHT - AOI_LIVE_DISP_H) / 2)   /* 15 */

/* Operator hint shown whenever the live preview is up. */
#define AOI_HINT_LIVE     "Align die in the box, then press USER1"

#ifndef APP_GIT_SHA1_STRING
#define APP_GIT_SHA1_STRING "dev"
#endif
#ifndef APP_VERSION_STRING
#define APP_VERSION_STRING "unversioned"
#endif


typedef struct
{
  uint32_t X0;
  uint32_t Y0;
  uint32_t XSize;
  uint32_t YSize;
} Rectangle_TypeDef;

/* Background layer window. The whole panel while live (the camera preview
 * paints its own letterbox), the strip band while a result is frozen - see
 * Display_FrozenStrip / Display_ResumeLiveWindow. */
static Rectangle_TypeDef lcd_bg_area = { 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT };

/* Overlay (foreground) layer: the whole panel. */
static const Rectangle_TypeDef lcd_fg_area = { 0, 0, LCD_FG_WIDTH, LCD_FG_HEIGHT };

#if POSTPROCESS_TYPE == POSTPROCESS_OD_YOLO_V8_UI || POSTPROCESS_TYPE == POSTPROCESS_OD_YOLO_V8_UF
  od_yolov8_pp_static_param_t pp_params;
#else
  #error "Model 1 is a YOLOv8 detector - POSTPROCESS_TYPE must be a YOLOv8 variant"
#endif

UART_HandleTypeDef huart1;
volatile uint32_t aoi_uart_injection_active;
static void Injection_OwnUart(uint32_t active);
BSP_LCD_LayerConfig_t LayerConfig = {0};
od_pp_out_t pp_output;

/* Model 1 (network) - pad detector. Filled once by NeuralNetwork_init(). */
STAI_NETWORK_CONTEXT_DECLARE(network_context, STAI_NETWORK_CONTEXT_SIZE)
static stai_ptr  nn_in;
static uint32_t  nn_in_len;
static int      aoi_models_compatible;
static stai_ptr  nn_out[STAI_NETWORK_OUT_NUM];
static int32_t   nn_out_len[STAI_NETWORK_OUT_NUM];
static stai_size nn_out_num;
#if AOI_ENABLE_MODEL2
/* Model 2 (network_cls) - GOOD/NG classifier, Stage 2 */
STAI_NETWORK_CONTEXT_DECLARE(network_cls_context, STAI_NETWORK_CLS_CONTEXT_SIZE)
static stai_ptr nn_cls_in;   /* int8 [1,3,128,128] = 49152 B */
static stai_ptr nn_cls_out;  /* int8 [1,2] logits */
#endif
/* Lcd Background Buffer: the camera preview draws here (AOI_Lcd_SetFramebuffer),
 * and the frozen strip replaces it while a result is shown. */
__attribute__ ((section (".psram_bss")))
__attribute__ ((aligned (32)))
static uint8_t lcd_bg_buffer[800 * 480 * 2];
/* Lcd Foreground Buffer: overlay text, guide box, pad boxes. One buffer - the
 * ST demo double-buffered it for its per-frame redraw; the AOI overlay changes
 * a few times per inspection, and the second copy was 768 KB of PSRAM. */
__attribute__ ((section (".psram_bss")))
__attribute__ ((aligned (32)))
static uint8_t lcd_fg_buffer[LCD_FG_FRAMEBUFFER_SIZE];

/* The cropped 1732x256 grayscale strip; each Model 1 tile is cut from it
 * straight into nn_in. */
__attribute__ ((section (".psram_bss")))
static uint8_t aoi_strip_gray[AOI_STRIP_W * AOI_STRIP_H];

static void SystemClock_Config(void);
static void CONSOLE_Config(void);
static void NPURam_enable(void);
static void NPUCache_config(void);
static void LCD_init(void);
static void Security_Config(void);
static void set_clk_sleep_mode(void);
static void IAC_Config(void);
static void Hardware_init(void);
static void NeuralNetwork_init(void);
static void Display_FrozenStrip(const uint8_t *hires_rgb);
static void Draw_StripRect(float x1, float y1, float x2, float y2, uint32_t color);
#if AOI_DEBUG_OVERLAY
static void Draw_StripVLine(float xs, uint32_t color);
#endif
static void Display_ResumeLiveWindow(void);


/**
  * @brief  Main program
  * @param  None
  * @retval None
  */
int main(void)
{
  /* Unbuffered stdout: every printf() is formatted on the caller's stack and
   * written in one _write() call (serialised there), and newlib never tries
   * to malloc a stream buffer out of the 512-byte heap. */
  setvbuf(stdout, NULL, _IONBF, 0);

  Hardware_init();

  /* Hand the camera preview the LTDC background layer before any camera thread
   * can run. tx_application_define() creates the USB host and LCD preview
   * threads, and the preview thread calls AOI_Lcd_Init() as soon as its first
   * frame lands - which can be before this thread reaches LCD_init(). Passing
   * the buffer here is safe either way: lcd_bg_buffer is a static array, so
   * its address is valid long before the layer is programmed. */
  AOI_Lcd_SetFramebuffer(lcd_bg_buffer);

  /* Never returns. tx_application_define() (Camera/app_azure_rtos.c) creates
   * the AOI thread below, the USBX host threads and the preview thread. */
  MX_ThreadX_Init();

  while (1)
  {
  }
}

/* ======================================================================== */
/*  Overlay layer helpers                                                   */
/* ======================================================================== */

/* All drawing on the overlay runs under the LCD lock: the BSP draw calls
 * program the same DMA2D the preview thread converts frames with. */
static void Overlay_Begin(void)
{
  AOI_Lcd_Lock();
  UTIL_LCD_FillRect(lcd_fg_area.X0, lcd_fg_area.Y0, lcd_fg_area.XSize, lcd_fg_area.YSize, 0x00000000);
}

static void Overlay_End(void)
{
  SCB_CleanDCache_by_Addr(lcd_fg_buffer, LCD_FG_FRAMEBUFFER_SIZE);
  HAL_LTDC_ReloadLayer(&hlcd_ltdc, LTDC_RELOAD_VERTICAL_BLANKING, LTDC_LAYER_2);
  AOI_Lcd_Unlock();
}

/* One centred text line on a half-transparent band, printf-style. */
static void Overlay_Line(uint32_t line, const char *fmt, ...)
{
  char buf[96];
  va_list ap;

  va_start(ap, fmt);
  (void)vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);

  UTIL_LCD_SetBackColor(0x60000000);
  UTIL_LCDEx_PrintfAt(0, LINE(line), CENTER_MODE, "%s", buf);
  UTIL_LCD_SetBackColor(0);
}

/* The live-preview overlay: one hint line + the alignment guide box. */
static void Overlay_ShowLive(const char *hint)
{
  Overlay_Begin();
  Overlay_Line(1, "%s", hint);
  AOI_Capture_DrawGuideBox(AOI_LIVE_IMG_X0, AOI_LIVE_IMG_Y0, AOI_LIVE_DISP_W, AOI_LIVE_DISP_H);
  Overlay_End();
}

/* ======================================================================== */
/*  One inspection: capture -> Model 1 -> geometry -> Model 2 -> result     */
/* ======================================================================== */

/* AOI1 wire protocol: SYNC -> ACK AOI1 <bytes> <chunk>\n.
 * Every packet: "AOI1" + seq:u32le + len:u32le + crc32:u32le + payload.
 * ACK/ERR carry seq; END is seq=chunk_count, len=0, crc=whole-image CRC.
 * See docs/UART_IMAGE_INJECTION.md and send_image.py. */
#define PC_CHUNK_BYTES       4096U
#define PC_IMAGE_BYTES       AOI_CAPTURE_RGB888_CAP
#define PC_SESSION_MS        300000U
#define PC_UART_ERRORS       (UART_FLAG_ORE | UART_FLAG_FE | UART_FLAG_NE | UART_FLAG_PE)
static uint8_t pc_chunk[PC_CHUNK_BYTES] __attribute__((aligned(32)));
_Static_assert((PC_IMAGE_BYTES % 32U) == 0U, "cache range must be aligned");

static uint32_t PC_GetU32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Reflected CRC-32/ISO-HDLC, identical to Python zlib.crc32(). */
static uint32_t PC_CrcUpdate(uint32_t crc, const uint8_t *p, uint32_t n)
{
  while (n--)
  {
    crc ^= *p++;
    for (unsigned bit = 0; bit < 8; bit++)
      crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
  }
  return crc;
}

/* Never use printf for protocol replies: logs are muted while we own UART. */
static int PC_Reply(const char *kind, uint32_t seq)
{
  char line[64];
  int n = snprintf(line, sizeof line, "%s %lu\n", kind, (unsigned long)seq);
  return HAL_UART_Transmit(&huart1, (uint8_t *)line, (uint16_t)n, 200U) == HAL_OK;
}

static int PC_Hello(void)
{
  static const uint8_t hello[] = "ACK AOI1 6220800 4096\n";
  return HAL_UART_Transmit(&huart1, hello, sizeof hello - 1U, 200U) == HAL_OK;
}

static void PC_ClearRx(void)
{
  __HAL_UART_CLEAR_FLAG(&huart1, UART_CLEAR_OREF | UART_CLEAR_FEF |
                        UART_CLEAR_NEF | UART_CLEAR_PEF);
  __HAL_UART_SEND_REQ(&huart1, UART_RXDATA_FLUSH_REQUEST);
}

static int PC_Read(uint8_t *p, uint16_t n, uint32_t timeout)
{
  HAL_StatusTypeDef rc = HAL_UART_Receive(&huart1, p, n, timeout);
  return (rc == HAL_OK) && ((huart1.Instance->ISR & PC_UART_ERRORS) == 0U);
}

/* Bounded drain to a quiet line after a damaged/truncated packet. Host waits
 * for ERR or its 5-second timeout before resending. Never flush after ACK. */
static void PC_Drain(void)
{
  uint32_t start = HAL_GetTick(), quiet = start;
  PC_ClearRx();
  while ((HAL_GetTick() - start < 1000U) && (HAL_GetTick() - quiet < 100U))
  {
    uint8_t ch;
    if (HAL_UART_Receive(&huart1, &ch, 1U, 2U) == HAL_OK)
      quiet = HAL_GetTick();
    else
      tx_thread_sleep(1U);
  }
  PC_ClearRx();
}

/* Scan bytewise; yield only while idle, never in the middle of a payload.
 * Repeated SYNC is safe when the first handshake ACK was lost. */
static int PC_WaitMagic(const char *magic, uint32_t timeout, int allow_sync)
{
  uint32_t start = HAL_GetTick();
  unsigned matched = 0U, sync = 0U;
  while (HAL_GetTick() - start < timeout)
  {
    uint8_t ch;
    if (!PC_Read(&ch, 1U, 20U))
    {
      __HAL_UART_CLEAR_FLAG(&huart1, UART_CLEAR_OREF | UART_CLEAR_FEF |
                            UART_CLEAR_NEF | UART_CLEAR_PEF);
      tx_thread_sleep(1U);
      continue;
    }
    matched = ch == (uint8_t)magic[matched] ? matched + 1U : (ch == (uint8_t)magic[0]);
    if (matched == 4U) return 1;
    if (allow_sync)
    {
      sync = ch == (uint8_t)"SYNC"[sync] ? sync + 1U : (ch == 'S');
      if (sync == 4U)
      {
        if (!PC_Hello()) return 0;
        sync = 0U;
      }
    }
  }
  return 0;
}

/** Receive one complete, validated RGB888 image in the shared PSRAM array.
 * Called only from the AOI thread. Success leaves the LCD paused for AI;
 * every error releases UART ownership, restores IRQ state and resumes LCD. */
static uint8_t *Capture_Hires(void)
{
  uint32_t expected = 0U, received = 0U, crc = 0xFFFFFFFFU;
  uint32_t failures = 0U, started;
  uint32_t irq_enabled = NVIC_GetEnableIRQ(USART1_IRQn);
  int ok = 0;

  AOI_Lcd_SetPaused(1);
  Overlay_Begin();
  Overlay_Line(1, "WAITING FOR PC IMAGE...");
  Overlay_Line(2, "Run send_image.py on PC");
  Overlay_End();

  Injection_OwnUart(1U);
  HAL_NVIC_DisableIRQ(USART1_IRQn);
  (void)HAL_UART_AbortReceive(&huart1);
  PC_ClearRx();
  started = HAL_GetTick();
  if (!PC_WaitMagic("SYNC", 60000U, 0) || !PC_Hello()) goto cleanup;

  while ((HAL_GetTick() - started < PC_SESSION_MS) && (failures < 20U))
  {
    uint8_t header[12];
    uint32_t seq, len, packet_crc, offset, need;
    if (!PC_WaitMagic("AOI1", 15000U, expected == 0U)) goto cleanup;
    if (!PC_Read(header, sizeof header, 1000U)) goto retry;
    seq = PC_GetU32(header);
    len = PC_GetU32(header + 4);
    packet_crc = PC_GetU32(header + 8);

    if ((received == PC_IMAGE_BYTES) && (seq == expected) && (len == 0U))
    {
      if (packet_crc != (crc ^ 0xFFFFFFFFU)) goto cleanup;
      SCB_CleanInvalidateDCache_by_Addr(pc_hires_frame, PC_IMAGE_BYTES);
      __DSB();
      if (!PC_Reply("DONE", expected)) goto cleanup;
      /* Re-ACK a repeated END if DONE was lost. Host uses 0.5 s for END.
       * Do not ACK a data packet here: only a validated END completes it. */
      uint32_t finish = HAL_GetTick();
      while (HAL_GetTick() - finish < 3000U)
      {
        if (!PC_WaitMagic("AOI1", 100U, 0)) continue;
        if (PC_Read(header, sizeof header, 1000U) &&
            PC_GetU32(header) == expected && PC_GetU32(header + 4) == 0U &&
            PC_GetU32(header + 8) == packet_crc)
          (void)PC_Reply("DONE", expected);
      }
      ok = 1;
      break;
    }

    /* Accept expected or the immediately previous packet. A lost ACK must
     * never append the same chunk twice. CRC is checked for duplicates too. */
    if ((seq != expected) && ((expected == 0U) || (seq != expected - 1U))) goto retry;
    offset = seq * PC_CHUNK_BYTES;
    if (offset >= PC_IMAGE_BYTES) goto retry;
    need = PC_IMAGE_BYTES - offset;
    if (need > PC_CHUNK_BYTES) need = PC_CHUNK_BYTES;
    if (len != need) goto retry;
    if (!PC_Read(pc_chunk, (uint16_t)len, 2000U)) goto retry;
    if ((PC_CrcUpdate(0xFFFFFFFFU, pc_chunk, len) ^ 0xFFFFFFFFU) != packet_crc) goto retry;
    if (seq == expected)
    {
      memcpy(pc_hires_frame + received, pc_chunk, len);
      crc = PC_CrcUpdate(crc, pc_chunk, len);
      received += len;
      expected++;
    }
    failures = 0U;
    if (!PC_Reply("ACK", seq)) goto cleanup;
    continue;
retry:
    PC_Drain();
    failures++;
    if (!PC_Reply("ERR", expected)) goto cleanup;
  }
cleanup:
  if (!ok)
  {
    (void)PC_Reply("ABORT", expected);
    PC_Drain();
  }
  (void)HAL_UART_AbortReceive(&huart1);
  PC_ClearRx();
  HAL_NVIC_ClearPendingIRQ(USART1_IRQn);
  if (irq_enabled) HAL_NVIC_EnableIRQ(USART1_IRQn);
  Injection_OwnUart(0U);
  if (ok)
  {
    Overlay_Begin();
    Overlay_Line(1, "Processing AI Pipeline...");
    Overlay_End();
    return pc_hires_frame;
  }
  AOI_Lcd_SetPaused(0);
  Overlay_ShowLive("PC transfer failed - press USER1 to retry");
  return NULL;
}

/**
  * @brief  Model 1 over the three tiles of the strip, merged into strip coords.
  * @param  merged     out: merged boxes (AOI_MAX_DETS)
  * @param  tile_n     out: raw detections per tile, for the log
  * @param  ms         out: extract / infer / postprocess time, ms, all tiles
  * @retval number of merged boxes
  */
static int Inspect_RunModel1(aoi_box_t *merged, int tile_n[AOI_N_TILES], uint32_t ms[3])
{
  /* static, not stack: the geometry that runs right after (aoi_solve ->
   * aoi_fit_lattice) needs several KB of this thread's stack on its own. Large
   * arrays on the stack overflowed it in Phase 3 and corrupted state badly
   * enough to bus-fault the NPU on the very next stai_network_run(), confirmed
   * on real hardware (BUSIF0/1 ERR, ATON IRQ assert). */
  static aoi_box_t tile_boxes[AOI_N_TILES][AI_OD_YOLOV8_PP_MAX_BOXES_LIMIT];
  const aoi_box_t *tile_ptrs[AOI_N_TILES];
  uint32_t t_ext = 0, t_inf = 0, t_pp = 0;
  int ret;

  for (int t = 0; t < AOI_N_TILES; t++)
  {
    uint32_t a = HAL_GetTick();
    AOI_Capture_ExtractTile(aoi_strip_gray, t, nn_in);
    SCB_CleanInvalidateDCache_by_Addr(nn_in, nn_in_len);
    uint32_t b = HAL_GetTick();

    ret = stai_network_run(network_context, STAI_MODE_SYNC);
    assert(ret == 0);
    uint32_t c = HAL_GetTick();

    /* NPU writes these buffers. Invalidate BEFORE the CPU/postprocessor
       reads them, so stale cache lines cannot hide valid detections. */
    for (int i = 0; i < nn_out_num; i++)
    {
      SCB_InvalidateDCache_by_Addr(nn_out[i], nn_out_len[i]);
    }
    const float *raw = (const float *)nn_out[0];
    float peak = 0.0f;
    for (int i = 0; i < AI_OD_YOLOV8_PP_TOTAL_BOXES; ++i)
      if (raw[4 * AI_OD_YOLOV8_PP_TOTAL_BOXES + i] > peak)
        peak = raw[4 * AI_OD_YOLOV8_PP_TOTAL_BOXES + i];
    printf("M1 tile %d peak confidence %d%%\n", t, (int)(peak * 100.0f));
    ret = app_postprocess_run((void **) nn_out, nn_out_num, &pp_output, &pp_params);
    assert(ret == 0);
    t_ext += b - a; t_inf += c - b; t_pp += HAL_GetTick() - c;

    int nb = pp_output.nb_detect;
    if (nb > AI_OD_YOLOV8_PP_MAX_BOXES_LIMIT)
    {
      nb = AI_OD_YOLOV8_PP_MAX_BOXES_LIMIT;
    }
    for (int i = 0; i < nb; i++)
    {
      const od_pp_outBuffer_t *d = &pp_output.pOutBuff[i];
      /* YOLOv8 UF postprocess gives centre/size already in tile PIXELS
       * (0..AOI_TILE_W, 0..AOI_STRIP_H) - do NOT scale. */
      tile_boxes[t][i].x1 = d->x_center - d->width / 2.0f;
      tile_boxes[t][i].y1 = d->y_center - d->height / 2.0f;
      tile_boxes[t][i].x2 = d->x_center + d->width / 2.0f;
      tile_boxes[t][i].y2 = d->y_center + d->height / 2.0f;
      tile_boxes[t][i].score = d->conf;
    }
    tile_n[t] = nb;
    tile_ptrs[t] = tile_boxes[t];
  }
  ms[0] = t_ext; ms[1] = t_inf; ms[2] = t_pp;

  return aoi_merge_tiles(tile_ptrs, tile_n, AI_OD_YOLOV8_PP_IOU_THRESHOLD, merged);
}

/* Which pads of the DIE the 21 slots are: FOV 1 = 1..21, FOV 2 = 33..53.
 * aoi_solve() decides it from two independent cues (dummy pads before/after
 * the wired run, and which side of the row the printed "L"/"+" mark is on);
 * '1'/'2' on the console force it, '0' returns to automatic. Undecided ->
 * slot numbers s1..s21, clearly not die numbers, rather than a plausible wrong
 * one. */
typedef struct
{
  int         fov;        /* 0 undecided, 1, 2                     */
  int         base;       /* die number of slot 0                  */
  const char *pfx;        /* "" for die numbers, "s" for slots     */
  char        tag[32];    /* "FOV 1 pads 1-21" / "FOV ? slots ..." */
} aoi_numbering_t;

static void Inspect_Numbering(const aoi_padrow_t *row, aoi_numbering_t *num)
{
  const int forced = (int)AOI_Camera_UartFov();

  num->fov  = forced ? forced : row->fov;
  num->base = (num->fov == 2) ? AOI_FOV2_PAD_BASE : AOI_FOV1_PAD_BASE;
  num->pfx  = num->fov ? "" : "s";
  if (num->fov)
  {
    snprintf(num->tag, sizeof num->tag, "FOV %d pads %d-%d",
             num->fov, num->base, num->base + AOI_N_WIRED - 1);
    printf("AOI: FOV %d = pads %d-%d (%s)", num->fov, num->base,
           num->base + AOI_N_WIRED - 1, forced ? "forced from console" : "auto");
  }
  else
  {
    snprintf(num->tag, sizeof num->tag, "FOV ? slots s1-s%d", AOI_N_WIRED);
    printf("AOI: FOV undecided - pads reported as slots s1-s%d", AOI_N_WIRED);
  }
  /* mark scores x100, to keep the log line all-integer */
  printf(" | wire lead=%d trail=%d -> %d | mark L=%d R=%d -> %d\n",
         row->fov_lead, row->fov_trail, row->fov_wire,
         (int)(row->fov_mark_left * 100.0f), (int)(row->fov_mark_right * 100.0f),
         row->fov_mark);
}

/* A row with pads missing: list them, draw every slot (present yellow, missing
 * red) at its fitted position so a gap shows exactly where the pad should be.
 * Caller holds the overlay. */
static void Inspect_ReportMissing(const aoi_padrow_t *row, const aoi_numbering_t *num,
                                  uint32_t m1_ms)
{
  char missing_str[128];
  int off = 0;

  printf("AOI: [%s] MISSING %d/%d pads: ", num->tag,
         AOI_N_WIRED - row->n_present, AOI_N_WIRED);
  for (int i = 0; i < AOI_N_WIRED; i++)
  {
    if (!row->slots[i].present)
    {
      printf("%s%d ", num->pfx, i + num->base);
      if (off < (int)sizeof(missing_str) - 8)
      {
        off += snprintf(missing_str + off, sizeof(missing_str) - off, "%s%d ",
                        num->pfx, i + num->base);
      }
    }
  }
  missing_str[off] = '\0';
  printf("[%lums]\n", (unsigned long)m1_ms);
  Overlay_Line(1, "%d/21 pads  -  MISSING %d", row->n_present, AOI_N_WIRED - row->n_present);
  Overlay_Line(2, "slots: %s", missing_str);

  for (int i = 0; i < AOI_N_WIRED; i++)
  {
    aoi_box_t sb;
    if (aoi_slot_box(row, i, &sb))
    {
      Draw_StripRect(sb.x1, sb.y1, sb.x2, sb.y2,
                     row->slots[i].present ? UTIL_LCD_COLOR_YELLOW : UTIL_LCD_COLOR_RED);
    }
    else if (!row->slots[i].present)
    {
      float ecx = aoi_lattice_cx(&row->lattice, row->anchor_node + i);
      float ecy = aoi_lattice_cy(&row->lattice, row->anchor_node + i);
      float hw  = row->lattice.pitch * 0.40f;
      float hh  = AOI_STRIP_H * 0.42f;
      Draw_StripRect(ecx - hw, ecy - hh, ecx + hw, ecy + hh, UTIL_LCD_COLOR_RED);
    }
  }
}

#if AOI_ENABLE_MODEL2
/* Classify each PRESENT pad, even if another slot is missing.
 * Caller holds the overlay. */
static void Inspect_RunModel2(const aoi_padrow_t *row, const aoi_numbering_t *num,
                              const uint8_t *hires, uint32_t m1_ms)
{
  const int roi_x0 = AOI_ROI_CX - AOI_STRIP_W / 2;
  const int roi_y0 = AOI_ROI_CY - AOI_STRIP_H / 2;
  int  n_ng = 0;
  char ng_str[96];
  int  ng_off = 0;
  /* Every pad's P(NG) as a percent. Without it only the NG list is visible,
   * and a verdict that disagrees with the operator (or with the same crop
   * scored on a PC) cannot be told from a threshold that sits in the middle
   * of the model's uncertainty. */
  char p_str[4 * AOI_N_WIRED + 8];
  int  p_off = 0;
  uint32_t m2_ts0 = HAL_GetTick();

  ng_str[0] = '\0';
  p_str[0]  = '\0';
  for (int i = 0; i < AOI_N_WIRED; i++)
  {
    if (!row->slots[i].present)
    {
      aoi_box_t missing;
      if (aoi_slot_box(row, i, &missing))
        Draw_StripRect(missing.x1, missing.y1, missing.x2, missing.y2, UTIL_LCD_COLOR_RED);
      if (p_off < (int)sizeof(p_str) - 4)
        p_off += snprintf(p_str + p_off, sizeof(p_str) - p_off, "-- ");
      continue;
    }
    /* The fitted pad box, not the raw detection: same rect for the crop Model
     * 2 judges and for the box drawn, centred on the pad to ~3 px instead of
     * Model 1's up-to-8. */
    aoi_box_t b;
    if (!aoi_slot_box(row, i, &b)) b = row->slots[i].box;
    int cx, cy, cw, ch;
    aoi_m2_frame_rect(b.x1, b.y1, b.x2, b.y2, roi_x0, roi_y0,
                      USB_HIRES_W, USB_HIRES_H, &cx, &cy, &cw, &ch);

    aoi_m2_preprocess(hires, USB_HIRES_W, cx, cy, cw, ch, (int8_t *) nn_cls_in);
    SCB_CleanInvalidateDCache_by_Addr(nn_cls_in, AOI_M2_IN_BYTES);

    int m2_ret = stai_network_cls_run(network_cls_context, STAI_MODE_SYNC);
    assert(m2_ret == 0);
    SCB_InvalidateDCache_by_Addr(nn_cls_out, 2);

    float p_ng = aoi_m2_p_ng((const int8_t *) nn_cls_out);
    int is_ng = (p_ng >= AOI_M2_THR);
    if (p_off < (int) sizeof(p_str) - 5)
    {
      p_off += snprintf(p_str + p_off, sizeof(p_str) - p_off, "%d ",
                        (int)(p_ng * 100.0f + 0.5f));
    }
    if (is_ng)
    {
      n_ng++;
      if (ng_off < (int) sizeof(ng_str) - 5)
      {
        ng_off += snprintf(ng_str + ng_off, sizeof(ng_str) - ng_off, "%s%d ",
                           num->pfx, i + num->base);
      }
    }
    Draw_StripRect(b.x1, b.y1, b.x2, b.y2, is_ng ? UTIL_LCD_COLOR_RED : UTIL_LCD_COLOR_GREEN);
  }
  uint32_t m2_ms = HAL_GetTick() - m2_ts0;

  printf("AOI: [%s] %d/%d located, Model 2 -> %d NG%s%s  [M1 %lums + M2 %lums]\n",
         num->tag, row->n_present, AOI_N_WIRED,
         n_ng, n_ng ? ": " : "", n_ng ? ng_str : "",
         (unsigned long)m1_ms, (unsigned long)m2_ms);
  printf("     M2 P(NG) %% per pad (%s%d..%s%d): %s[thr %d%%]\n",
         num->pfx, num->base, num->pfx, num->base + AOI_N_WIRED - 1,
         p_str, (int)(AOI_M2_THR * 100.0f));
  Overlay_Line(1, "%d GOOD  %d NG  %d MISSING", row->n_present - n_ng,
               n_ng, AOI_N_WIRED - row->n_present);
  Overlay_Line(2, "GREEN=GOOD  RED=NG/MISSING");
}
#endif

/**
  * @brief  The whole inspection of one captured frame, result left on screen.
  * @note   config/project.yaml pipeline: crop the fixed 1732x256 ROI ->
  *         grayscale -> 3 tiles -> Model 1 x3 -> merge -> geometry
  *         (aoi_geometry.c) -> MISSING report, or Model 2 GOOD/NG per pad.
  */
static void Inspect_Frame(const uint8_t *hires)
{
  static aoi_box_t    merged[AOI_MAX_DETS];
  static aoi_padrow_t row;
  int tile_n[AOI_N_TILES] = {0};
  aoi_numbering_t num;

  int aligned = AOI_Capture_SelectRoi(hires);
  printf("ROI: center=(%d,%d), strip=%dx%d, pad band %s\n", AOI_ROI_CX,
         AOI_ROI_CY, AOI_STRIP_W, AOI_STRIP_H, aligned ? "located" : "not located");

  /* Sanity-check the frame is real image data (not zeros / a short transfer):
   * sample the strip centre and two corners of the ROI. */
  {
    uint32_t c  = ((uint32_t)AOI_ROI_CY * USB_HIRES_W + AOI_ROI_CX) * 3;
    uint32_t tl = ((uint32_t)(AOI_ROI_CY - AOI_STRIP_H/2) * USB_HIRES_W + (AOI_ROI_CX - AOI_STRIP_W/2)) * 3;
    uint32_t br = ((uint32_t)(AOI_ROI_CY + AOI_STRIP_H/2 - 1) * USB_HIRES_W + (AOI_ROI_CX + AOI_STRIP_W/2 - 1)) * 3;
    printf("Got 1080p capture (%lu B). strip px  centre=(%u,%u,%u) TL=(%u,%u,%u) BR=(%u,%u,%u)\n",
           (unsigned long)USB_HIRES_FRAME_SIZE,
           hires[c], hires[c+1], hires[c+2],
           hires[tl], hires[tl+1], hires[tl+2],
           hires[br], hires[br+1], hires[br+2]);
  }
  printf("Cropping strip + running Model 1 x3 + geometry...\n");

  AOI_Capture_CropStrip(hires, aoi_strip_gray);

  /* Show the cropped strip straight away (full width, true aspect) so the
   * operator sees exactly what the model gets while inference runs. The pad
   * boxes map onto this same band via lcd_bg_area. */
  Display_FrozenStrip(hires);

  if (!aoi_models_compatible)
  {
    printf("AOI: AI skipped - incompatible model shape/layout; frame received safely.\n");
    Overlay_Begin();
    Overlay_Line(1, "IMAGE RECEIVED - MODEL MISMATCH");
    Overlay_Line(2, "Need YOLO 640x256 CHW / classifier 128x128");
    Overlay_End();
    return;
  }

  uint32_t ts0 = HAL_GetTick();
  uint32_t m1_parts[3];
  int n_merged = Inspect_RunModel1(merged, tile_n, m1_parts);

  uint32_t s0 = HAL_GetTick();
  aoi_solve(merged, n_merged, AOI_PITCH_HINT, aoi_strip_gray, AOI_STRIP_W, AOI_STRIP_H, &row);
  uint32_t ts1 = HAL_GetTick();
  const uint32_t m1_ms = ts1 - ts0;
  printf("     timing: extract=%lu infer=%lu postproc=%lu solve=%lu ms\n",
         (unsigned long)m1_parts[0], (unsigned long)m1_parts[1], (unsigned long)m1_parts[2],
         (unsigned long)(ts1 - s0));

  printf("AOI: M1 dets/tile=%d/%d/%d merged=%d | lattice %s pitch=%d x0=%d nodes[%d..%d] inliers=%d | wire: first=%d dummy=%d | anchor=%d node=%d present=%d/%d\n",
         tile_n[0], tile_n[1], tile_n[2], n_merged,
         row.lattice.valid ? "OK" : "FAIL",
         (int)row.lattice.pitch, (int)row.lattice.x0,
         row.lattice.node_min, row.lattice.node_max, row.lattice.inliers,
         aoi_wire_dbg_first, aoi_wire_dbg_ndummy,
         row.anchor_kind, row.anchor_node, row.n_present, AOI_N_WIRED);
  /* merged detections: centre x,y - to check alignment. */
  {
    char xs[240];
    int off = 0;
    xs[0] = '\0';
    for (int i = 0; i < n_merged && off < (int)sizeof(xs) - 14; i++)
    {
      int mx = (int)((merged[i].x1 + merged[i].x2) * 0.5f);
      int my = (int)((merged[i].y1 + merged[i].y2) * 0.5f);
      off += snprintf(xs + off, sizeof(xs) - off, "%d,%d ", mx, my);
    }
    printf("     merged (x,y): %s\n", xs);
  }

  Inspect_Numbering(&row, &num);

  /* The overlay (and the Model 2 loop that draws per pad) runs under the LCD
   * lock. The preview is paused, so nothing waits on it but a skipped live
   * frame. */
  Overlay_Begin();

#if AOI_DEBUG_OVERLAY
  /* GRAY thin = every raw Model-1 detection box; MAGENTA vertical = each
   * fitted lattice node (x0 + k*pitch). Tells a detection offset from a
   * lattice/crop offset. */
  for (int i = 0; i < n_merged; i++)
    Draw_StripRect(merged[i].x1, merged[i].y1, merged[i].x2, merged[i].y2, UTIL_LCD_COLOR_GRAY);
  if (row.lattice.valid)
  {
    for (int k = row.lattice.node_min - 2; k <= row.lattice.node_max + 2; k++)
      Draw_StripVLine(aoi_lattice_cx(&row.lattice, k), UTIL_LCD_COLOR_MAGENTA);
  }
#endif

  /* Which pads this window shows, so a number on screen is a number on the die. */
  Overlay_Line(0, "%s%s", num.tag, num.fov ? "" : "  (press 1/2)");
  if (row.rejected)
  {
    for (int i = 0; i < n_merged; ++i)
      Draw_StripRect(merged[i].x1, merged[i].y1, merged[i].x2, merged[i].y2,
                     UTIL_LCD_COLOR_YELLOW);
    printf("AOI: REJECTED (%s) - flag for manual review. [%lums]\n",
           row.reason ? row.reason : "?", (unsigned long)m1_ms);
    Overlay_Line(1, "REJECTED - manual review");
    Overlay_Line(2, "(%s)", row.reason ? row.reason : "?");
  }
  else if (row.n_present < AOI_N_WIRED)
  {
    Inspect_ReportMissing(&row, &num, m1_ms);
#if AOI_ENABLE_MODEL2
    Inspect_RunModel2(&row, &num, hires, m1_ms);
#endif
  }
  else
  {
#if AOI_ENABLE_MODEL2
    Inspect_RunModel2(&row, &num, hires, m1_ms);
#else
    printf("AOI: [%s] 21/21 pads located [%lums] (Model 2 - Stage 2, disabled)\n",
           num.tag, (unsigned long)m1_ms);
    Overlay_Line(1, "21/21 pads located");
#endif
  }

  Overlay_End();
}

/* Camera + firmware health, every 10 s. */
static void Health_Report(void)
{
  static uint32_t last = 0;
  uint32_t hprt = 0;
  uint8_t  gdp  = 0;

  if ((HAL_GetTick() - last) < 10000)
  {
    return;
  }
  last = HAL_GetTick();
  AOI_CameraPort_Status(&gdp, &hprt);
  printf("[cam] captures=%lu busy=%u | CN18 vbus switch=%u | port=0x%08lX connect=%lu line=%lu"
         " | AOI stack free %lu/%lu B\n",
         (unsigned long)AOI_Camera_HiresCount(), AOI_Camera_HiresBusy(),
         gdp, (unsigned long)hprt,
         (unsigned long)(hprt & 1UL), (unsigned long)((hprt >> 10) & 3UL),
         (unsigned long)AOI_Thread_StackFree(), (unsigned long)AOI_Thread_StackSize());
}

/**
  * @brief  The AOI inspection thread. Priority 20 - above the camera threads,
  *         so inference is never starved by the preview.
  */
VOID AOI_Thread_Entry(ULONG thread_input)
{
  (VOID)thread_input;

  NeuralNetwork_init();

  stai_network_info info;
  int ret = stai_network_get_info(network_context, &info);
  assert(ret == STAI_SUCCESS);
  (void)ret;
  app_postprocess_init(&pp_params, &info);

  /* The background layer is the FULL panel: the camera preview (aoi_lcd.c,
   * lcd_present_scaled) fits the 16:9 image to 800x450 and paints the two
   * 15-px black bars itself, so it owns every pixel of the buffer. */
  LCD_init();
  Overlay_ShowLive(AOI_HINT_LIVE);

  printf("========================================\n");
  printf("STM32N6-GettingStarted-ObjectDetection %s (%s)\n", APP_VERSION_STRING, APP_GIT_SHA1_STRING);
  printf("Build date & time: %s %s\n", __DATE__, __TIME__);
#if defined(__GNUC__)
  printf("Compiler: GCC %d.%d.%d\n", __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#elif defined(__ICCARM__)
  printf("Compiler: IAR EWARM %d.%d.%d\n", __VER__ / 1000000, (__VER__ / 1000) % 1000 ,__VER__ % 1000);
#else
  printf("Compiler: Unknown\n");
#endif
  printf("HAL: %lu.%lu.%lu\n", __STM32N6xx_HAL_VERSION_MAIN, __STM32N6xx_HAL_VERSION_SUB1, __STM32N6xx_HAL_VERSION_SUB2);
  printf("STEdgeAI Tools: %d.%d.%d\n", STAI_TOOLS_VERSION_MAJOR, STAI_TOOLS_VERSION_MINOR, STAI_TOOLS_VERSION_MICRO);
  printf("NN model: %s\n", STAI_NETWORK_ORIGIN_MODEL_NAME);
  printf("========================================\n");

  /* The camera threads (already running - created in tx_application_define()
   * before this thread started) enumerate the HY-6110 on CN18 and keep a
   * 1280x720 MJPEG preview on the LCD by themselves; a capture switches to
   * 1920x1080 for one whole frame. */
  printf("Input: UART PC injection, 1920x1080 RGB888 at 921600 8N1.\n");
  BSP_PB_Init(BUTTON_USER1, BUTTON_MODE_GPIO);
  uint32_t btn_prev = 0;
  ULONG    uart_press_seen = AOI_Camera_UartPress();   /* console 'c' = USER1 */
  uint32_t last_press_tick = 0;
  int      is_frozen = 0;   /* USER1 toggles: live preview <-> frozen result */

  while (1)
  {
    /* Nothing to pump: the camera threads own the USB stream and repaint the
     * preview themselves. Sleeping here is what lets them run at all - they
     * sit below this thread in priority. One tick is 10 ms, fine for a
     * button. */
    tx_thread_sleep(1);
    Health_Report();

    /* Two ways in: the USER1 button, and 'c' on the console (a scripted test
     * can run the whole inspection with nobody at the board). */
    uint32_t btn        = BSP_PB_GetState(BUTTON_USER1);
    ULONG    uart_press = AOI_Camera_UartPress();
    int      pressed    = ((btn && !btn_prev) || (uart_press != uart_press_seen));

    btn_prev        = btn;
    uart_press_seen = uart_press;

    if (!pressed || (HAL_GetTick() - last_press_tick <= 300))
    {
      continue;
    }

    if (!is_frozen)
    {
      /* Press #1: capture and inspect; the result stays on screen. */
      uint8_t *hires = Capture_Hires();
      if (hires != NULL)
      {
        Inspect_Frame(hires);
        is_frozen = 1;
      }
    }
    else
    {
      /* Press #2: drop the result - background layer back to the full panel
       * first, then let live frames repaint it. */
      printf("Button pressed - resuming live preview.\n");
      Display_ResumeLiveWindow();
      AOI_Lcd_SetPaused(0);
      Overlay_ShowLive(AOI_HINT_LIVE);
      is_frozen = 0;
    }
    last_press_tick = HAL_GetTick();
  }
}


static void Hardware_init(void)
{
  /* Phase 4: before any cache is enabled - the USB host DMAs into AXISRAM6,
   * which must not be cached (see camera_port.c). */
  AOI_CameraPort_MpuConfig();

  /* Power on ICACHE */
  MEMSYSCTL->MSCR |= MEMSYSCTL_MSCR_ICACTIVE_Msk;

  /* Set back system and CPU clock source to HSI */
  __HAL_RCC_CPUCLK_CONFIG(RCC_CPUCLKSOURCE_HSI);
  __HAL_RCC_SYSCLK_CONFIG(RCC_SYSCLKSOURCE_HSI);

  HAL_Init();

  SCB_EnableICache();

#if defined(USE_DCACHE)
  /* Power on DCACHE */
  MEMSYSCTL->MSCR |= MEMSYSCTL_MSCR_DCACTIVE_Msk;
  SCB_EnableDCache();
#endif

  SystemClock_Config();

  CONSOLE_Config();

  NPURam_enable();

  Fuse_Programming();

  NPUCache_config();

  /*** External RAM and NOR Flash *********************************************/
  if ((BSP_XSPI_RAM_Init(0) != BSP_ERROR_NONE) ||
      (BSP_XSPI_RAM_EnableMemoryMappedMode(0) != BSP_ERROR_NONE))
  {
    Error_Handler();
  }

  BSP_XSPI_NOR_Init_t NOR_Init;
  NOR_Init.InterfaceMode = BSP_XSPI_NOR_OPI_MODE;
  NOR_Init.TransferRate = BSP_XSPI_NOR_DTR_TRANSFER;
  int32_t nor_status = BSP_XSPI_NOR_Init(0, &NOR_Init);
  if (nor_status == BSP_ERROR_NONE)
    nor_status = BSP_XSPI_NOR_EnableMemoryMappedMode(0);
  if (nor_status != BSP_ERROR_NONE)
  {
    printf("NOR initialization failed: %ld\n", (long)nor_status);
    Error_Handler();
  }

  /* Set all required IPs as secure privileged */
  Security_Config();

  IAC_Config();
  set_clk_sleep_mode();

}

/* Both networks' runtime contexts and I/O buffers, into the file-scope nn_* /
 * nn_cls_* the inspection functions use. */
static void NeuralNetwork_init(void)
{
  stai_network_info info;
  int ret;

  /* Diagnostic fingerprints for the delivered weights; these reads do not
     program NOR. Useful when generated C and flashed models get mixed. */
  uint32_t detector_crc = PC_CrcUpdate(0xFFFFFFFFU, (const uint8_t *)0x70380000U,
                                     3068225U) ^ 0xFFFFFFFFU;
  uint32_t classifier_crc = PC_CrcUpdate(0xFFFFFFFFU, (const uint8_t *)AOI_M2_WEIGHTS_ADDRESS,
                                       AOI_M2_WEIGHTS_BYTES) ^ 0xFFFFFFFFU;
  printf("Weights CRC32: M1=%08lX (expected 73A94A5C), M2=%08lX (expected %08lX)\n",
         (unsigned long)detector_crc, (unsigned long)classifier_crc,
         (unsigned long)AOI_M2_WEIGHTS_CRC32);

  /* initialize runtime */
  ret = stai_runtime_init();
  assert(ret == STAI_SUCCESS);
  /* init model instance */
  ret = stai_network_init(network_context);
  assert(ret == STAI_SUCCESS);

  ret = stai_network_get_info(network_context, &info);
  assert(ret == STAI_SUCCESS);
  assert(info.n_inputs == 1);
  nn_out_num = STAI_NETWORK_OUT_NUM;

  /* Get the input buffer size & address */
  nn_in_len = info.inputs[0].size_bytes;
  /* Never let ExtractTile write 491520 bytes into a smaller model tensor.
     Compile-time shape checks also catch equal-byte-count shape swaps. */
  aoi_models_compatible = (detector_crc == 0x73A94A5CU) &&
      (classifier_crc == AOI_M2_WEIGHTS_CRC32) &&
      (nn_in_len == (uint32_t)AOI_TILE_W * AOI_STRIP_H * 3U) &&
      (STAI_NETWORK_IN_1_WIDTH == AOI_TILE_W) &&
      (STAI_NETWORK_IN_1_HEIGHT == AOI_STRIP_H) &&
      ((info.inputs[0].flags & STAI_FLAG_CHANNEL_FIRST) != 0U);
  ret = stai_network_get_inputs(network_context, &nn_in, (stai_size *)&info.n_inputs);
  assert(ret == STAI_SUCCESS);

  /* Get the output buffers size & address */
  ret = stai_network_get_outputs(network_context, nn_out, &nn_out_num);
  assert(ret == STAI_SUCCESS);
  for (int i = 0; i < nn_out_num; i++)
  {
    nn_out_len[i] = info.outputs[i].size_bytes;
  }

#if AOI_ENABLE_MODEL2
  /* Model 2 (network_cls) - GOOD/NG classifier, Stage 2 */
  ret = stai_network_cls_init(network_cls_context);
  assert(ret == STAI_SUCCESS);
  stai_size n_cls = 1;
  ret = stai_network_cls_get_inputs(network_cls_context, &nn_cls_in, &n_cls);
  assert(ret == STAI_SUCCESS);
  n_cls = 1;
  ret = stai_network_cls_get_outputs(network_cls_context, &nn_cls_out, &n_cls);
  assert(ret == STAI_SUCCESS);
  ret = stai_network_cls_get_info(network_cls_context, &info);
  assert(ret == STAI_SUCCESS);
  aoi_models_compatible = aoi_models_compatible &&
      (info.n_inputs == 1U) && (info.n_outputs == 1U) &&
      (info.inputs[0].size_bytes == AOI_M2_IN_BYTES) &&
      (info.outputs[0].size_bytes == 2U) &&
      (info.inputs[0].format == STAI_FORMAT_S8) &&
      (info.outputs[0].format == STAI_FORMAT_S8) &&
      (STAI_NETWORK_CLS_IN_1_WIDTH == AOI_M2_W) &&
      (STAI_NETWORK_CLS_IN_1_HEIGHT == AOI_M2_H) &&
      (STAI_NETWORK_CLS_IN_1_CHANNEL == AOI_M2_C) &&
      ((info.inputs[0].flags & STAI_FLAG_CHANNEL_FIRST) != 0U) &&
      (info.inputs[0].scale.size == 1U) && (info.outputs[0].scale.size == 1U) &&
      (info.inputs[0].zeropoint.size == 1U) && (info.outputs[0].zeropoint.size == 1U) &&
      (info.inputs[0].scale.data != NULL) && (info.outputs[0].scale.data != NULL) &&
      (info.inputs[0].zeropoint.data != NULL) && (info.outputs[0].zeropoint.data != NULL) &&
      (info.inputs[0].scale.data[0] == AOI_M2_INPUT_SCALE) &&
      (info.outputs[0].scale.data[0] == AOI_M2_OUTPUT_SCALE) &&
      (info.inputs[0].zeropoint.data[0] == AOI_M2_INPUT_ZERO_POINT) &&
      (info.outputs[0].zeropoint.data[0] == AOI_M2_OUTPUT_ZERO_POINT);
  printf("AOI Model 2: retrained 2026-11-01, INT8 RGB CHW 128x128, NG threshold %d%%\n",
         (int)(AOI_M2_THR * 100.0f + 0.5f));
#endif
  if (!aoi_models_compatible)
    printf("AOI: model weights, shape/layout or quantization mismatch; AI disabled.\n");
}

static void NPURam_enable(void)
{
  __HAL_RCC_NPU_CLK_ENABLE();
  __HAL_RCC_NPU_FORCE_RESET();
  __HAL_RCC_NPU_RELEASE_RESET();

  /* Enable NPU RAMs (4x448KB) */
  __HAL_RCC_AXISRAM3_MEM_CLK_ENABLE();
  __HAL_RCC_AXISRAM4_MEM_CLK_ENABLE();
  __HAL_RCC_AXISRAM5_MEM_CLK_ENABLE();
  __HAL_RCC_AXISRAM6_MEM_CLK_ENABLE();
  __HAL_RCC_RAMCFG_CLK_ENABLE();
  RAMCFG_HandleTypeDef hramcfg = {0};
  hramcfg.Instance =  RAMCFG_SRAM3_AXI;
  HAL_RAMCFG_EnableAXISRAM(&hramcfg);
  hramcfg.Instance =  RAMCFG_SRAM4_AXI;
  HAL_RAMCFG_EnableAXISRAM(&hramcfg);
  hramcfg.Instance =  RAMCFG_SRAM5_AXI;
  HAL_RAMCFG_EnableAXISRAM(&hramcfg);
  hramcfg.Instance =  RAMCFG_SRAM6_AXI;
  HAL_RAMCFG_EnableAXISRAM(&hramcfg);
}

static void set_clk_sleep_mode(void)
{
  /*** Enable sleep mode support during NPU inference *************************/
  /* Configure peripheral clocks to remain active during sleep mode */
  /* Keep all IP's enabled during WFE so they can wake up CPU. Fine tune
   * this if you want to save maximum power
   */
  __HAL_RCC_XSPI1_CLK_SLEEP_ENABLE();    /* For display frame buffer */
  __HAL_RCC_XSPI2_CLK_SLEEP_ENABLE();    /* For NN weights */
  __HAL_RCC_NPU_CLK_SLEEP_ENABLE();      /* For NN inference */
  __HAL_RCC_CACHEAXI_CLK_SLEEP_ENABLE(); /* For NN inference */
  __HAL_RCC_LTDC_CLK_SLEEP_ENABLE();     /* For display */
  __HAL_RCC_DMA2D_CLK_SLEEP_ENABLE();    /* For display */
  __HAL_RCC_DCMIPP_CLK_SLEEP_ENABLE();   /* For camera configuration retention */
  __HAL_RCC_CSI_CLK_SLEEP_ENABLE();      /* For camera configuration retention */

  /* Phase 4: the NPU runtime waits for inference with __WFE()
   * (ll_aton_stai_internal.c, bare-metal OSAL), and that now happens while the
   * USB host is streaming. A peripheral without its sleep-enable bit loses its
   * clock for the whole wait: the OTG controller would stop sending SOFs (the
   * camera sees a suspended bus after 3 ms), TIM6 would freeze HAL_GetTick() so
   * every inference timing would read short, and the JPEG/HPDMA/console paths
   * would stall mid-transfer. */
  __HAL_RCC_USB1_OTG_HS_CLK_SLEEP_ENABLE();     /* USB host for the camera   */
  __HAL_RCC_USB1_OTG_HS_PHY_CLK_SLEEP_ENABLE(); /* its embedded HS PHY       */
  __HAL_RCC_TIM6_CLK_SLEEP_ENABLE();            /* HAL time base (1 kHz)     */
  __HAL_RCC_JPEG_CLK_SLEEP_ENABLE();            /* MJPEG decode              */
  __HAL_RCC_HPDMA1_CLK_SLEEP_ENABLE();          /* JPEG input/output DMA     */
  __HAL_RCC_USART1_CLK_SLEEP_ENABLE();          /* console                   */
  __HAL_RCC_GPIOC_CLK_SLEEP_ENABLE();           /* USER1 button              */

  __HAL_RCC_FLEXRAM_MEM_CLK_SLEEP_ENABLE();
  __HAL_RCC_AXISRAM1_MEM_CLK_SLEEP_ENABLE();
  __HAL_RCC_AXISRAM2_MEM_CLK_SLEEP_ENABLE();
  __HAL_RCC_AXISRAM3_MEM_CLK_SLEEP_ENABLE();
  __HAL_RCC_AXISRAM4_MEM_CLK_SLEEP_ENABLE();
  __HAL_RCC_AXISRAM5_MEM_CLK_SLEEP_ENABLE();
  __HAL_RCC_AXISRAM6_MEM_CLK_SLEEP_ENABLE();

}

static void NPUCache_config(void)
{
  npu_cache_enable();
}

static void Security_Config(void)
{
  __HAL_RCC_RIFSC_CLK_ENABLE();
  RIMC_MasterConfig_t RIMC_master = {0};
  RIMC_master.MasterCID = RIF_CID_1;
  RIMC_master.SecPriv = RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV;
  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_NPU, &RIMC_master);
  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_DMA2D, &RIMC_master);
  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_DCMIPP, &RIMC_master);
  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_LTDC1 , &RIMC_master);
  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_LTDC2 , &RIMC_master);
  /* AOI USB image-receive addition: without both of these, the USB
   * controller's bus transactions silently hang the whole system (confirmed
   * the hard way on this exact chip in Phase4_USB_Image_Display) - RISC is
   * for the CPU accessing OTG1's own registers, RIMC is for OTG1 itself as
   * a bus master reading/writing memory.
   * (Re-enabled: the earlier total-silence-at-boot symptom was NOT these 2
   * lines - it was app_config.h's POSTPROCESS_TYPE mismatch causing a NULL
   * deref in app_postprocess_init(), confirmed via SWD fault-register dump.
   * These lines are back in since USB still needs them to not hang the bus.) */
  HAL_RIF_RIMC_ConfigMasterAttributes(RIF_MASTER_INDEX_OTG1, &RIMC_master);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_OTG1HS , RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_NPU , RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_DMA2D , RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_CSI    , RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_DCMIPP , RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_LTDC   , RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_LTDCL1 , RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
  HAL_RIF_RISC_SetSlaveSecureAttributes(RIF_RISC_PERIPH_INDEX_LTDCL2 , RIF_ATTRIBUTE_SEC | RIF_ATTRIBUTE_PRIV);
}

static void IAC_Config(void)
{
/* Configure IAC to trap illegal access events */
  __HAL_RCC_IAC_CLK_ENABLE();
  __HAL_RCC_IAC_FORCE_RESET();
  __HAL_RCC_IAC_RELEASE_RESET();
}
/* IAC_IRQHandler: Src/aoi_fault.c (reports which peripheral was hit). */

/* Re-point LTDC background layer 1 to `area` (screen coords) and reload it.
 * Switches between the full-panel live preview and the full-width
 * frozen-strip band. */
static void Lcd_SetBgWindow(const Rectangle_TypeDef *area)
{
  lcd_bg_area = *area;
  LayerConfig.X0          = area->X0;
  LayerConfig.Y0          = area->Y0;
  LayerConfig.X1          = area->X0 + area->XSize;
  LayerConfig.Y1          = area->Y0 + area->YSize;
  LayerConfig.PixelFormat = LCD_PIXEL_FORMAT_RGB565;
  LayerConfig.Address     = (uint32_t) lcd_bg_buffer;
  BSP_LCD_ConfigLayer(0, LTDC_LAYER_1, &LayerConfig);
  HAL_LTDC_ReloadLayer(&hlcd_ltdc, LTDC_RELOAD_VERTICAL_BLANKING, LTDC_LAYER_1);
}

/* Convert strip-local -> frame -> letterboxed LCD coordinates. The same ROI
 * origin is used for classifier crops and the 2-pixel result rectangles. */
static void Draw_StripRect(float x1, float y1, float x2, float y2, uint32_t color)
{
  uint32_t sx, sy, sw, sh;
  if (!AOI_Capture_MapRect(x1, y1, x2, y2, AOI_LIVE_IMG_X0, AOI_LIVE_IMG_Y0,
                            AOI_LIVE_DISP_W, AOI_LIVE_DISP_H, &sx, &sy, &sw, &sh)) return;
  UTIL_LCD_DrawRect(sx, sy, sw, sh, color);
  if (sw > 3U && sh > 3U) UTIL_LCD_DrawRect(sx + 1U, sy + 1U, sw - 2U, sh - 2U, color);
}

#if AOI_DEBUG_OVERLAY
static void Draw_StripVLine(float xs, uint32_t color)
{
  if (xs < 0 || xs > AOI_STRIP_W) return;
  uint32_t sx, sy, sw, sh;
  if (AOI_Capture_MapRect(xs, 0, xs + 4, AOI_STRIP_H, AOI_LIVE_IMG_X0,
                          AOI_LIVE_IMG_Y0, AOI_LIVE_DISP_W, AOI_LIVE_DISP_H,
                          &sx, &sy, &sw, &sh)) UTIL_LCD_DrawVLine(sx, sy, sh, color);
}
#endif

/* Full-frame result view: 1920x1080 -> 800x450, centered at y=15. Keep the
 * received pixels intact and use the selected ROI only for inference. */
static void Display_FrozenStrip(const uint8_t *hires_rgb)
{
  /* Show the WHOLE received frame at its original aspect ratio. The ROI is
     for inference only; never cut pad tops off the operator's result view. */
  const uint32_t dw = AOI_LIVE_DISP_W, dh = AOI_LIVE_DISP_H;
  uint16_t *dst = (uint16_t *) lcd_bg_buffer;
  memset(lcd_bg_buffer, 0, sizeof lcd_bg_buffer);

  for (uint32_t dy = 0; dy < dh; dy++)
  {
    uint32_t sy = dy * USB_HIRES_H / dh;
    const uint8_t *src_row = hires_rgb + sy * USB_HIRES_W * 3U;
    uint16_t *dst_row = dst + (dy + AOI_LIVE_IMG_Y0) * SCREEN_WIDTH + AOI_LIVE_IMG_X0;
    for (uint32_t dx = 0; dx < dw; dx++)
    {
      const uint8_t *p = src_row + (dx * USB_HIRES_W / dw) * 3;
      dst_row[dx] = (uint16_t) (((p[0] & 0xF8) << 8) | ((p[1] & 0xFC) << 3) | (p[2] >> 3));
    }
  }
  SCB_CleanDCache_by_Addr(lcd_bg_buffer, sizeof lcd_bg_buffer);

  Rectangle_TypeDef frame = { 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT };
  Lcd_SetBgWindow(&frame);
}

/* Back to the live-preview window (called on RESUME). */
static void Display_ResumeLiveWindow(void)
{
  /* Phase 4: the whole panel. The camera preview paints its own 16:9
   * letterbox inside the 800x480 buffer (see AOI_LIVE_IMG_X0/Y0). */
  Rectangle_TypeDef live = { 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT };
  Lcd_SetBgWindow(&live);
}

static void LCD_init(void)
{
  BSP_LCD_Init(0, LCD_ORIENTATION_LANDSCAPE);

  /* Preview layer Init */
  LayerConfig.X0          = lcd_bg_area.X0;
  LayerConfig.Y0          = lcd_bg_area.Y0;
  LayerConfig.X1          = lcd_bg_area.X0 + lcd_bg_area.XSize;
  LayerConfig.Y1          = lcd_bg_area.Y0 + lcd_bg_area.YSize;
  LayerConfig.PixelFormat = LCD_PIXEL_FORMAT_RGB565;
  LayerConfig.Address     = (uint32_t) lcd_bg_buffer;

  BSP_LCD_ConfigLayer(0, LTDC_LAYER_1, &LayerConfig);

  LayerConfig.X0 = lcd_fg_area.X0;
  LayerConfig.Y0 = lcd_fg_area.Y0;
  LayerConfig.X1 = lcd_fg_area.X0 + lcd_fg_area.XSize;
  LayerConfig.Y1 = lcd_fg_area.Y0 + lcd_fg_area.YSize;
  LayerConfig.PixelFormat = LCD_PIXEL_FORMAT_ARGB4444;
  LayerConfig.Address = (uint32_t) lcd_fg_buffer; /* External XSPI1 PSRAM */

  BSP_LCD_ConfigLayer(0, LTDC_LAYER_2, &LayerConfig);
  UTIL_LCD_SetFuncDriver(&LCD_Driver);
  UTIL_LCD_SetLayer(LTDC_LAYER_2);
  UTIL_LCD_Clear(0x00000000);
  UTIL_LCD_SetFont(&Font20);
  UTIL_LCD_SetTextColor(UTIL_LCD_COLOR_WHITE);
}

static void SystemClock_Config(void)
{
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_PeriphCLKInitTypeDef RCC_PeriphCLKInitStruct = {0};

  /* Ensure VDDCORE=0.9V before increasing the system frequency */
  BSP_SMPS_Init(SMPS_VOLTAGE_OVERDRIVE);

  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_NONE;

  /* PLL1 = 64 x 25 / 2 = 800MHz */
  RCC_OscInitStruct.PLL1.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL1.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL1.PLLM = 2;
  RCC_OscInitStruct.PLL1.PLLN = 25;
  RCC_OscInitStruct.PLL1.PLLFractional = 0;
  RCC_OscInitStruct.PLL1.PLLP1 = 1;
  RCC_OscInitStruct.PLL1.PLLP2 = 1;

  /* PLL2 = 64 x 125 / 8 = 1000MHz */
  RCC_OscInitStruct.PLL2.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL2.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL2.PLLM = 8;
  RCC_OscInitStruct.PLL2.PLLFractional = 0;
  RCC_OscInitStruct.PLL2.PLLN = 125;
  RCC_OscInitStruct.PLL2.PLLP1 = 1;
  RCC_OscInitStruct.PLL2.PLLP2 = 1;

  /* PLL3 = (64 x 225 / 8) / (1 * 2) = 900MHz */
  RCC_OscInitStruct.PLL3.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL3.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL3.PLLM = 8;
  RCC_OscInitStruct.PLL3.PLLN = 225;
  RCC_OscInitStruct.PLL3.PLLFractional = 0;
  RCC_OscInitStruct.PLL3.PLLP1 = 1;
  RCC_OscInitStruct.PLL3.PLLP2 = 2;

  /* PLL4 = (64 x 225 / 8) / (6 * 6) = 50 MHz */
  RCC_OscInitStruct.PLL4.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL4.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL4.PLLM = 8;
  RCC_OscInitStruct.PLL4.PLLFractional = 0;
  RCC_OscInitStruct.PLL4.PLLN = 225;
  RCC_OscInitStruct.PLL4.PLLP1 = 6;
  RCC_OscInitStruct.PLL4.PLLP2 = 6;

  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    while(1);
  }

  RCC_ClkInitStruct.ClockType = (RCC_CLOCKTYPE_CPUCLK | RCC_CLOCKTYPE_SYSCLK |
                                 RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_PCLK1 |
                                 RCC_CLOCKTYPE_PCLK2 | RCC_CLOCKTYPE_PCLK4 |
                                 RCC_CLOCKTYPE_PCLK5);

  /* CPU CLock (sysa_ck) = ic1_ck = PLL1 output/ic1_divider = 800 MHz */
  RCC_ClkInitStruct.CPUCLKSource = RCC_CPUCLKSOURCE_IC1;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_IC2_IC6_IC11;
  RCC_ClkInitStruct.IC1Selection.ClockSelection = RCC_ICCLKSOURCE_PLL1;
  RCC_ClkInitStruct.IC1Selection.ClockDivider = 1;

  /* AXI Clock (sysb_ck) = ic2_ck = PLL1 output/ic2_divider = 400 MHz */
  RCC_ClkInitStruct.IC2Selection.ClockSelection = RCC_ICCLKSOURCE_PLL1;
  RCC_ClkInitStruct.IC2Selection.ClockDivider = 2;

  /* NPU Clock (sysc_ck) = ic6_ck = PLL2 output/ic6_divider = 1000 MHz */
  RCC_ClkInitStruct.IC6Selection.ClockSelection = RCC_ICCLKSOURCE_PLL2;
  RCC_ClkInitStruct.IC6Selection.ClockDivider = 1;

  /* AXISRAM3/4/5/6 Clock (sysd_ck) = ic11_ck = PLL3 output/ic11_divider = 900 MHz */
  RCC_ClkInitStruct.IC11Selection.ClockSelection = RCC_ICCLKSOURCE_PLL3;
  RCC_ClkInitStruct.IC11Selection.ClockDivider = 1;

  /* HCLK = sysb_ck / HCLK divider = 200 MHz */
  RCC_ClkInitStruct.AHBCLKDivider = RCC_HCLK_DIV2;

  /* PCLKx = HCLK / PCLKx divider = 200 MHz */
  RCC_ClkInitStruct.APB1CLKDivider = RCC_APB1_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_APB2_DIV1;
  RCC_ClkInitStruct.APB4CLKDivider = RCC_APB4_DIV1;
  RCC_ClkInitStruct.APB5CLKDivider = RCC_APB5_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct) != HAL_OK)
  {
    while(1);
  }

  RCC_PeriphCLKInitStruct.PeriphClockSelection = 0;

  /* XSPI1 kernel clock (ck_ker_xspi1) = HCLK = 200MHz */
  RCC_PeriphCLKInitStruct.PeriphClockSelection |= RCC_PERIPHCLK_XSPI1;
  RCC_PeriphCLKInitStruct.Xspi1ClockSelection = RCC_XSPI1CLKSOURCE_HCLK;

  /* XSPI2 kernel clock (ck_ker_xspi1) = HCLK =  200MHz */
  RCC_PeriphCLKInitStruct.PeriphClockSelection |= RCC_PERIPHCLK_XSPI2;
  RCC_PeriphCLKInitStruct.Xspi2ClockSelection = RCC_XSPI2CLKSOURCE_HCLK;

  if (HAL_RCCEx_PeriphCLKConfig(&RCC_PeriphCLKInitStruct) != HAL_OK)
  {
    while (1);
  }
}

static void CONSOLE_Config()
{
  GPIO_InitTypeDef gpio_init;

  __HAL_RCC_USART1_CLK_ENABLE();
  __HAL_RCC_GPIOE_CLK_ENABLE();

 /* DISCO & NUCLEO USART1 (PE5/PE6) */
  gpio_init.Mode      = GPIO_MODE_AF_PP;
  gpio_init.Pull      = GPIO_PULLUP;
  gpio_init.Speed     = GPIO_SPEED_FREQ_HIGH;
  gpio_init.Pin       = GPIO_PIN_5 | GPIO_PIN_6;
  gpio_init.Alternate = GPIO_AF7_USART1;
  HAL_GPIO_Init(GPIOE, &gpio_init);

  huart1.Instance          = USART1;
  /* Phase 4: 921600, not Phase 3's 115200. printf() blocks in HAL_UART_Transmit
   * and the camera's video thread prints a ~200-character STAT line every
   * second: ~20 ms at 115200 against ~5 ms of isochronous queue slack
   * (UX_HOST_CLASS_VIDEO_TRANSFER_REQUEST_COUNT 40 x 125 us), i.e. lost
   * payloads and truncated frames once a second. Phase 2 measured its 29 fps
   * at 921600 - set the terminal (PuTTY) to 921600 8N1. */
  huart1.Init.BaudRate     = 921600;
  huart1.Init.Mode         = UART_MODE_TX_RX;
  huart1.Init.Parity       = UART_PARITY_NONE;
  huart1.Init.WordLength   = UART_WORDLENGTH_8B;
  huart1.Init.StopBits     = UART_STOPBITS_1;
  huart1.Init.HwFlowCtl    = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_8;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    while (1);
  }
  if (HAL_UARTEx_EnableFifoMode(&huart1) != HAL_OK)
  {
    while (1);
  }
}

/* Phase 4: two threads print - the camera's video thread (a STAT line every
 * second) and the AOI thread (inspection results). HAL_UART_Transmit is not
 * re-entrant: a second caller gets HAL_BUSY and its line is lost, or the two
 * interleave. One mutex around the transmit fixes both; stdout is unbuffered
 * (see main()), so each printf() arrives here as a single formatted block. */
static TX_MUTEX console_mutex;
static int      console_mutex_ready;

static void Injection_OwnUart(uint32_t active)
{
  /* Wait for any in-flight printf before muting logs. RX consumers must
     check the same flag before touching USART1->RDR. */
  if (console_mutex_ready) (void)tx_mutex_get(&console_mutex, TX_WAIT_FOREVER);
  aoi_uart_injection_active = active;
  __DMB();
  if (console_mutex_ready) (void)tx_mutex_put(&console_mutex);
}

void AOI_Console_RtosInit(void)
{
  if (!console_mutex_ready &&
      (tx_mutex_create(&console_mutex, "console", TX_INHERIT) == TX_SUCCESS))
  {
    console_mutex_ready = 1;
  }
}

int _write(int file, char *ptr, int len)
{
  HAL_StatusTypeDef status;
  int locked = 0;

  if ((file != STDOUT_FILENO) && (file != STDERR_FILENO)) {
      errno = EBADF;
      return -1;
  }

  if (aoi_uart_injection_active) return len;

  /* Only lock from thread context: not before the kernel runs (no current
   * thread) and never from an interrupt handler (IPSR != 0). */
  if (console_mutex_ready && (__get_IPSR() == 0U) && (tx_thread_identify() != TX_NULL))
  {
    (void)tx_mutex_get(&console_mutex, TX_WAIT_FOREVER);
    locked = 1;
  }

  /* Recheck after the mutex: ownership may have changed while blocked. */
  status = aoi_uart_injection_active ? HAL_OK :
           HAL_UART_Transmit(&huart1, (uint8_t*)ptr, len, ~0);

  if (locked)
  {
    (void)tx_mutex_put(&console_mutex);
  }

  return (status == HAL_OK ? len : 0);
}

/**
  * @brief  Unrecoverable init failure. Called by the camera path (camera_port.c,
  *         app_usbx_host.c), which comes from a CubeMX-generated example where
  *         this is the standard hook; Phase 3's own code asserts or spins
  *         instead, so nothing defined it here.
  * @note   Deliberately not silent: this runs before/while the operator is
  *         watching the console, and a wedged USB host is otherwise
  *         indistinguishable from a camera that is simply unplugged.
  */
void Error_Handler(void)
{
  printf("FATAL: Error_Handler() - hardware init failed, halting.\n");
  __disable_irq();
  while (1)
  {
  }
}

void npu_cache_enable_clocks_and_reset(void)
{
  __HAL_RCC_CACHEAXIRAM_MEM_CLK_ENABLE();
  __HAL_RCC_CACHEAXI_CLK_ENABLE();
  __HAL_RCC_CACHEAXI_FORCE_RESET();
  __HAL_RCC_CACHEAXI_RELEASE_RESET();
}

void npu_cache_disable_clocks_and_reset(void)
{
  __HAL_RCC_CACHEAXIRAM_MEM_CLK_DISABLE();
  __HAL_RCC_CACHEAXI_CLK_DISABLE();
  __HAL_RCC_CACHEAXI_FORCE_RESET();
}

#ifdef  USE_FULL_ASSERT

/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t* file, uint32_t line)
{
  UNUSED(file);
  UNUSED(line);
  __BKPT(0);
  while (1)
  {
  }
}

#endif
