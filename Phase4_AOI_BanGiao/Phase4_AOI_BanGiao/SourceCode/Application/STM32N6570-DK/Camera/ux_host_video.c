/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    ux_host_video.c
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
#include "ux_host_video.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "app_usbx_host.h"
#include "aoi_camera.h"
#include "camera_port.h"   /* AOI_CameraPort_VbusOff/On: camera recovery */
#include "main.h"
#include <string.h>

/* USBX's _ux_utility_memory_copy() is a byte-at-a-time while loop. Every 2 KB
   payload goes through it on the thread that must recycle the USB buffers
   within ~4.75 ms. memcpy() is no better here: the project links newlib-nano
   (nano.specs), whose memcpy is also the size-optimised byte loop - measured
   at 1280x720, payload processing still took 340 ms of every second. So copy
   8 bytes at a time ourselves. The loop-pattern pass is disabled for this
   function, otherwise GCC turns the loop straight back into a memcpy() call. */
__attribute__((optimize("O2", "no-tree-loop-distribute-patterns")))
static void video_copy(uint8_t *dst, const uint8_t *src, ULONG len)
{
  while (len >= 8U)
  {
    uint64_t w;

    __builtin_memcpy(&w, src, 8U);   /* one unaligned load, no call */
    __builtin_memcpy(dst, &w, 8U);
    dst += 8U;
    src += 8U;
    len -= 8U;
  }
  while (len != 0U)
  {
    *dst++ = *src++;
    len--;
  }
}

#undef  ux_utility_memory_copy
#define ux_utility_memory_copy(dst, src, len) \
  video_copy((uint8_t *)(dst), (const uint8_t *)(src), (ULONG)(len))

/* Longest interval between two wake-ups of the payload drain loop, i.e. the
   worst time the USB buffers waited to be recycled (38 buffers = 4750 us). */
static ULONG diag_loop_gap_max_us = 0U;

/* Where the drain loop's time goes, per STAT interval (DWT cycle counts,
   converted to microseconds when printed):
   pass   - one semaphore wake-up to the end of that drain pass
   proc   - video_payload_process() (header parse + memcpy into image_buffer)
   rq     - _ux_host_class_video_transfer_buffers_add() (handing buffers back)
   isr    - HAL_HCD_IRQHandler(), timed in stm32n6xx_it.c; it preempts this
            thread, so a long gap with a short pass points there. */
static uint32_t diag_pass_c0       = 0U;
static uint32_t diag_pass_max_c    = 0U;
static ULONG    diag_pass_rec      = 0U;   /* records drained this pass */
static ULONG    diag_pass_rec_max  = 0U;
static uint32_t diag_proc_max_c    = 0U;
static uint64_t diag_proc_sum_c    = 0U;
static uint32_t diag_rq_max_c      = 0U;
static uint64_t diag_rq_sum_c      = 0U;
extern volatile uint32_t aoi_usb_isr_max_c;
extern volatile uint64_t aoi_usb_isr_sum_c;

static ULONG diag_c_to_us(uint64_t cycles)
{
  return (ULONG)((cycles * 1000000ULL) / (uint64_t)SystemCoreClock);
}
#ifdef AOI_LCD_PREVIEW
#include "aoi_lcd.h"
#endif
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/*
 * One completed isochronous payload, handed from the USB completion callback
 * to the video thread.
 */
typedef struct
{
  UCHAR *data;
  ULONG  length;
  UINT   status;
} video_payload_record_t;

/* The MJPEG mode currently committed: its UVC format/frame indexes (looked up
   from the descriptors), its resolution, and the frame interval. */
typedef struct
{
  ULONG format_index;
  ULONG frame_index;
  ULONG width;
  ULONG height;
  ULONG interval;      /* 100 ns units */
} video_mode_t;

/* What the camera actually committed to, read back from VS_COMMIT_CONTROL. */
typedef struct
{
  ULONG format_index;
  ULONG frame_index;
  ULONG interval;
  ULONG max_video_frame_size;
  ULONG max_payload_size;
} video_commit_t;

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/*
 * Target capture configuration:
 *
 * HY-6110:
 *   MJPEG 1920 x 1080, committed directly - no mode negotiation.
 *
 *   The camera advertises modes up to 3840 x 2160, but its sensor only
 *   resolves ~2 MP: the larger modes are the bridge chip upscaling, so they
 *   carry no extra inspection detail while quadrupling the payloads per frame
 *   (and the odds of a dropped payload truncating the JPEG). 1080p is the
 *   honest optical resolution. If the camera refuses 1080p the code drops
 *   once to 1280 x 720; it never asks for more.
 *
 * USB HS isochronous endpoint (the only alternate setting this camera has):
 *   1024 bytes / transaction
 *   x 2 transactions / microframe
 *   = 2048 bytes / microframe
 *   = 16.4 MB/s, i.e. roughly 8000 payloads per second.
 *   A 1080p MJPEG frame is ~50-500 KB (~30-300 payloads), well inside this.
 *
 * The UVC frame index is camera-specific, so it is still looked up from the
 * descriptors at runtime - by resolution, not hard-coded.
 */

/* Period of the STAT health line. A fixed transfer count would go silent
   after a few tens of milliseconds, which hides everything that happens once
   the camera actually starts producing frames. */
#define VIDEO_STAT_INTERVAL_MS       1000U
#define VIDEO_USB_BANDWIDTH          2048U
/* Target resolution comes from the module's public contract. */
#define VIDEO_TARGET_WIDTH           AOI_CAMERA_TARGET_WIDTH
#define VIDEO_TARGET_HEIGHT          AOI_CAMERA_TARGET_HEIGHT

/*
 * Isochronous budget of the streaming endpoint, in bytes per second.
 * One payload per microframe, 8000 microframes per second.
 *
 * A UVC camera will happily accept a probe/commit for a mode it cannot
 * actually push through this endpoint, then stream nothing but zero-length
 * packets. Checking the committed dwMaxVideoFrameSize against this budget
 * turns that silence into a diagnosable message.
 */
#define VIDEO_ENDPOINT_BYTES_PER_SEC   (VIDEO_USB_BANDWIDTH * 8000U)

/*
 * How long a committed mode gets to produce its first byte before it is
 * abandoned and the fallback capture mode is tried.
 *
 * The budget arithmetic above is only advisory: dwMaxVideoFrameSize is the
 * camera's worst case, and real MJPEG frames are far smaller, so a mode that
 * looks over budget may still stream fine. Rejecting on arithmetic alone would
 * discard workable modes, so the decision is made by actually trying.
 */
#define VIDEO_NO_DATA_TIMEOUT_MS     3000U

/*
 * How long a mode gets to produce one *complete* frame.
 *
 * Data arriving is not the same as a usable image: a camera that cannot encode
 * the committed resolution in time will send a fixed slice of every frame and
 * then move on, so payloads keep flowing while no JPEG ever carries its EOI.
 * Longer than the no-data timeout because a slow mode may legitimately need
 * several frame periods to land one intact.
 *
 * Measured on hardware 2026-08-29: 1920x1080 on the HY-6110 takes ~4 s of
 * host-side holes at start-up before the pipeline settles and complete frames
 * begin - so this must comfortably exceed that or 1080p is abandoned right as
 * it is about to work. 12 s leaves margin; a mode that truly cannot deliver
 * just costs an extra few seconds before the fallback.
 */
#define VIDEO_NO_FRAME_TIMEOUT_MS    10000U

/*
 * How long a mode may go without producing a complete frame before it is
 * abandoned, once it has produced at least one.
 *
 * "Has it ever produced a frame" is not a good enough test: a camera that
 * cannot finish encoding at a given resolution still lands one frame
 * occasionally, and a single lucky frame would otherwise lock the stream into
 * a mode that then delivers nothing for a minute at a time.
 */
#define VIDEO_FRAME_IDLE_TIMEOUT_MS  8000U

/*
 * Number of USB payload buffers kept in flight.
 *
 * At 2048 bytes per microframe a payload completes every 125 us, which is far
 * too fast to answer one transfer at a time from a thread.  Keeping several
 * buffers queued gives the video thread video_payload_count * 125 us of
 * slack before the camera starts overrunning us.
 *
 * USBX can hold UX_HOST_CLASS_VIDEO_TRANSFER_REQUEST_COUNT - 1 outstanding
 * requests, so stay below that.
 *
 * How many actually get allocated depends on what is left in the USBX byte
 * pool, so this is an upper bound; the real count is video_payload_count.
 * UX_HOST_CLASS_VIDEO_TRANSFER_REQUEST_COUNT (see ux_user.h) must stay above
 * it, since USBX can only hold COUNT-1 outstanding requests.
 */
/* 24 (3 ms of slack) starved on every 640x480 frame once the scene got busy
   (~21 KB/frame, 630 KB/s): hole=30/s, not one complete frame. 38 is the most
   UX_HOST_CLASS_VIDEO_TRANSFER_REQUEST_COUNT=40 allows (COUNT-1 outstanding,
   minus one spare) and fits the ~98 KB pool left at commit time. */
#define VIDEO_PAYLOAD_BUFFER_MAX       38U

/* Below this there is not enough slack to survive a single log line. */
#define VIDEO_PAYLOAD_BUFFER_MIN        6U

/*
 * Buffers handed back to USBX per semaphore acquisition. Small enough that the
 * queue keeps refilling while a drain is in progress, large enough to amortise
 * the lock.
 */
#define VIDEO_RECYCLE_BATCH             4U

/* Must exceed VIDEO_PAYLOAD_BUFFER_MAX so the ring can never fill. */
#define VIDEO_RING_SIZE                (VIDEO_PAYLOAD_BUFFER_MAX * 2U)

/*
 * JPEG assembly buffer, placed in the CAPTURE region (AXISRAM1) by the linker
 * script - far too big for the 110 KB USBX byte pool.
 *
 * A 1920x1080 MJPEG frame from this camera measures ~50 KB on a flat scene and
 * ~250-500 KB on a detailed microscope field; 640 KB covers the worst case
 * with margin. Frames larger than this are dropped rather than assembled.
 *
 * This is the ONLY large buffer the capture path owns. There is no separate
 * snapshot copy: a capture freezes this buffer in place (video_frame_hold) and
 * the stream pauses assembling into it until AOI_Camera_CaptureRelease().
 * Dropping the 640 KB snapshot copy leaves that RAM for the AOI models -
 * inspection does not need new frames while it is decoding and running the NN.
 */
#define VIDEO_JPEG_BUFFER_SIZE         (640U * 1024U)

/* USER1 button on the STM32N6570-DK: PC13, pulled down, so pressed reads high. */
#define VIDEO_BUTTON_PORT              GPIOC
#define VIDEO_BUTTON_PIN               GPIO_PIN_13

/*
 * UVC payload header, UVC 1.5 specification section 2.4.3.3.
 *
 * byte 0 : bHeaderLength (2 when no PTS/SCR, usually 12 with both)
 * byte 1 : bmHeaderInfo
 * rest   : PTS / SCR
 */
#define UVC_HEADER_BIT_FID           0x01U  /* toggles on every new frame */
#define UVC_HEADER_BIT_EOF           0x02U  /* last payload of a frame    */
#define UVC_HEADER_BIT_ERR           0x40U  /* camera flagged an error    */
#define UVC_HEADER_MIN_LENGTH           2U

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN PV */

extern UX_HOST_CLASS_VIDEO *video;
extern TX_SEMAPHORE video_transfer_semaphore;

video_streaming_stateTypeDef video_streaming_state;

ULONG max_payload_size = 0U;

/*
 * The JPEG assembly buffer is statically placed in AXISRAM1 (.capture_bss).
 * That section is NOLOAD and outside _sbss.._ebss, so it is never cleared by
 * the startup code and must be written before it is read.
 */
/* The ",\"aw\",%nobits" suffix keeps the section uninitialised. Without it GCC
   emits .capture_bss as PROGBITS and this object file carries the whole buffer
   as zeros on disk, even though the linker script discards them via NOLOAD. */
static UCHAR video_jpeg_buffer[VIDEO_JPEG_BUFFER_SIZE]
    __attribute__((section(".capture_bss,\"aw\",%nobits //"), aligned(32)));

UCHAR *image_buffer = video_jpeg_buffer;

static volatile UINT  video_capture_request = 0U;  /* capture asked for        */
static volatile UINT  video_snapshot_ready  = 0U;  /* frame frozen, not yet    */
static ULONG          video_snapshot_size   = 0U;  /* released by the consumer */
/* While set, image_buffer holds a frozen capture: video_payload_process drops
   incoming payloads instead of assembling, so the frame stays intact until
   AOI_Camera_CaptureRelease(). Set by video_frame_finalize(), cleared by the
   consumer. Volatile: written by the video thread, read in the same thread and
   checked from the API calls. */
static volatile UINT  video_frame_hold      = 0U;

/* Mode actually streaming, published through AOI_Camera_GetActiveMode(). */
static ULONG video_active_width  = 0U;
static ULONG video_active_height = 0U;

/* Cumulative, unlike the stat_* counters which reset every STAT line. */
static ULONG total_frames_truncated = 0U;
static ULONG total_frames_holed     = 0U;

/* Size of the frame currently being assembled. */
static ULONG image_buffer_size = 0U;

/* Latest completed frame, for the consumer. */
ULONG        video_frame_size  = 0U;
volatile UINT video_frame_ready = 0U;

ULONG image_number = 0U;

/* USB payload buffers, allocated from the USBX cache-safe pool.
   video_payload_count is how many the pool actually gave us. */
static UCHAR *video_payload_buffers[VIDEO_PAYLOAD_BUFFER_MAX];
static ULONG video_payload_count = 0U;

/*
 * Single-producer (USB callback) / single-consumer (video thread) ring.
 * head is written only by the callback, tail only by the thread.
 */
static video_payload_record_t video_ring[VIDEO_RING_SIZE];
static volatile ULONG video_ring_head = 0U;
static volatile ULONG video_ring_tail = 0U;
static volatile ULONG video_ring_dropped = 0U;

/*
 * Capture modes, in order of preference. Not a negotiation ladder: each entry
 * is tried once; the next is used only if the camera will not commit or cannot
 * sustain the current one. The frame index is looked up from the descriptors
 * at runtime (camera-firmware specific); the resolution is fixed.
 *
 * Verified on hardware 2026-08-29 (HY-6110 -> STM32N6570-DK, SRAM build):
 *   1920x1080 WORKS. It commits at the camera's only interval (166666 = 60 fps),
 *   holes for the first ~4 s while the pipeline settles, then streams clean:
 *   host-side hole=0, ~10 complete frames/s, ~52 KB/frame. The camera's bridge
 *   still truncates ~2/3 of frames (cutEOI), but the integrity check drops
 *   those and ~10 whole 1080p frames/s reach the app - plenty for one-shot AOI.
 *   720p is the fallback if 1080p ever fails to settle within
 *   VIDEO_NO_FRAME_TIMEOUT_MS.
 *
 * force_interval (dwFrameInterval, 100 ns units; 0 = camera's advertised
 * slowest). A non-zero value asks for a slower rate than advertised - the
 * HY-6110 HARD-REJECTS that at PROBE (UX status 0x92), so keep it 0 here; it is
 * left as a hook for a camera that does honour out-of-range intervals.
 */
static const struct
{
  ULONG width;
  ULONG height;
  ULONG force_interval;
} video_capture_modes[] =
{
#ifdef AOI_LCD_PREVIEW
  /* LCD preview build: stream what the 800x480 panel can actually show.
     1280x720 is 16:9 like the sensor (640x480 is the camera's own 4:3 crop),
     and the smallest 16:9 mode that is not below the panel resolution. It is
     scaled to fill every panel pixel (aoi_lcd.c, lcd_present_scaled). 640x480
     and 320x240 are fallbacks only (centred, with borders). A 1920x1080 frame
     for inspection is taken separately on USER1 (video_hires_poll), not from
     this table. */
  { 1280U,  720U, 0U },
  {  640U,  480U, 0U },
  {  320U,  240U, 0U },
#else
  { 1920U, 1080U, 0U },  /* primary - verified working                    */
  { 1280U,  720U, 0U },  /* fallback if 1080p will not commit or settle    */
#endif
};
#define VIDEO_CAPTURE_MODE_COUNT \
  (sizeof(video_capture_modes) / sizeof(video_capture_modes[0]))

/* Which entry of video_capture_modes we are currently on. */
static ULONG video_capture_mode_index = 0U;

/*
 * Buffers currently handed to USBX. If this ever reaches zero the endpoint has
 * nothing to receive into and the camera's data for those microframes is gone,
 * which puts a hole in the middle of the frame being assembled. UVC payloads
 * carry no sequence number, so this counter is the only way to know a hole
 * happened: a JPEG with a hole still starts with SOI and ends with EOI and
 * would otherwise be accepted as a good image.
 */
static volatile LONG video_inflight = 0;
static volatile UINT video_queue_starved = 0U;

/* Buffers USBX has not accepted back yet, retried on the next drain. */
static UCHAR *video_pending[VIDEO_PAYLOAD_BUFFER_MAX];
static ULONG  video_pending_count = 0U;

/* Set as soon as the current mode delivers a non-empty payload, and as soon as
   it delivers one complete frame. Both are needed: data alone does not prove
   the mode is usable. */
static UINT  video_stream_data_seen  = 0U;
static UINT  video_stream_frame_seen = 0U;
static ULONG video_stream_start_time = 0U;
static ULONG video_last_frame_time   = 0U;

/* 'q' over UART: stop the stream and park at alt 0. The HY-6110's bridge wedges
   (control endpoint STALLs every PROBE afterwards) if the MCU is reset while it
   is mid-stream, so a scripted test sends 'q' to quiesce it before reflashing. */
static volatile UINT video_quiesce_req = 0U;
static UINT           video_quiesced   = 0U;

/* Power-cycling CN18's VBUS is the firmware's way out of a camera that
   enumerates but never streams - the state the HY-6110's bridge lands in after
   the MCU is reset underneath it. Requested by 'v' on the console, or on its
   own after VIDEO_VBUS_RECOVER_ROUNDS capture modes in a row have produced no
   payload at all. */
#define VIDEO_VBUS_OFF_MS            1200U   /* first try; doubles after that */
#define VIDEO_VBUS_OFF_MAX_MS        9600U
#define VIDEO_VBUS_RECOVER_ROUNDS    3U
#define VIDEO_VBUS_RECOVER_TRIES     4U
static volatile UINT video_vbus_cycle_req  = 0U;
static ULONG          video_no_data_rounds = 0U;
/* How long the last cycle held VBUS down. A human unplugs for several seconds
   and that always revived this camera; 1.2 s re-enumerates it but leaves the
   bridge's video pipeline dead, so each failed attempt waits twice as long. */
static ULONG          video_vbus_off_ms    = VIDEO_VBUS_OFF_MS;
/* Bounded: this camera is self-powered from its own 12 V supply, so taking the
   bus VBUS away does not reset its bridge firmware. Once every UVC
   frame_parameters_set STALLs with status 0x92 the only cure found is a human
   unplugging CN18 and power-cycling that 12 V. Say so instead of cycling for
   ever - 'v' on the console re-arms it. */
static ULONG          video_vbus_tries     = 0U;

/* Frame assembly state. */
static UINT video_frame_active = 0U;
static UINT video_frame_fid    = 0U;
static UINT video_frame_error  = 0U;

/*
 * Streaming health counters, reported once per VIDEO_STAT_INTERVAL_MS and
 * then cleared. Reset on every VIDEO_START.
 */
static ULONG stat_payloads      = 0U;  /* payloads completed              */
static ULONG stat_payloads_data = 0U;  /* payloads carrying >= 1 byte     */
static ULONG stat_bytes         = 0U;  /* JPEG bytes appended             */
static ULONG stat_errors        = 0U;  /* failed / malformed payloads     */
static ULONG stat_frames        = 0U;  /* frames completed                */
static ULONG stat_discarded_eoi = 0U;  /* truncated: payloads went missing*/
static ULONG stat_discarded_soi = 0U;  /* started mid-frame               */
static ULONG stat_discarded_error = 0U;/* transport error during the frame*/
static ULONG stat_discarded_hole = 0U; /* queue ran dry: hole mid-frame    */
static ULONG stat_requeue_deferred = 0U;/* USBX array momentarily full     */
static ULONG stat_frame_bytes_max = 0U;/* largest complete frame seen     */
static ULONG stat_jpeg_width    = 0U;  /* size encoded in the JPEG itself */
static ULONG stat_jpeg_height   = 0U;
static ULONG stat_eof_payloads  = 0U;  /* payloads with the UVC EOF bit set*/
static ULONG stat_short_payloads = 0U; /* payloads shorter than a full one */

/* DIAG: which bottleneck is real? Printed once per STAT interval.
   end_len buckets the length of the payload that closed each frame, split
   into frames that passed vs frames rejected for a missing EOI. If the host
   were dropping the second transaction of a high-bandwidth microframe, the
   rejected frames would pile up in the >1024 buckets. */
static ULONG video_last_end_len     = 0U;
static ULONG video_prev_payload_len = 0U;
static ULONG diag_good_le1024 = 0U, diag_good_gt1024 = 0U, diag_good_eq2048 = 0U;
static ULONG diag_cut_le1024  = 0U, diag_cut_gt1024  = 0U, diag_cut_eq2048  = 0U;
static ULONG diag_end_fid     = 0U;
/* For frames rejected as cutEOI: is an EOI present near the end with extra
   bytes after it (trailing padding - frame actually complete), or absent? */
static ULONG diag_cut_eoi_inside = 0U, diag_cut_eoi_absent = 0U;
static ULONG diag_cut_trail_sum  = 0U, diag_cut_trail_max  = 0U;
static ULONG stat_eoi_trimmed    = 0U;  /* frames rescued by trimming EOI padding */
/* LCD decode attempts / timeouts, indexed by how many bytes the frame had to
   be padded to reach the codec's 4-byte input boundary (0..3). */
static ULONG diag_lcd_try_pad[4] = { 0U, 0U, 0U, 0U };
static ULONG diag_lcd_to_pad[4]  = { 0U, 0U, 0U, 0U };
static volatile LONG diag_inflight_min = 0x7FFFFFFF;
static ULONG diag_show_ms_sum = 0U, diag_show_ms_max = 0U, diag_show_n = 0U;

static VOID diag_bucket(ULONG len, ULONG *le1024, ULONG *gt1024, ULONG *eq2048)
{
  if (len >= 2048U)
  {
    (*eq2048)++;
  }
  else if (len > 1024U)
  {
    (*gt1024)++;
  }
  else
  {
    (*le1024)++;
  }
}
static ULONG stat_report_time   = 0U;  /* tx_time_get() of last report    */

#ifdef AOI_LCD_PREVIEW
/*
 * USER1 capture (preview build). The preview streams 1280x720, so a press
 * switches the camera to 1920x1080 just long enough to land one whole frame,
 * decodes it into RGB888 at AOI_CAPTURE_RGB888_ADDR (PSRAM) and switches back.
 */
#define VIDEO_HIRES_WIDTH          1920U
#define VIDEO_HIRES_HEIGHT         1080U
/* 1080p has needed 10-20 s after a mode change before whole frames flow. */
#define VIDEO_HIRES_TIMEOUT_MS     30000U
#define VIDEO_HIRES_DECODE_TRIES   5U

static volatile UINT video_hires_request  = 0U;
static UINT          video_hires_active   = 0U;
static uint32_t      video_hires_t_press  = 0U;   /* HAL ms: request accepted   */
static uint32_t      video_hires_t_stream = 0U;   /* ... 1080p streaming started */
static ULONG         video_hires_deadline = 0U;
static ULONG         video_hires_start    = 0U;
static UINT          video_hires_tries    = 0U;

/* Result of the last USER1 capture - logged, and readable over SWD. */
volatile ULONG aoi_capture_count      = 0U;
volatile ULONG aoi_capture_width      = 0U;
volatile ULONG aoi_capture_height     = 0U;
volatile ULONG aoi_capture_jpeg_bytes = 0U;
/* Phase 4: every capture attempt that ENDS (saved, failed, timed out, camera
   gone, decoder not ready) bumps this, and aoi_capture_last_ok says how it
   ended. The AOI thread waits on it, so a failure is reported at once instead
   of after the AOI side's own timeout (the first board test waited 30 s for
   a capture that had given up after 0.65 s). */
volatile ULONG aoi_capture_attempts   = 0U;
volatile UINT  aoi_capture_last_ok    = 0U;
/* 'c' on the console: a USER1 press the AOI thread picks up (see
   video_uart_trigger_poll). Monotonic, so a missed poll is never a lost
   press - the AOI thread compares it against the count it last acted on. */
volatile ULONG aoi_uart_press         = 0U;
/* Field of view override from the console. 0 = automatic (aoi_solve decides
   from the dummy pads and the printed mark, the default), '1'/'2' force FOV 1
   (pads 1..21) / FOV 2 (33..53) for when the automatic call is wrong or
   undecided, '0' goes back to automatic. */
volatile ULONG aoi_uart_fov           = 0U;

/*
 * Preview thread. Decoding and scaling a 720p frame to the full panel takes
 * tens of ms, while this (video) thread must recycle the USB payload buffers
 * every ~4.75 ms. So the preview runs in its own lower-priority thread on a
 * private copy of the JPEG (AOI_LCD_JPEG_COPY_ADDR), and the video thread
 * keeps assembling frames meanwhile.
 */
#define VIDEO_PREVIEW_THREAD_PRIO  31U   /* below the video thread (30) */
#define VIDEO_PREVIEW_PERIOD_MS    40U   /* ~25 fps ceiling             */
static TX_THREAD      video_preview_thread;
static UCHAR          video_preview_stack[8192] __attribute__((aligned(8)));
static TX_SEMAPHORE   video_preview_sem;
static volatile UINT  video_preview_busy      = 1U;  /* 1 until the thread exists  */
static volatile ULONG video_preview_len       = 0U;
static volatile ULONG video_preview_pad       = 0U;
static ULONG          video_preview_last_tick = 0U;
static volatile int   video_preview_init_rc   = 1;   /* 1 = LCD not brought up yet */
static volatile int   video_preview_last_err  = 0;
static volatile ULONG video_preview_err_n     = 0U;
#endif

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN PFP */

static VOID video_streaming_endpoints_dump(
    UX_HOST_CLASS_VIDEO *video_instance);

static VOID video_transfer_sync_reset(VOID);

static ULONG video_select_slowest_frame_interval(
    const UX_HOST_CLASS_VIDEO_PARAMETER_FRAME_DATA *frame_parameter);

static UINT video_mjpeg_frame_find(
    UX_HOST_CLASS_VIDEO *video_instance,
    ULONG width,
    ULONG height,
    ULONG *format_index,
    ULONG *frame_index,
    ULONG *interval);

static UINT video_commit_state_get(
    UX_HOST_CLASS_VIDEO *video_instance,
    video_commit_t *committed);

static UINT video_mode_select(
    UX_HOST_CLASS_VIDEO *video_instance,
    video_mode_t *chosen);

static VOID video_still_capability_dump(UX_HOST_CLASS_VIDEO *video_instance);

static UINT video_payload_buffers_allocate(ULONG payload_size);
static VOID video_payload_buffers_release(VOID);

static VOID video_frame_start(UINT fid);
static VOID video_jpeg_dimensions_get(const UCHAR *jpeg, ULONG length,
                                      ULONG *width, ULONG *height);
static VOID video_jpeg_encoder_report(const UCHAR *jpeg, ULONG length);
static UINT video_buffers_requeue(UCHAR **buffers, ULONG count);
static VOID video_frame_finalize(VOID);
static VOID video_payload_process(const video_payload_record_t *record);
static VOID video_capture_state_reset(VOID);

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

#ifdef AOI_LCD_PREVIEW
/**
  * @brief  Make a JPEG end on a 4-byte boundary for the HW codec.
  * @note   HAL_JPEG_Decode_DMA rounds the input length DOWN to a multiple of 4,
  *         so a frame whose EOI padding was trimmed would lose its FF D9 and
  *         the codec would wait for input until the timeout. Zero bytes after
  *         the EOI still hung every other decode; growing the marker with 0xFF
  *         fill bytes (legal before any JPEG marker: FF D9 -> FF FF .. FF D9)
  *         ends the stream exactly on the boundary, like the frames that always
  *         decoded cleanly. Up to 3 bytes past @p len are written.
  * @retval padded length, or 0 if it would not fit in @p cap.
  */
static ULONG video_jpeg_pad4(UCHAR *buf, ULONG len, ULONG cap)
{
  ULONG dec_len = (len + 3U) & ~3UL;

  if (dec_len > cap)
  {
    return 0U;
  }

  if ((dec_len != len) && (len >= 2U) &&
      (buf[len - 2U] == 0xFFU) && (buf[len - 1U] == 0xD9U))
  {
    ULONG i;

    for (i = len - 1U; i < (dec_len - 1U); i++)
    {
      buf[i] = 0xFFU;
    }
    buf[dec_len - 1U] = 0xD9U;
  }
  else
  {
    while (len < dec_len)
    {
      buf[len++] = 0x00U;
    }
  }

  return dec_len;
}


/**
  * @brief  Hand the frame just completed in image_buffer to the preview thread.
  * @note   Runs inside video_frame_finalize() in the video thread. Copies the
  *         JPEG (tens of KB into internal RAM, well under a millisecond) only
  *         when the preview thread is idle and a preview is due, so the USB
  *         path never waits on the LCD.
  */
static VOID video_preview_offer(VOID)
{
  ULONG now = tx_time_get();
  ULONG len = image_buffer_size;
  ULONG dec_len;

  if ((video_preview_busy != 0U) || (video_hires_active != 0U) ||
      (video_frame_hold != 0U) ||
      ((now - video_preview_last_tick) < MS_TO_TICK(VIDEO_PREVIEW_PERIOD_MS)) ||
      (((len + 3U) & ~3UL) > AOI_LCD_JPEG_COPY_CAP))
  {
    return;
  }

  ux_utility_memory_copy(AOI_LCD_JPEG_COPY_ADDR, image_buffer, len);
  dec_len = video_jpeg_pad4(AOI_LCD_JPEG_COPY_ADDR, len, AOI_LCD_JPEG_COPY_CAP);

  video_preview_pad       = dec_len - len;
  video_preview_len       = dec_len;
  video_preview_last_tick = now;
  video_preview_busy      = 1U;
  diag_lcd_try_pad[video_preview_pad & 3U]++;

  (void)tx_semaphore_put(&video_preview_sem);
}


/**
  * @brief  LCD preview thread: decode + show whatever video_preview_offer()
  *         copied, then go idle for the next one.
  */
static VOID video_preview_thread_entry(ULONG thread_input)
{
  UX_PARAMETER_NOT_USED(thread_input);

  while (1)
  {
    (void)tx_semaphore_get(&video_preview_sem, TX_WAIT_FOREVER);

    /* Panel bring-up on the first frame, not at boot: doing it before the
       camera enumerated delayed enumeration enough to miss the camera. */
    if (video_preview_init_rc == 1)
    {
      video_preview_init_rc = AOI_Lcd_Init();
    }

    if (AOI_Lcd_Ready())
    {
      uint32_t c0 = DWT->CYCCNT;
      int      rc = AOI_Lcd_ShowJpeg(AOI_LCD_JPEG_COPY_ADDR, (uint32_t)video_preview_len);
      ULONG    ms = (ULONG)(((uint64_t)(uint32_t)(DWT->CYCCNT - c0) * 1000ULL) /
                            (uint64_t)SystemCoreClock);

      diag_show_ms_sum += ms;
      diag_show_n++;
      if (ms > diag_show_ms_max)
      {
        diag_show_ms_max = ms;
      }

      if (rc == -9)
      {
        diag_lcd_to_pad[video_preview_pad & 3U]++;
      }
      if (rc < 0)
      {
        /* Printed by the video thread with the STAT lines: two threads writing
           the UART at once would interleave the log. */
        video_preview_last_err = rc;
        video_preview_err_n++;
      }
    }

    video_preview_busy = 0U;
  }
}


/**
  * @brief  Leave the temporary 1080p capture mode and restart the preview mode.
  */
static VOID video_hires_leave(const CHAR *why, UINT ok)
{
  aoi_capture_last_ok = ok;
  aoi_capture_attempts++;

  USBH_UsrLog("CAPTURE %s after %lu ms; back to the preview mode", why,
              (unsigned long)(((tx_time_get() - video_hires_start) * 1000U) /
                              UX_PERIODIC_RATE));

  video_capture_request = 0U;
  if ((video_snapshot_ready != 0U) || (video_frame_hold != 0U))
  {
    AOI_Camera_CaptureRelease();
  }

  if ((video != UX_NULL) &&
      (video->ux_host_class_video_state == UX_HOST_CLASS_INSTANCE_LIVE) &&
      (video_streaming_state == VIDEO_READ))
  {
    _ux_host_class_video_stop(video);
  }
  video_payload_buffers_release();

  video_hires_active       = 0U;
  video_capture_mode_index = 0U;
  video_streaming_state    = VIDEO_IDLE;
}


/**
  * @brief  USER1 capture state machine, polled from the video thread loop.
  * @note   Press -> stop the preview stream, commit 1920x1080, freeze the first
  *         whole frame (the existing snapshot hold), decode it to RGB888 in
  *         PSRAM, then drop back to the preview mode. A truncated frame is
  *         retried on the next whole one.
  */
static VOID video_hires_poll(VOID)
{
  if ((video == UX_NULL) ||
      (video->ux_host_class_video_state != UX_HOST_CLASS_INSTANCE_LIVE))
  {
    if (video_hires_active != 0U)
    {
      aoi_capture_last_ok = 0U;   /* an attempt was in flight: it ended here */
      aoi_capture_attempts++;
      /* video_capture_state_reset() keeps a pending capture request across a
         reconnect on purpose, but this one belonged to the abandoned 1080p
         attempt: left set, it froze the first preview frame after the camera
         came back and nobody was there to release it. */
      video_capture_request = 0U;
    }
    video_hires_active = 0U;   /* camera gone: the no-device path resets the rest */
    return;
  }

  if ((video_hires_request != 0U) && (video_hires_active == 0U))
  {
    if (video_streaming_state != VIDEO_READ)
    {
      return;                  /* keep the request until the camera streams */
    }
    video_hires_request = 0U;

    if (!AOI_Lcd_Ready())
    {
      USBH_ErrLog("CAPTURE ignored: JPEG decoder not up yet (no preview frame shown)");
      aoi_capture_last_ok = 0U;
      aoi_capture_attempts++;
      return;
    }

    USBH_UsrLog("CAPTURE: switching camera to %lux%lu for one frame...",
                (unsigned long)VIDEO_HIRES_WIDTH, (unsigned long)VIDEO_HIRES_HEIGHT);

    _ux_host_class_video_stop(video);
    video_payload_buffers_release();

    video_hires_active    = 1U;
    video_hires_tries     = 0U;
    video_hires_t_press   = HAL_GetTick();   /* ms marks for the capture budget */
    video_hires_t_stream  = 0U;
    video_hires_start     = tx_time_get();
    video_hires_deadline  = video_hires_start + MS_TO_TICK(VIDEO_HIRES_TIMEOUT_MS);
    video_capture_request = 1U;   /* video_frame_finalize freezes the first whole frame */
    video_streaming_state = VIDEO_IDLE;
    return;
  }

  if (video_hires_active == 0U)
  {
    return;
  }

  if (video_snapshot_ready != 0U)
  {
    ULONG    jpeg_len = video_snapshot_size;
    ULONG    dec_len  = video_jpeg_pad4(image_buffer, jpeg_len, VIDEO_JPEG_BUFFER_SIZE);
    uint32_t w = 0U, h = 0U;
    uint32_t t_frame = HAL_GetTick();
    uint32_t c0 = DWT->CYCCNT;
    int      rc = (dec_len != 0U) ?
                  AOI_Lcd_JpegToRgb888(image_buffer, dec_len, AOI_CAPTURE_RGB888_ADDR,
                                       AOI_CAPTURE_RGB888_CAP, &w, &h) : -30;
    ULONG    ms = (ULONG)(((uint64_t)(uint32_t)(DWT->CYCCNT - c0) * 1000ULL) /
                          (uint64_t)SystemCoreClock);

    if (rc == 0)
    {
      aoi_capture_count++;
      aoi_capture_width      = w;
      aoi_capture_height     = h;
      aoi_capture_jpeg_bytes = jpeg_len;

      USBH_UsrLog("CAPTURE saved %lux%lu RGB888 (R,G,B) at 0x%08lX, %lu bytes; "
                  "jpeg %lu B, decode+convert %lu ms, capture #%lu",
                  (unsigned long)w, (unsigned long)h,
                  (unsigned long)(uintptr_t)AOI_CAPTURE_RGB888_ADDR,
                  (unsigned long)(w * h * 3U), (unsigned long)jpeg_len,
                  (unsigned long)ms, (unsigned long)aoi_capture_count);
      /* Where the capture's half second goes: switching the camera to 1080p
         (SET_INTERFACE alt 0, PROBE/COMMIT, alt 1, channel start), then the
         camera's own latency until a whole frame arrives, then the decode. */
      USBH_UsrLog("     capture budget: mode switch %lu ms + wait for a whole "
                  "frame %lu ms + decode %lu ms",
                  (unsigned long)(video_hires_t_stream - video_hires_t_press),
                  (unsigned long)(t_frame - video_hires_t_stream),
                  (unsigned long)ms);
      video_hires_leave("done", 1U);
    }
    else
    {
      video_hires_tries++;
      USBH_ErrLog("CAPTURE decode failed rc=%d (jpeg %lu B), attempt %u of %u",
                  rc, (unsigned long)jpeg_len, video_hires_tries,
                  (unsigned)VIDEO_HIRES_DECODE_TRIES);

      if (video_hires_tries >= VIDEO_HIRES_DECODE_TRIES)
      {
        video_hires_leave("failed", 0U);
      }
      else
      {
        AOI_Camera_CaptureRelease();
        video_capture_request = 1U;   /* take the next whole frame */
      }
    }
    return;
  }

  if ((LONG)(tx_time_get() - video_hires_deadline) >= 0)
  {
    video_hires_leave("timed out waiting for a whole 1080p frame", 0U);
  }
}


/* --- public capture API (Phase 4) ----------------------------------------
   The AOI inspection thread drives the capture; everything above stays private
   to the camera path. The handshake is deliberately poll-based rather than a
   semaphore: the AOI thread has nothing else to do while it waits, a capture
   takes ~0.5 s, and a counter that only ever increases cannot deadlock if a
   capture is abandoned (the camera is unplugged, the bridge wedges) - the
   caller just times out and tries again. */

/**
  * @brief  Ask for one 1920x1080 frame, decoded to RGB888 in PSRAM.
  * @retval 0 accepted, 1 a capture is already running, 2 camera not streaming.
  * @note   Non-blocking. Watch AOI_Camera_HiresCount() for completion.
  */
UINT AOI_Camera_RequestHires(VOID)
{
  if ((video == UX_NULL) ||
      (video->ux_host_class_video_state != UX_HOST_CLASS_INSTANCE_LIVE))
  {
    return 2U;
  }
  if ((video_hires_active != 0U) || (video_hires_request != 0U))
  {
    return 1U;
  }

  video_hires_request = 1U;
  return 0U;
}

/**
  * @brief  Withdraw a request that has not started yet.
  * @note   A request waits for the camera to stream. The AOI thread gives up
  *         after its own timeout, and a request left behind would fire a
  *         capture nobody waits for once the camera recovers - and refuse
  *         every press in the meantime as "already running". A capture that
  *         has already started is left to finish or time out on its own.
  * @retval 0 nothing pending any more, 1 a capture is running.
  */
UINT AOI_Camera_CancelHires(VOID)
{
  video_hires_request = 0U;
  return (video_hires_active != 0U) ? 1U : 0U;
}

/**
  * @brief  Number of successful captures since boot. Sample it before
  *         requesting; when it changes, the frame is ready.
  */
ULONG AOI_Camera_HiresCount(VOID)
{
  return aoi_capture_count;
}

/** @brief Capture attempts that have ended, successfully or not. */
ULONG AOI_Camera_HiresAttempts(VOID)
{
  return aoi_capture_attempts;
}

/** @brief 1 if the most recent ended attempt saved a frame, else 0. */
UINT AOI_Camera_HiresLastOk(VOID)
{
  return aoi_capture_last_ok;
}

/** @brief Virtual USER1 presses received on the console ('c'), since boot. */
ULONG AOI_Camera_UartPress(VOID)
{
  return aoi_uart_press;
}

/** @brief Console field-of-view override: 0 = automatic, 1 / 2 = forced. */
ULONG AOI_Camera_UartFov(VOID)
{
  return aoi_uart_fov;
}

/** @brief Non-zero while a capture is pending or running. */
UINT AOI_Camera_HiresBusy(VOID)
{
  return ((video_hires_active != 0U) || (video_hires_request != 0U)) ? 1U : 0U;
}

/**
  * @brief  The decoded frame: 1920x1080 RGB888 (R,G,B), row-major, in PSRAM.
  * @param  width,height  filled with the decoded size (may be NULL)
  * @retval The buffer, or NULL if no capture has ever succeeded.
  */
uint8_t *AOI_Camera_HiresFrame(ULONG *width, ULONG *height)
{
  if (aoi_capture_count == 0U)
  {
    return NULL;
  }
  if (width != NULL)
  {
    *width = aoi_capture_width;
  }
  if (height != NULL)
  {
    *height = aoi_capture_height;
  }
  return AOI_CAPTURE_RGB888_ADDR;
}
#endif /* AOI_LCD_PREVIEW */


/**
  * @brief  Drain stale semaphore tokens from the previous USB session.
  * @retval none
  */
static VOID video_transfer_sync_reset(VOID)
{
  while (tx_semaphore_get(&video_transfer_semaphore,
                          TX_NO_WAIT) == TX_SUCCESS)
  {
    /*
     * Remove old semaphore tokens.
     */
  }
}


/**
  * @brief  Select the slowest UVC interval advertised by a frame descriptor.
  * @note   UVC intervals are dwFrameInterval fields in 100 ns units.  A larger
  *         value means a lower frame rate. Inspection needs one good frame, not
  *         a high rate, so the slowest interval is chosen: it gives the camera
  *         the most time to encode each frame and keeps the endpoint load low.
  */
static ULONG video_select_slowest_frame_interval(
    const UX_HOST_CLASS_VIDEO_PARAMETER_FRAME_DATA *frame_parameter)
{
  ULONG interval = 0U;
  ULONG index;

  if ((frame_parameter == UX_NULL) ||
      (frame_parameter->ux_host_class_video_parameter_frame_intervals == UX_NULL))
  {
    return 0U;
  }

  if (frame_parameter->ux_host_class_video_parameter_frame_interval_type == 0U)
  {
    /* Continuous range: { dwMin, dwMax, dwStep }, 4 bytes each. */
    interval = ux_utility_long_get(
        frame_parameter->ux_host_class_video_parameter_frame_intervals + 4U);
  }
  else
  {
    for (index = 0U;
         index < frame_parameter->ux_host_class_video_parameter_frame_interval_type;
         index++)
    {
      ULONG candidate = ux_utility_long_get(
          frame_parameter->ux_host_class_video_parameter_frame_intervals +
          (index * 4U));

      if (candidate > interval)
      {
        interval = candidate;
      }
    }
  }

  return interval;
}


/**
  * @brief  Find the MJPEG format/frame index for an exact WxH.
  *
  * @param  width, height   resolution to match
  * @param  format_index    [out] UVC format index of the MJPEG format
  * @param  frame_index     [out] UVC frame index of the matching frame
  * @param  interval        [out] slowest dwFrameInterval that frame offers
  * @retval UX_SUCCESS when an exact match was found.
  *
  * @note   Also logs every MJPEG frame the camera advertises, once, so the UART
  *         log still shows the full menu even though only one mode is used.
  */
static UINT video_mjpeg_frame_find(UX_HOST_CLASS_VIDEO *video_instance,
                                   ULONG width,
                                   ULONG height,
                                   ULONG *format_index,
                                   ULONG *frame_index,
                                   ULONG *interval)
{
  UX_HOST_CLASS_VIDEO_PARAMETER_FORMAT_DATA format_data;
  UX_HOST_CLASS_VIDEO_PARAMETER_FRAME_DATA frame_data;

  UX_HOST_CLASS_VIDEO_PARAMETER_FORMAT_DATA *format_parameter = &format_data;
  UX_HOST_CLASS_VIDEO_PARAMETER_FRAME_DATA *frame_parameter = &frame_data;

  UINT status;
  ULONG fmt;
  ULONG frm;
  UINT found = 0U;

  if ((video_instance == UX_NULL) || (format_index == UX_NULL) ||
      (frame_index == UX_NULL) || (interval == UX_NULL))
  {
    return UX_INVALID_PARAMETER;
  }

  for (fmt = 1U;
       fmt <= video_instance->ux_host_class_video_number_formats;
       fmt++)
  {
    ux_utility_memory_set(format_parameter, 0, sizeof(*format_parameter));
    format_parameter->ux_host_class_video_parameter_format_requested = fmt;

    status = _ux_host_class_video_format_data_get(video_instance, format_parameter);
    if (status != UX_SUCCESS)
    {
      USBH_ErrLog("format_data_get failed: status=0x%02X index=%lu",
                  status, (unsigned long)fmt);
      continue;
    }

    USBH_UsrLog("UVC format=%lu subtype=0x%02lX frames=%lu",
                (unsigned long)fmt,
                (unsigned long)format_parameter->ux_host_class_video_parameter_format_subtype,
                (unsigned long)format_parameter->ux_host_class_video_parameter_number_frame_descriptors);

    if (format_parameter->ux_host_class_video_parameter_format_subtype !=
        UX_HOST_CLASS_VIDEO_VS_FORMAT_MJPEG)
    {
      continue;
    }

    for (frm = 1U;
         frm <= format_parameter->ux_host_class_video_parameter_number_frame_descriptors;
         frm++)
    {
      ULONG frame_width;
      ULONG frame_height;
      ULONG slowest;

      ux_utility_memory_set(frame_parameter, 0, sizeof(*frame_parameter));
      frame_parameter->ux_host_class_video_parameter_frame_requested = frm;
      frame_parameter->ux_host_class_video_parameter_frame_subtype =
          UX_HOST_CLASS_VIDEO_VS_FORMAT_MJPEG;

      status = _ux_host_class_video_frame_data_get(video_instance, frame_parameter);
      if (status != UX_SUCCESS)
      {
        USBH_ErrLog("frame_data_get failed: status=0x%02X format=%lu frame=%lu",
                    status, (unsigned long)fmt, (unsigned long)frm);
        continue;
      }

      frame_width  = frame_parameter->ux_host_class_video_parameter_frame_width;
      frame_height = frame_parameter->ux_host_class_video_parameter_frame_height;
      slowest      = video_select_slowest_frame_interval(frame_parameter);

      USBH_UsrLog("UVC MJPEG frame=%lu size=%lux%lu intervals=%lu slowest=%lu%s",
                  (unsigned long)frm,
                  (unsigned long)frame_width,
                  (unsigned long)frame_height,
                  (unsigned long)frame_parameter->ux_host_class_video_parameter_frame_interval_type,
                  (unsigned long)slowest,
                  ((frame_width == width) && (frame_height == height)) ? "  <== target" : "");

      if ((found == 0U) && (frame_width == width) && (frame_height == height) &&
          (slowest != 0U))
      {
        *format_index = fmt;
        *frame_index  = frm;
        *interval     = slowest;
        found = 1U;
        /* Keep looping so the rest of the menu is still logged. */
      }
    }
  }

  return (found != 0U) ? UX_SUCCESS : UX_HOST_CLASS_VIDEO_PARAMETER_ERROR;
}


/* HY-6110 Camera/Input Terminal unit ID (bUnitID from its VC_INPUT_TERMINAL
   descriptor). USBX caches the Processing Unit's ID for us
   (ux_host_class_video_feature_unit_id) but not the terminal's, so this was
   read once from the config descriptor with a debugger and hardcoded, the way
   every other HY-6110 quirk in this file is. Re-dump the descriptor if the
   camera model changes. */
#define VIDEO_CAMERA_TERMINAL_ID   1U

/**
  * @brief  Send one UVC SET_CUR (1-byte value) to the VideoControl interface.
  * @note   Deliberately not _ux_host_class_video_control_value_set(): that
  *         helper always sends 2 bytes and always targets the Processing Unit,
  *         which is wrong both for a Camera Terminal control (AE mode) and for
  *         1-byte Processing Unit controls (UVC defines auto-WB as 1 byte).
  *         Sending the wrong wLength to a camera this fragile invites a STALL.
  */
static UINT video_control_set_cur_u8(UX_HOST_CLASS_VIDEO *video_instance,
                                     UINT entity_id, UINT selector,
                                     UCHAR value)
{
  UX_ENDPOINT *control_endpoint;
  UX_TRANSFER *transfer_request;
  UCHAR *control_buffer;
  UINT status;

  control_endpoint =
      &video_instance->ux_host_class_video_device->ux_device_control_endpoint;
  transfer_request = &control_endpoint->ux_endpoint_transfer_request;

  control_buffer = ux_utility_memory_allocate(UX_SAFE_ALIGN,
                                              UX_CACHE_SAFE_MEMORY, 1U);
  if (control_buffer == UX_NULL)
  {
    return UX_MEMORY_INSUFFICIENT;
  }
  control_buffer[0] = value;

  status = _ux_host_semaphore_get(&video_instance->ux_host_class_video_semaphore,
                                  MS_TO_TICK(1000));
  if (status != UX_SUCCESS)
  {
    ux_utility_memory_free(control_buffer);
    return status;
  }

  transfer_request->ux_transfer_request_data_pointer     = control_buffer;
  transfer_request->ux_transfer_request_requested_length = 1U;
  transfer_request->ux_transfer_request_function         = UX_HOST_CLASS_VIDEO_SET_CUR;
  transfer_request->ux_transfer_request_type             = UX_REQUEST_OUT | UX_REQUEST_TYPE_CLASS |
                                                           UX_REQUEST_TARGET_INTERFACE;
  transfer_request->ux_transfer_request_value            = (ULONG)(selector << 8);
  transfer_request->ux_transfer_request_index            =
      video_instance->ux_host_class_video_control_interface_number |
      (ULONG)(entity_id << 8);

  status = _ux_host_stack_transfer_request(transfer_request);

  _ux_host_semaphore_put(&video_instance->ux_host_class_video_semaphore);

  ux_utility_memory_free(control_buffer);

  return status;
}

/**
  * @brief  Ask the camera to run its own auto exposure and auto white balance.
  * @note   Measured 2026-09-14, same camera, same session: a frame captured
  *         through this board reads mean RGB 67,57,27 (dark, heavily warm)
  *         while one captured through the Windows UVC driver reads 239,235,236
  *         (bright, neutral). The difference is in the raw MJPEG the camera
  *         sends, before any of our decode/AWB - the sensor is simply sitting
  *         at its power-on fixed exposure/WB because nothing ever asked it to
  *         auto-adjust. A PC's UVC driver does this as a matter of course; we
  *         never did. The software white-patch AWB in aoi_lcd.c cannot fix it
  *         (it only scales an already-underexposed frame).
  *         Both controls are advertised by this camera (Camera Terminal
  *         bmControls bit 1 = auto_exposure_mode, Processing Unit bit 12 =
  *         wb_temp_auto). Strictly best-effort: cheap UVC firmware STALLs
  *         requests it dislikes, and streaming must continue regardless, so
  *         this only ever logs.
  */
static void video_enable_auto_controls(UX_HOST_CLASS_VIDEO *video_instance)
{
  UINT status;

  status = video_control_set_cur_u8(
      video_instance,
      VIDEO_CAMERA_TERMINAL_ID,
      UX_HOST_CLASS_VIDEO_CT_AE_MODE_CONTROL,
      0x02U /* UVC AE mode bitmask: 0x02 = Auto Mode */);
  USBH_UsrLog("DBG auto-exposure enable: status=0x%02X", status);

  status = video_control_set_cur_u8(
      video_instance,
      video_instance->ux_host_class_video_feature_unit_id,
      UX_HOST_CLASS_VIDEO_PU_WHITE_BALANCE_TEMPERATURE_AUTO_CONTROL,
      0x01U /* 1 = auto */);
  USBH_UsrLog("DBG auto-white-balance enable: status=0x%02X", status);
}

/**
  * @brief  Read back and log the committed VS_COMMIT_CONTROL state.
  * @note   The control transfers can all report success while the camera has
  *         quietly agreed to something other than what we asked for. This is
  *         the only way to see what it actually accepted.
  */
static UINT video_commit_state_get(UX_HOST_CLASS_VIDEO *video_instance,
                                   video_commit_t *committed)
{
  UX_ENDPOINT *control_endpoint;
  UX_TRANSFER *transfer_request;
  UCHAR *control_buffer;
  UINT status;
  UINT streaming_interface;

  if ((video_instance == UX_NULL) || (committed == UX_NULL) ||
      (video_instance->ux_host_class_video_streaming_interface == UX_NULL))
  {
    return UX_INVALID_PARAMETER;
  }

  control_endpoint =
      &video_instance->ux_host_class_video_device->ux_device_control_endpoint;
  transfer_request = &control_endpoint->ux_endpoint_transfer_request;

  streaming_interface =
      video_instance->ux_host_class_video_streaming_interface
          ->ux_interface_descriptor.bInterfaceNumber;

  control_buffer = ux_utility_memory_allocate(UX_SAFE_ALIGN,
                                              UX_CACHE_SAFE_MEMORY,
                                              UX_HOST_CLASS_VIDEO_PROBE_COMMIT_LENGTH);
  if (control_buffer == UX_NULL)
  {
    return UX_MEMORY_INSUFFICIENT;
  }

  /* Bounded, not UX_WAIT_FOREVER: if anything else is holding the instance
     semaphore this must surface as an error line, not as a silent hang with
     the log stopping mid-startup. */
  status = _ux_host_semaphore_get(&video_instance->ux_host_class_video_semaphore,
                                  MS_TO_TICK(1000));
  if (status != UX_SUCCESS)
  {
    USBH_ErrLog("COMMIT read-back: video semaphore busy, status=0x%02X", status);

    ux_utility_memory_free(control_buffer);

    return status;
  }

  transfer_request->ux_transfer_request_data_pointer     = control_buffer;
  transfer_request->ux_transfer_request_requested_length = UX_HOST_CLASS_VIDEO_PROBE_COMMIT_LENGTH;
  transfer_request->ux_transfer_request_function         = UX_HOST_CLASS_VIDEO_GET_CUR;
  transfer_request->ux_transfer_request_type             = UX_REQUEST_IN | UX_REQUEST_TYPE_CLASS |
                                                           UX_REQUEST_TARGET_INTERFACE;
  transfer_request->ux_transfer_request_value            = UX_HOST_CLASS_VIDEO_VS_COMMIT_CONTROL << 8;
  transfer_request->ux_transfer_request_index            = streaming_interface;

  status = _ux_host_stack_transfer_request(transfer_request);

  _ux_host_semaphore_put(&video_instance->ux_host_class_video_semaphore);

  if (status == UX_SUCCESS)
  {
    committed->format_index = control_buffer[UX_HOST_CLASS_VIDEO_PROBE_COMMIT_FORMAT_INDEX];
    committed->frame_index  = control_buffer[UX_HOST_CLASS_VIDEO_PROBE_COMMIT_FRAME_INDEX];

    committed->interval = ux_utility_long_get(
        control_buffer + UX_HOST_CLASS_VIDEO_PROBE_COMMIT_FRAME_INTERVAL);

    committed->max_video_frame_size = ux_utility_long_get(
        control_buffer + UX_HOST_CLASS_VIDEO_PROBE_COMMIT_MAX_VIDEO_FRAME_SIZE);

    committed->max_payload_size = ux_utility_long_get(
        control_buffer + UX_HOST_CLASS_VIDEO_PROBE_COMMIT_MAX_PAYLOAD_TRANSFER_SIZE);
  }
  else
  {
    USBH_ErrLog("COMMIT read-back failed: status=0x%02X", status);
  }

  ux_utility_memory_free(control_buffer);

  return status;
}


/**
  * @brief  Commit the current entry of video_capture_modes over UVC.
  *
  * @note   No search for "the largest mode that fits": the resolution is fixed
  *         (see the "Target capture configuration" note). This looks up the
  *         frame index for that resolution, sets frame parameters, and reads
  *         the commit back. A camera will accept probe/commit for a mode it
  *         then cannot deliver, so VIDEO_READ still watches for a stream that
  *         produces no complete frame and moves to the next entry.
  */
static UINT video_mode_select(UX_HOST_CLASS_VIDEO *video_instance,
                              video_mode_t *chosen)
{
  video_commit_t committed;

  ULONG width;
  ULONG height;
  ULONG format_index = 0U;
  ULONG frame_index = 0U;
  ULONG interval = 0U;
  ULONG fps;
  ULONG required;
  UINT status;

  UINT hires = 0U;

  if (video_capture_mode_index >= VIDEO_CAPTURE_MODE_COUNT)
  {
    video_capture_mode_index = 0U;
  }

#ifdef AOI_LCD_PREVIEW
  /* USER1 capture in progress: temporary 1080p instead of the preview table. */
  hires = video_hires_active;
#endif

  if (hires != 0U)
  {
#ifdef AOI_LCD_PREVIEW
    width  = VIDEO_HIRES_WIDTH;
    height = VIDEO_HIRES_HEIGHT;
#endif
  }
  else
  {
    width  = video_capture_modes[video_capture_mode_index].width;
    height = video_capture_modes[video_capture_mode_index].height;
  }

  status = video_mjpeg_frame_find(video_instance, width, height,
                                  &format_index, &frame_index, &interval);
  if (status != UX_SUCCESS)
  {
    USBH_ErrLog("Camera does not advertise MJPEG %lux%lu", (unsigned long)width,
                (unsigned long)height);

    return status;
  }

  /* Override with a slower-than-advertised interval when the mode table asks
     for it (see video_capture_modes): more encode time per frame. */
  if ((hires == 0U) &&
      (video_capture_modes[video_capture_mode_index].force_interval != 0U))
  {
    USBH_UsrLog("MODE forcing interval %lu (advertised slowest was %lu)",
                (unsigned long)video_capture_modes[video_capture_mode_index].force_interval,
                (unsigned long)interval);
    interval = video_capture_modes[video_capture_mode_index].force_interval;
  }

  chosen->format_index = format_index;
  chosen->frame_index  = frame_index;
  chosen->width        = width;
  chosen->height       = height;
  chosen->interval     = interval;

  /* Progress markers: probe/commit talks to the camera over the control pipe,
     and a link that fails to complete a control transfer would otherwise stop
     the log dead with no indication of where. */
  USBH_UsrLog("MODE committing MJPEG %lux%lu (entry %lu of %u) format=%lu "
              "frame=%lu interval=%lu, pool free=%lu",
              (unsigned long)width,
              (unsigned long)height,
              (unsigned long)(video_capture_mode_index + 1U),
              (unsigned)VIDEO_CAPTURE_MODE_COUNT,
              (unsigned long)format_index,
              (unsigned long)frame_index,
              (unsigned long)interval,
              (unsigned long)_ux_system->ux_system_memory_byte_pool
                  [UX_MEMORY_BYTE_POOL_CACHE_SAFE]->ux_byte_pool_available);

  status = ux_host_class_video_frame_parameters_set(
      video_instance,
      UX_HOST_CLASS_VIDEO_VS_FORMAT_MJPEG,
      width,
      height,
      interval);

  USBH_UsrLog("MODE frame_parameters_set status=0x%02X", status);

  if (status != UX_SUCCESS)
  {
    USBH_ErrLog("frame_parameters_set failed for %lux%lu: status=0x%02X",
                (unsigned long)width,
                (unsigned long)height,
                status);

    return status;
  }

  if (video_commit_state_get(video_instance, &committed) != UX_SUCCESS)
  {
    /* The COMMIT itself (SET_CUR inside ux_host_class_video_frame_parameters_set
       above) reported success - the camera has the mode. This is only the
       optional GET_CUR read-back, and on this USBX / camera combination it can
       return an invalid class-semaphore status (0x0C) straight after a good
       commit. Do not fail the mode on it: fall back to the values we asked for.
       VIDEO_READ still drops to the next mode if no complete frame arrives. */
    USBH_UsrLog("MODE commit read-back unavailable; assuming requested params");
    committed.format_index         = format_index;
    committed.frame_index          = frame_index;
    committed.interval             = interval;
    committed.max_video_frame_size = (ULONG)width * (ULONG)height * 2U;
    committed.max_payload_size     = VIDEO_USB_BANDWIDTH;
  }

  /* dwFrameInterval is in 100 ns units. */
  fps = (committed.interval != 0U) ? (10000000UL / committed.interval) : 0U;
  required = committed.max_video_frame_size * fps;

  USBH_UsrLog(
      "MODE commit %lux%lu frame=%lu interval=%lu fps=%lu "
      "maxFrame=%lu need=%lu B/s have=%lu B/s",
      (unsigned long)width,
      (unsigned long)height,
      (unsigned long)committed.frame_index,
      (unsigned long)committed.interval,
      (unsigned long)fps,
      (unsigned long)committed.max_video_frame_size,
      (unsigned long)required,
      (unsigned long)VIDEO_ENDPOINT_BYTES_PER_SEC);

  /* The camera can silently commit a different frame than requested. */
  if (committed.frame_index != frame_index)
  {
    USBH_UsrLog("  WARN camera committed frame=%lu, asked for %lu",
                (unsigned long)committed.frame_index,
                (unsigned long)frame_index);
  }

  if (required > VIDEO_ENDPOINT_BYTES_PER_SEC)
  {
    USBH_UsrLog(
        "  note: worst case is over the endpoint budget; trying it anyway "
        "since real MJPEG frames are much smaller");
  }

  if (committed.max_video_frame_size > VIDEO_JPEG_BUFFER_SIZE)
  {
    USBH_UsrLog(
        "  WARN worst-case frame %lu > buffer %lu; oversized frames will be "
        "dropped rather than assembled",
        (unsigned long)committed.max_video_frame_size,
        (unsigned long)VIDEO_JPEG_BUFFER_SIZE);
  }

  return UX_SUCCESS;
}


/**
  * @brief  Allocate the pool of isochronous payload buffers.
  * @param  payload_size size of a single USB payload
  * @retval UX_SUCCESS or UX_MEMORY_INSUFFICIENT
  */
static UINT video_payload_buffers_allocate(ULONG payload_size)
{
  ULONG index;

  video_payload_count = 0U;

  /* Take as many as the pool will give, rather than failing outright: queue
     depth is what protects the stream from thread stalls, so more is better,
     but a short queue still works. */
  for (index = 0U; index < VIDEO_PAYLOAD_BUFFER_MAX; index++)
  {
    video_payload_buffers[index] =
        ux_utility_memory_allocate(UX_SAFE_ALIGN,
                                   UX_CACHE_SAFE_MEMORY,
                                   payload_size);

    if (video_payload_buffers[index] == UX_NULL)
    {
      break;
    }

    ux_utility_memory_set(video_payload_buffers[index], 0, payload_size);

    video_payload_count++;
  }

  if (video_payload_count < VIDEO_PAYLOAD_BUFFER_MIN)
  {
    USBH_ErrLog("only %lu of %u payload buffers available at %lu bytes each",
                (unsigned long)video_payload_count,
                VIDEO_PAYLOAD_BUFFER_MAX,
                (unsigned long)payload_size);

    video_payload_buffers_release();

    return UX_MEMORY_INSUFFICIENT;
  }

  return UX_SUCCESS;
}


/**
  * @brief  Free the isochronous payload buffers.
  * @retval none
  */
static VOID video_payload_buffers_release(VOID)
{
  ULONG index;

  for (index = 0U; index < VIDEO_PAYLOAD_BUFFER_MAX; index++)
  {
    if (video_payload_buffers[index] != UX_NULL)
    {
      ux_utility_memory_free(video_payload_buffers[index]);

      video_payload_buffers[index] = UX_NULL;
    }
  }

  video_payload_count = 0U;
}


/**
  * @brief  Read the encoded image size out of a JPEG's SOF marker.
  *
  * @note   The resolution we committed over UVC is what we *asked* for. This
  *         is what the camera actually encoded, which is the only way to tell
  *         a real 1920x1080 image from a smaller one delivered under a 1080p
  *         commit.
  */
static VOID video_jpeg_dimensions_get(const UCHAR *jpeg, ULONG length,
                                      ULONG *width, ULONG *height)
{
  ULONG offset = 2U;   /* skip SOI */

  *width  = 0U;
  *height = 0U;

  while ((offset + 4U) <= length)
  {
    UINT marker;
    ULONG segment_length;

    if (jpeg[offset] != 0xFFU)
    {
      offset++;
      continue;
    }

    marker = jpeg[offset + 1U];

    /* Padding and standalone markers carry no length field. */
    if ((marker == 0xFFU) || (marker == 0x01U) ||
        ((marker >= 0xD0U) && (marker <= 0xD8U)))
    {
      offset += 2U;
      continue;
    }

    /* Start of scan: entropy-coded data follows, no SOF beyond this point. */
    if (marker == 0xDAU)
    {
      return;
    }

    segment_length = ((ULONG)jpeg[offset + 2U] << 8) | (ULONG)jpeg[offset + 3U];
    if (segment_length < 2U)
    {
      return;
    }

    /* SOFn holds the dimensions. C4/C8/CC are DHT/JPG/DAC, not frame headers. */
    if ((marker >= 0xC0U) && (marker <= 0xCFU) &&
        (marker != 0xC4U) && (marker != 0xC8U) && (marker != 0xCCU))
    {
      if ((offset + 9U) <= length)
      {
        *height = ((ULONG)jpeg[offset + 5U] << 8) | (ULONG)jpeg[offset + 6U];
        *width  = ((ULONG)jpeg[offset + 7U] << 8) | (ULONG)jpeg[offset + 8U];
      }

      return;
    }

    offset += 2U + segment_length;
  }
}


/**
  * @brief  Begin assembling a new frame.
  * @param  fid frame ID bit carried by the first payload of the frame
  * @retval none
  */
static VOID video_frame_start(UINT fid)
{
  video_frame_active = 1U;
  video_frame_fid    = fid;
  video_frame_error  = 0U;
  image_buffer_size  = 0U;
}


/**
  * @brief  Close the frame currently being assembled and publish it if valid.
  * @retval none
  */
static VOID video_frame_finalize(VOID)
{
  if (video_frame_active == 0U)
  {
    return;
  }

  /*
   * Nothing is logged per frame here on purpose.
   *
   * One UART line at 115200 baud takes about 4 ms, which is 34 microframes
   * during which no payload buffer gets re-queued. Logging every discarded
   * frame therefore causes the payload loss that truncates the next frame,
   * and the errors sustain themselves. Counters go out in the STAT line
   * instead, once per second.
   */
  /*
   * A frame assembled while the queue ran dry has a hole somewhere in its
   * entropy-coded data. It still begins with SOI and ends with EOI, so the
   * marker checks below would pass it, but a JPEG decoder loses Huffman sync
   * at the hole and everything after it renders as colour bands and then flat
   * blocks. Reject it here rather than hand out a half-correct image.
   */
  if (video_queue_starved != 0U)
  {
    video_frame_error = 1U;
    stat_discarded_hole++;
    total_frames_holed++;
  }

  video_queue_starved = 0U;

  /*
   * The HY-6110 pads the last payload of a frame out to a 4-byte boundary, so a
   * complete JPEG often ends FF D9 followed by 1-3 filler bytes. Measured over
   * 1488 frames that the plain "last two bytes are FF D9" test rejected as
   * truncated: every one of them had its real EOI 1-3 bytes from the end
   * (trailing avg 2, max 3), none were actually missing data. That test was
   * throwing away ~75% of perfectly good frames. Trim the filler so the frame
   * ends at its EOI. Entropy-coded data can never contain FF D9 (0xFF is
   * always stuffed with 0x00 or a restart marker), so a hit here is genuine.
   */
  if ((video_frame_error == 0U) && (image_buffer_size >= 4U))
  {
    ULONG pad;

    for (pad = 0U; (pad <= 3U) && ((pad + 2U) <= image_buffer_size); pad++)
    {
      ULONG end = image_buffer_size - pad;

      if ((image_buffer[end - 2U] == 0xFFU) && (image_buffer[end - 1U] == 0xD9U))
      {
        if (pad != 0U)
        {
          image_buffer_size = end;
          stat_eoi_trimmed++;
        }
        break;
      }
    }
  }

  if (video_frame_error != 0U)
  {
    stat_discarded_error++;
  }
  else if ((image_buffer_size < 4U) ||
           (image_buffer[0] != 0xFFU) || (image_buffer[1] != 0xD8U))
  {
    stat_discarded_soi++;
  }
  else if ((image_buffer[image_buffer_size - 2U] != 0xFFU) ||
           (image_buffer[image_buffer_size - 1U] != 0xD9U))
  {
    /* Truncated: the camera stopped sending before the end of the frame. */
    stat_discarded_eoi++;
    total_frames_truncated++;
    diag_bucket(video_last_end_len, &diag_cut_le1024, &diag_cut_gt1024, &diag_cut_eq2048);

    /* DIAG: scan the last 4 KB for an EOI. Entropy-coded data can never hold
       FF D9 (0xFF is always stuffed with 0x00 or a restart marker), so a hit
       here is the real end-of-image with bytes after it. */
    {
      ULONG lo  = (image_buffer_size > 4096U) ? (image_buffer_size - 4096U) : 0U;
      ULONG i   = image_buffer_size - 2U;   /* size >= 4 in this branch */
      UINT  hit = 0U;

      for (;;)
      {
        if ((image_buffer[i] == 0xFFU) && (image_buffer[i + 1U] == 0xD9U))
        {
          ULONG trail = image_buffer_size - (i + 2U);

          hit = 1U;
          diag_cut_eoi_inside++;
          diag_cut_trail_sum += trail;
          if (trail > diag_cut_trail_max)
          {
            diag_cut_trail_max = trail;
          }
          break;
        }
        if (i == lo)
        {
          break;
        }
        i--;
      }

      if (hit == 0U)
      {
        diag_cut_eoi_absent++;
      }
    }
  }
  else
  {
    image_number++;
    stat_frames++;
    diag_bucket(video_last_end_len, &diag_good_le1024, &diag_good_gt1024, &diag_good_eq2048);
    video_stream_frame_seen = 1U;
    video_last_frame_time   = tx_time_get();
    video_no_data_rounds    = 0U;   /* the camera is alive; forget old silence */
    video_vbus_off_ms       = VIDEO_VBUS_OFF_MS;   /* and the escalation */
    video_vbus_tries        = 0U;

    video_frame_size  = image_buffer_size;
    video_frame_ready = 1U;

    if (stat_frame_bytes_max < image_buffer_size)
    {
      stat_frame_bytes_max = image_buffer_size;
    }

    video_jpeg_dimensions_get(image_buffer, image_buffer_size,
                              &stat_jpeg_width, &stat_jpeg_height);

#ifdef AOI_LCD_PREVIEW
    /* Copy to the preview thread if it is idle. Before the snapshot freeze
       below; the offer skips anyway while a 1080p capture is in progress. */
    video_preview_offer();
#endif

    /*
     * Freeze this frame in place if a capture was asked for. No copy: set
     * video_frame_hold so the stream stops assembling into image_buffer, and
     * the consumer reads it directly until AOI_Camera_CaptureRelease().
     */
    if ((video_capture_request != 0U) && (video_snapshot_ready == 0U))
    {
      video_snapshot_size   = image_buffer_size;
      video_capture_request = 0U;
      video_snapshot_ready  = 1U;
      video_frame_hold      = 1U;
    }

    /*
     * USER CODE: the assembled JPEG is now in image_buffer[0..video_frame_size).
     * Consume it here (or from another thread by polling video_frame_ready)
     * and clear video_frame_ready when done.  It stays valid until the next
     * frame completes.
     */
  }

  video_frame_active = 0U;
  video_frame_error  = 0U;
  image_buffer_size  = 0U;
}


/**
  * @brief  Strip the UVC payload header and append the payload to the frame.
  * @param  record completed isochronous payload
  * @retval none
  * @note   Runs on the video thread, never in the completion callback.
  */
static VOID video_payload_process(const video_payload_record_t *record)
{
  /* Not const: _ux_utility_memory_copy() takes a plain VOID * source. */
  UCHAR *payload;
  ULONG payload_length;
  UINT  header_length;
  UINT  header_info;
  UINT  fid;

  /* A capture is frozen in image_buffer: discard incoming payloads so the held
     frame stays intact. The caller still drains the ring and recycles the USB
     buffers, so the endpoint does not overrun. */
  if (video_frame_hold != 0U)
  {
    return;
  }

  if (record->status != UX_SUCCESS)
  {
    /* Lost payload: the frame being assembled now has a hole in it. */
    video_frame_error = 1U;
    stat_errors++;

    return;
  }

  /* A zero-length payload is normal when the camera has nothing to send. */
  if (record->length < UVC_HEADER_MIN_LENGTH)
  {
    return;
  }

  header_length = record->data[0];
  header_info   = record->data[1];

  if ((header_length < UVC_HEADER_MIN_LENGTH) ||
      ((ULONG)header_length > record->length))
  {
    USBH_ErrLog("bad UVC header: bHeaderLength=%u payload=%lu",
                header_length,
                (unsigned long)record->length);

    video_frame_error = 1U;
    stat_errors++;

    return;
  }

  fid = header_info & UVC_HEADER_BIT_FID;

  if (video_frame_active == 0U)
  {
    video_frame_start(fid);
  }
  else if (fid != video_frame_fid)
  {
    /*
     * FID toggled without an EOF marker.  Some cameras never set EOF, so the
     * toggle is what actually delimits frames.
     */
    video_last_end_len = video_prev_payload_len;
    diag_end_fid++;
    video_frame_finalize();
    video_frame_start(fid);
  }

  if ((header_info & UVC_HEADER_BIT_ERR) != 0U)
  {
    video_frame_error = 1U;
  }

  payload        = record->data + header_length;
  payload_length = record->length - (ULONG)header_length;

  if ((payload_length != 0U) && (video_frame_error == 0U))
  {
    if (payload_length > (VIDEO_JPEG_BUFFER_SIZE - image_buffer_size))
    {
      USBH_ErrLog("JPEG buffer overflow: have=%lu add=%lu limit=%lu",
                  (unsigned long)image_buffer_size,
                  (unsigned long)payload_length,
                  (unsigned long)VIDEO_JPEG_BUFFER_SIZE);

      video_frame_error = 1U;
    }
    else
    {
      ux_utility_memory_copy(image_buffer + image_buffer_size,
                             payload,
                             payload_length);

      image_buffer_size += payload_length;
      stat_bytes        += payload_length;
    }
  }

  /* Distinguishes "we lost the tail of the frame" from "the camera never sent
     a tail": if EOF is set on a frame that has no EOI, the camera itself
     truncated the JPEG. */
  if (record->length < max_payload_size)
  {
    stat_short_payloads++;
  }

  if ((header_info & UVC_HEADER_BIT_EOF) != 0U)
  {
    stat_eof_payloads++;

    video_last_end_len = record->length;
    video_frame_finalize();
  }

  video_prev_payload_len = record->length;
}


/**
  * @brief  Hand a batch of payload buffers back to USBX.
  * @retval UX_SUCCESS when the whole batch was accepted.
  */
static UINT video_buffers_requeue(UCHAR **buffers, ULONG count)
{
  UINT status;

  if (count == 0U)
  {
    return UX_SUCCESS;
  }

  if ((video == UX_NULL) ||
      (video->ux_host_class_video_state != UX_HOST_CLASS_INSTANCE_LIVE))
  {
    return UX_HOST_CLASS_INSTANCE_UNKNOWN;
  }

  /* Count them in before submitting: a completion callback can fire while
     transfer_buffers_add() is still working through the batch, and crediting
     afterwards would let the counter go negative and report a false hole. */
  video_inflight += (LONG)count;

  {
    uint32_t rq_c0 = DWT->CYCCNT;
    uint32_t rq_c;

    status = _ux_host_class_video_transfer_buffers_add(video, buffers, count);

    rq_c = DWT->CYCCNT - rq_c0;
    diag_rq_sum_c += rq_c;
    if (rq_c > diag_rq_max_c)
    {
      diag_rq_max_c = rq_c;
    }
  }

  if (status != UX_SUCCESS)
  {
    video_inflight -= (LONG)count;

    /*
     * UX_MEMORY_ARRAY_FULL is transient, not fatal: USBX's own request array
     * momentarily has no free slot because completions have not been reaped
     * yet. The caller keeps the buffers and offers them again next round.
     * Tearing the stream down here is what turned a hiccup into a dead
     * capture.
     */
    if (status != UX_MEMORY_ARRAY_FULL)
    {
      USBH_ErrLog("transfer_buffers_add failed: status=0x%02X count=%lu",
                  status, (unsigned long)count);

      video_streaming_state = VIDEO_WAIT;
    }
    else
    {
      stat_requeue_deferred++;
    }
  }

  return status;
}


/**
  * @brief  Report the encoder settings carried inside the JPEG itself.
  *
  * @note   Scene-independent, which is the point: with no lens fitted the image
  *         is a flat blur and its byte count says nothing about quality, since
  *         a featureless scene compresses to almost nothing even at maximum
  *         quality. The quantisation table is chosen by the camera's encoder
  *         and is the same whatever it is pointed at.
  *
  *         Quality is recovered the way the IJG library derives the table:
  *         every entry is the Annex K reference scaled by S percent, so the
  *         ratio of the table's sum to the reference sum recovers S, and S
  *         maps back to the familiar 1..100 scale.
  */
static VOID video_jpeg_encoder_report(const UCHAR *jpeg, ULONG length)
{
  /* Sum of the JPEG Annex K.1 luminance table. Using the sum makes this
     independent of the zig-zag ordering of the entries. */
  const ULONG reference_sum = 3688U;

  ULONG offset = 2U;
  UINT reported = 0U;

  while ((offset + 4U) <= length)
  {
    UINT marker;
    ULONG segment_length;

    if (jpeg[offset] != 0xFFU)
    {
      offset++;
      continue;
    }

    marker = jpeg[offset + 1U];

    if ((marker == 0xFFU) || (marker == 0x01U) ||
        ((marker >= 0xD0U) && (marker <= 0xD8U)))
    {
      offset += 2U;
      continue;
    }

    if (marker == 0xDAU)
    {
      break;
    }

    segment_length = ((ULONG)jpeg[offset + 2U] << 8) | (ULONG)jpeg[offset + 3U];
    if (segment_length < 2U)
    {
      break;
    }

    if (marker == 0xDBU)   /* DQT */
    {
      ULONG p = offset + 4U;
      ULONG end = offset + 2U + segment_length;

      while ((p < end) && (p < length))
      {
        UINT precision = (UINT)(jpeg[p] >> 4);
        UINT table_id  = (UINT)(jpeg[p] & 0x0FU);
        ULONG entries  = (precision == 0U) ? 64U : 128U;
        ULONG sum = 0U;
        ULONG i;

        p++;

        if ((p + entries) > length)
        {
          break;
        }

        /* Only the 8-bit luminance table maps onto the reference. */
        if ((precision == 0U) && (table_id == 0U))
        {
          for (i = 0U; i < 64U; i++)
          {
            sum += jpeg[p + i];
          }

          if (sum != 0U)
          {
            ULONG scale = (sum * 100U) / reference_sum;
            ULONG quality;

            if (scale == 0U)
            {
              quality = 100U;
            }
            else if (scale >= 100U)
            {
              quality = 5000U / scale;
            }
            else
            {
              quality = (200U - scale) / 2U;
            }

            USBH_UsrLog("CAPTURE encoder: JPEG quality ~%lu/100 "
                        "(DQT sum=%lu vs reference %lu)",
                        (unsigned long)quality,
                        (unsigned long)sum,
                        (unsigned long)reference_sum);

            reported = 1U;
          }
        }

        p += entries;
      }
    }
    else if ((marker >= 0xC0U) && (marker <= 0xCFU) &&
             (marker != 0xC4U) && (marker != 0xC8U) && (marker != 0xCCU))
    {
      /* SOF: chroma subsampling comes from the luma component's sampling
         factors, and it caps how much colour detail survives. */
      if ((offset + 11U) <= length)
      {
        UINT components = jpeg[offset + 9U];
        UINT h = (UINT)(jpeg[offset + 11U] >> 4);
        UINT v = (UINT)(jpeg[offset + 11U] & 0x0FU);
        const CHAR *scheme;

        if ((h == 2U) && (v == 2U))      { scheme = "4:2:0"; }
        else if ((h == 2U) && (v == 1U)) { scheme = "4:2:2"; }
        else if ((h == 1U) && (v == 1U)) { scheme = "4:4:4"; }
        else                             { scheme = "other"; }

        USBH_UsrLog("CAPTURE encoder: %s, components=%u, %s",
                    (marker == 0xC2U) ? "progressive" : "baseline",
                    components,
                    scheme);
      }
    }

    offset += 2U + segment_length;
  }

  if (reported == 0U)
  {
    USBH_UsrLog("CAPTURE encoder: no 8-bit luminance DQT found");
  }
}


/**
  * @brief  Configure the USER1 button as a plain input.
  * @note   PC13 with a pull-down, so a press reads high. Polled rather than
  *         wired to EXTI: the video thread already wakes at least every 100 ms
  *         and an interrupt would buy nothing for a human button press.
  */
static VOID video_button_init(VOID)
{
  GPIO_InitTypeDef gpio_init = {0};

  __HAL_RCC_GPIOC_CLK_ENABLE();

  gpio_init.Pin   = VIDEO_BUTTON_PIN;
  gpio_init.Mode  = GPIO_MODE_INPUT;
  gpio_init.Pull  = GPIO_PULLDOWN;
  gpio_init.Speed = GPIO_SPEED_FREQ_LOW;

  HAL_GPIO_Init(VIDEO_BUTTON_PORT, &gpio_init);
}


/**
  * @brief  Console commands on the debug UART.
  *
  * @note   Second control path alongside the USER1 button, so a board with no
  *         one in front of it can still be driven from the host over the same
  *         serial link that carries the log - which is how the Phase 4 tests
  *         are scripted.
  *
  *           'c'  act as a USER1 press (AOI_Camera_UartPress() counts them)
  *           'q'  quiesce the camera so the MCU can be reflashed safely
  *           'v'  power-cycle VBUS on CN18 (revive a wedged camera bridge)
  *           '0'  field of view automatic (default)
  *           '1'  force field of view 1 (pads 1-21)
  *           '2'  force field of view 2 (pads 33-53)
  *
  *         Every other byte is ignored on purpose. Anything went before, and
  *         opening the ST-LINK VCP from the host glitches a byte onto the line:
  *         two unwanted 1080p captures were triggered that way while the first
  *         Phase 4 logs were being taken.
  *
  *         Reads the receive register directly rather than calling the HAL:
  *         this runs in the payload loop and must never block.
  */
static VOID video_uart_trigger_poll(VOID)
{
  TX_INTERRUPT_SAVE_AREA
  extern UART_HandleTypeDef huart1;
  uint8_t ch;

  /* The flag check and RDR read must be atomic relative to the AOI thread:
     it can preempt us and take ownership, then sleep waiting for SYNC. */
  TX_DISABLE
  if (aoi_uart_injection_active ||
      (__HAL_UART_GET_FLAG(&huart1, UART_FLAG_RXNE) == RESET))
  {
    TX_RESTORE
    return;
  }

  /* Consume the byte so it cannot retrigger. */
  ch = (uint8_t)(huart1.Instance->RDR & 0xFFU);
  TX_RESTORE

  if ((ch == 'q') || (ch == 'Q'))
  {
    video_quiesce_req = 1U;
    return;
  }

  if ((ch == 'v') || (ch == 'V'))
  {
    video_vbus_cycle_req = 1U;
    video_vbus_tries     = 0U;   /* asked for by hand: start the escalation over */
    video_vbus_off_ms    = VIDEO_VBUS_OFF_MS;
    return;
  }

  if ((ch == '0') || (ch == '1') || (ch == '2'))
  {
    aoi_uart_fov = (ULONG)(ch - '0');
    if (aoi_uart_fov == 0U)
    {
      USBH_UsrLog("UART '0': field of view back to automatic");
    }
    else
    {
      USBH_UsrLog("UART '%c': field of view forced to %lu", ch,
                  (unsigned long)aoi_uart_fov);
    }
    return;
  }

  /* Uppercase C belongs to the injection handshake SYNC. Accept only the
     documented lowercase console command, so waiting for USER1 cannot
     accidentally toggle capture/resume when the host probes for SYNC. */
  if (ch != 'c')
  {
    return;
  }

#ifdef AOI_LCD_PREVIEW
  /* Phase 4: the inspection thread in main.c owns the capture, exactly as it
     owns the button - it needs the 1080p frame to run Model 1, the geometry
     and Model 2 over it, and its second press resumes the live preview. So
     publish a virtual press instead of starting a bare capture here. */
  aoi_uart_press++;
  USBH_UsrLog("UART 'c': virtual USER1 press #%lu", (unsigned long)aoi_uart_press);
#else
  if (AOI_Camera_CaptureRequest() == AOI_CAMERA_OK)
  {
    USBH_UsrLog("CAPTURE requested over UART, waiting for a complete frame...");
  }
  else
  {
    USBH_UsrLog("CAPTURE busy: previous image not released yet");
  }
#endif
}


/**
  * @brief  Request a capture on the rising edge of the USER1 button.
  * @note   Preview build: a 1920x1080 frame decoded to RGB888 in PSRAM
  *         (video_hires_poll). Otherwise: a snapshot of the current stream.
  * @retval none
  */
static VOID video_button_poll(VOID)
{
  static UINT previous_state = 0U;

  UINT current_state =
      (HAL_GPIO_ReadPin(VIDEO_BUTTON_PORT, VIDEO_BUTTON_PIN) == GPIO_PIN_SET) ? 1U : 0U;

  if ((current_state != 0U) && (previous_state == 0U))
  {
#ifdef AOI_LCD_PREVIEW
    if ((video_hires_active != 0U) || (video_hires_request != 0U))
    {
      USBH_UsrLog("CAPTURE busy: a 1080p capture is already in progress");
    }
    else
    {
      video_hires_request = 1U;
      USBH_UsrLog("CAPTURE requested (USER1): 1920x1080 -> RGB888 in PSRAM");
    }
#else
    if (AOI_Camera_CaptureRequest() == AOI_CAMERA_OK)
    {
      USBH_UsrLog("CAPTURE requested, waiting for a complete frame...");
    }
    else
    {
      USBH_UsrLog("CAPTURE busy: previous image not released yet");
    }
#endif
  }

  previous_state = current_state;
}


/* =========================================================================
 * Public module interface - see aoi_camera.h
 * ========================================================================= */

AOI_CameraStatus_t AOI_Camera_Init(VOID)
{
  /* The acquisition thread is created by MX_USBX_Host_Init(); nothing else is
     needed here yet. Kept so callers have one obvious entry point and so the
     ownership can move later without touching them. */
  return AOI_CAMERA_OK;
}


AOI_CameraStatus_t AOI_Camera_CaptureRequest(VOID)
{
  if (video_snapshot_ready != 0U)
  {
    return AOI_CAMERA_BUSY;
  }

  video_capture_request = 1U;

  return AOI_CAMERA_OK;
}


AOI_CameraStatus_t AOI_Camera_CaptureWait(AOI_CameraImage_t *image,
                                          ULONG timeout_ms)
{
  ULONG deadline;

  if (image == UX_NULL)
  {
    return AOI_CAMERA_PARAM;
  }

  deadline = tx_time_get() + UX_MS_TO_TICK_NON_ZERO(timeout_ms);

  while (video_snapshot_ready == 0U)
  {
    if ((LONG)(tx_time_get() - deadline) >= 0)
    {
      return AOI_CAMERA_TIMEOUT;
    }

    tx_thread_sleep(UX_MS_TO_TICK_NON_ZERO(10));
  }

  image->data   = image_buffer;
  image->size   = video_snapshot_size;
  image->width  = stat_jpeg_width;
  image->height = stat_jpeg_height;

  return AOI_CAMERA_OK;
}


VOID AOI_Camera_CaptureRelease(VOID)
{
  video_snapshot_size  = 0U;
  video_snapshot_ready = 0U;
  /* Reset the stall clock so the watchdog gives the resumed stream a fresh
     window to land its next frame instead of counting the hold against it. */
  video_last_frame_time = tx_time_get();
  video_frame_hold      = 0U;   /* stream resumes assembling into image_buffer */
}


AOI_CameraStatus_t AOI_Camera_Capture(AOI_CameraImage_t *image,
                                      ULONG timeout_ms)
{
  AOI_CameraStatus_t status = AOI_Camera_CaptureRequest();

  if (status != AOI_CAMERA_OK)
  {
    return status;
  }

  return AOI_Camera_CaptureWait(image, timeout_ms);
}


AOI_CameraState_t AOI_Camera_GetState(VOID)
{
  if ((video == UX_NULL) ||
      (video->ux_host_class_video_state != UX_HOST_CLASS_INSTANCE_LIVE))
  {
    return AOI_CAMERA_STATE_NO_DEVICE;
  }

  switch (video_streaming_state)
  {
    case VIDEO_READ:  return AOI_CAMERA_STATE_STREAMING;
    case VIDEO_WAIT:  return AOI_CAMERA_STATE_FAULT;
    default:          return AOI_CAMERA_STATE_NEGOTIATING;
  }
}


AOI_CameraStatus_t AOI_Camera_GetActiveMode(ULONG *width, ULONG *height)
{
  if ((width == UX_NULL) || (height == UX_NULL))
  {
    return AOI_CAMERA_PARAM;
  }

  *width  = video_active_width;
  *height = video_active_height;

  return (video_active_width != 0U) ? AOI_CAMERA_OK : AOI_CAMERA_NOT_STREAMING;
}


VOID AOI_Camera_GetStats(AOI_CameraStats_t *stats)
{
  if (stats == UX_NULL)
  {
    return;
  }

  stats->frames_completed    = image_number;
  stats->frames_truncated    = total_frames_truncated;
  stats->frames_holed        = total_frames_holed;
  stats->last_frame_bytes    = video_frame_size;
  stats->largest_frame_bytes = stat_frame_bytes_max;
  stats->active_width        = video_active_width;
  stats->active_height       = video_active_height;
}


/**
  * @brief  Print one image as base64 for extraction from a terminal log.
  * @note   Blocking, and slow in proportion to image size. The stream drops
  *         payloads while this runs, which does not matter: the image has
  *         already been frozen into its own buffer.
  */
VOID AOI_Camera_DumpBase64(const AOI_CameraImage_t *image)
{
  static const CHAR base64_alphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

  ULONG index = 0U;
  ULONG column = 0U;

  if ((image == UX_NULL) || (image->data == UX_NULL) || (image->size == 0U))
  {
    return;
  }

  USBH_UsrLog("CAPTURE image %lux%lu, %lu bytes",
              (unsigned long)image->width,
              (unsigned long)image->height,
              (unsigned long)image->size);

  video_jpeg_encoder_report(image->data, image->size);

  printf("-----BEGIN JPEG BASE64-----\n");

  while (index < image->size)
  {
    ULONG remaining = image->size - index;
    ULONG group = (remaining >= 3U) ? 3U : remaining;

    ULONG value = (ULONG)image->data[index] << 16;

    if (group > 1U)
    {
      value |= (ULONG)image->data[index + 1U] << 8;
    }
    if (group > 2U)
    {
      value |= (ULONG)image->data[index + 2U];
    }

    putchar(base64_alphabet[(value >> 18) & 0x3FU]);
    putchar(base64_alphabet[(value >> 12) & 0x3FU]);
    putchar((group > 1U) ? base64_alphabet[(value >> 6) & 0x3FU] : '=');
    putchar((group > 2U) ? base64_alphabet[value & 0x3FU] : '=');

    index += group;

    column += 4U;
    if (column >= 76U)
    {
      putchar('\n');
      column = 0U;
    }
  }

  if (column != 0U)
  {
    putchar('\n');
  }

  printf("-----END JPEG BASE64-----\n");
}


/**
  * @brief  Reset frame assembly and the payload ring for a new USB session.
  * @retval none
  */
static VOID video_capture_state_reset(VOID)
{
  video_ring_head    = 0U;
  video_ring_tail    = 0U;
  video_ring_dropped = 0U;

  video_inflight      = 0;
  video_queue_starved = 0U;
  video_pending_count = 0U;

  video_frame_active = 0U;
  video_frame_error  = 0U;
  video_frame_fid    = 0U;

  image_buffer_size  = 0U;
  image_number       = 0U;

  video_frame_size   = 0U;
  video_frame_ready  = 0U;

  /* Drop any frozen capture from the previous session; a pending
     AOI_Camera_CaptureRequest() is kept and satisfied by the next good frame. */
  video_frame_hold     = 0U;
  video_snapshot_ready = 0U;
  video_snapshot_size  = 0U;

  stat_payloads      = 0U;
  stat_payloads_data = 0U;
  stat_bytes         = 0U;
  stat_errors        = 0U;
  stat_frames        = 0U;
  stat_report_time   = tx_time_get();
}


/**
  * @brief  Report whether the camera supports UVC still image capture, and at
  *         which resolutions.
  *
  * @note   Still capture is not bound by a frame rate: the camera may take as
  *         long as it likes to push one image through the pipe. A resolution
  *         that is impossible as 30 fps video can be perfectly fine as a still,
  *         which is what matters for inspection work.
  *
  *         USBX defines the still image constants but implements none of it,
  *         so the descriptors are walked here directly.
  */
static VOID video_still_capability_dump(UX_HOST_CLASS_VIDEO *video_instance)
{
  UCHAR *descriptor;
  ULONG remaining;
  ULONG descriptor_length;
  UINT in_streaming_interface = 0U;

  if ((video_instance == UX_NULL) ||
      (video_instance->ux_host_class_video_configuration_descriptor == UX_NULL))
  {
    return;
  }

  descriptor = video_instance->ux_host_class_video_configuration_descriptor;
  remaining  = video_instance->ux_host_class_video_configuration_descriptor_length;

  while (remaining >= 3U)
  {
    descriptor_length = descriptor[0];

    if ((descriptor_length < 3U) || (descriptor_length > remaining))
    {
      break;
    }

    /* Track which interface we are inside: CS_INTERFACE subtypes are reused
       between VideoControl and VideoStreaming. */
    if (descriptor[1] == UX_INTERFACE_DESCRIPTOR_ITEM)
    {
      in_streaming_interface =
          ((descriptor_length >= 8U) &&
           (descriptor[6] == UX_HOST_CLASS_VIDEO_SUBCLASS_STREAMING)) ? 1U : 0U;
    }
    else if ((descriptor[1] == UX_HOST_CLASS_VIDEO_CS_INTERFACE) &&
             (in_streaming_interface != 0U))
    {
      if ((descriptor[2] == UX_HOST_CLASS_VIDEO_VS_INPUT_HEADER) &&
          (descriptor_length >= 12U))
      {
        /* bStillCaptureMethod is at offset 9, bTriggerSupport at 10. */
        USBH_UsrLog(
            "STILL capture method=%u triggerSupport=%u triggerUsage=%u",
            descriptor[9],
            descriptor[10],
            descriptor[11]);

        if (descriptor[9] == 0U)
        {
          USBH_UsrLog("STILL not supported by this camera");
        }
        else if (descriptor[9] == 1U)
        {
          USBH_UsrLog(
              "STILL method 1: still is just the current video frame, so it "
              "needs the video mode to already be at that resolution");
        }
        else
        {
          USBH_UsrLog(
              "STILL method %u: dedicated still probe/commit, sent over the "
              "%s pipe and not bound by the video frame rate",
              descriptor[9],
              (descriptor[9] == 2U) ? "same isochronous" : "bulk");
        }
      }
      else if ((descriptor[2] == UX_HOST_CLASS_VIDEO_VS_STILL_IMAGE_FRAME) &&
               (descriptor_length >= 5U))
      {
        ULONG patterns = descriptor[4];
        ULONG index;

        USBH_UsrLog("STILL endpoint=0x%02X sizes=%lu",
                    descriptor[3],
                    (unsigned long)patterns);

        for (index = 0U; index < patterns; index++)
        {
          ULONG offset = 5U + (index * 4U);

          if ((offset + 4U) > descriptor_length)
          {
            break;
          }

          USBH_UsrLog("STILL size %lu: %lux%lu",
                      (unsigned long)(index + 1U),
                      (unsigned long)ux_utility_short_get(descriptor + offset),
                      (unsigned long)ux_utility_short_get(descriptor + offset + 2U));
        }
      }
    }

    descriptor += descriptor_length;
    remaining  -= descriptor_length;
  }
}


/**
  * @brief  Dump all alternate settings and endpoint descriptors
  *         belonging to the UVC streaming interface.
  * @param  video_instance USBX video instance
  * @retval none
  */
static VOID video_streaming_endpoints_dump(
    UX_HOST_CLASS_VIDEO *video_instance)
{
  UX_CONFIGURATION *configuration;
  UX_INTERFACE *interface_ptr;
  UX_ENDPOINT *endpoint;

  UINT streaming_interface_number;
  ULONG endpoint_index;

  if ((video_instance == UX_NULL) ||
      (video_instance->ux_host_class_video_streaming_interface == UX_NULL))
  {
    USBH_ErrLog(
        "Cannot dump streaming endpoints: invalid video instance");

    return;
  }

  configuration =
      video_instance
          ->ux_host_class_video_streaming_interface
          ->ux_interface_configuration;

  if (configuration == UX_NULL)
  {
    USBH_ErrLog(
        "Cannot dump streaming endpoints: no configuration");

    return;
  }

  streaming_interface_number =
      video_instance
          ->ux_host_class_video_streaming_interface
          ->ux_interface_descriptor
          .bInterfaceNumber;

  USBH_UsrLog(
      "DBG streaming interface=%u endpoint descriptors:",
      streaming_interface_number);

  interface_ptr =
      configuration->ux_configuration_first_interface;

  while (interface_ptr != UX_NULL)
  {
    if (interface_ptr
            ->ux_interface_descriptor
            .bInterfaceNumber ==
        streaming_interface_number)
    {
      USBH_UsrLog(
          "DBG ALT=%u endpoints=%u",
          interface_ptr
              ->ux_interface_descriptor
              .bAlternateSetting,
          interface_ptr
              ->ux_interface_descriptor
              .bNumEndpoints);

      for (endpoint_index = 0U;
           endpoint_index <
               interface_ptr
                   ->ux_interface_descriptor
                   .bNumEndpoints;
           endpoint_index++)
      {
        UINT status;
        UINT raw_max_packet_size;
        UINT packet_size;
        UINT additional_transactions;
        UINT total_transactions;

        ULONG effective_payload;

        status =
            _ux_host_stack_interface_endpoint_get(
                interface_ptr,
                endpoint_index,
                &endpoint);

        if (status != UX_SUCCESS)
        {
          USBH_ErrLog(
              "endpoint_get failed: alt=%u ep=%lu status=0x%02X",
              interface_ptr
                  ->ux_interface_descriptor
                  .bAlternateSetting,
              (unsigned long)endpoint_index,
              status);

          continue;
        }

        raw_max_packet_size =
            endpoint
                ->ux_endpoint_descriptor
                .wMaxPacketSize;

        packet_size =
            raw_max_packet_size &
            UX_MAX_PACKET_SIZE_MASK;

        additional_transactions =
            (raw_max_packet_size &
             UX_MAX_NUMBER_OF_TRANSACTIONS_MASK) >>
            UX_MAX_NUMBER_OF_TRANSACTIONS_SHIFT;

        total_transactions =
            additional_transactions + 1U;

        effective_payload =
            (ULONG)packet_size *
            (ULONG)total_transactions;

        USBH_UsrLog(
            "DBG ALT=%u EP=0x%02X attr=0x%02X "
            "rawMPS=0x%04X packet=%u transactions=%u payload=%lu",
            interface_ptr
                ->ux_interface_descriptor
                .bAlternateSetting,
            endpoint
                ->ux_endpoint_descriptor
                .bEndpointAddress,
            endpoint
                ->ux_endpoint_descriptor
                .bmAttributes,
            raw_max_packet_size,
            packet_size,
            total_transactions,
            (unsigned long)effective_payload);
      }
    }

    interface_ptr =
        interface_ptr->ux_interface_next_interface;
  }
}

/* USER CODE END 0 */

/* USER CODE BEGIN 1 */


/**
  * @brief  Function implementing video_thread_entry.
  * @param  thread_input not used
  * @retval none
  */
VOID video_thread_entry(ULONG thread_input)
{
  UINT status = UX_SUCCESS;

  video_mode_t selected_mode = {0};

  UX_HOST_CLASS_VIDEO_PARAMETER_CHANNEL
      channel_parameter = {0};

  UINT endpoint_dump_done = 0U;

  UX_PARAMETER_NOT_USED(thread_input);

  video_button_init();

#ifdef AOI_LCD_PREVIEW
  /* AXISRAM6 holds the preview JPEG copy and the scaler's band buffer. */
  AOI_Lcd_MemInit();

  /* Compute cost of one 720p preview scale, before USB or the panel run: tells
     a slow scaler apart from a preview thread that is not getting the CPU. */
  USBH_UsrLog("BENCH scale 1280x720->800x450: bilinear %lu us, box %lu us, nearest %lu us",
              (unsigned long)AOI_Lcd_ScaleBench(0U),
              (unsigned long)AOI_Lcd_ScaleBench(1U),
              (unsigned long)AOI_Lcd_ScaleBench(2U));

  if ((tx_semaphore_create(&video_preview_sem, "lcd preview", 0U) == TX_SUCCESS) &&
      (tx_thread_create(&video_preview_thread, "LCD preview thread",
                        video_preview_thread_entry, 0U,
                        video_preview_stack, sizeof(video_preview_stack),
                        VIDEO_PREVIEW_THREAD_PRIO, VIDEO_PREVIEW_THREAD_PRIO,
                        TX_NO_TIME_SLICE, TX_AUTO_START) == TX_SUCCESS))
  {
    video_preview_busy = 0U;
  }
  else
  {
    USBH_ErrLog("LCD preview thread could not be created; no preview");
  }
#endif

  video_streaming_state = VIDEO_IDLE;

  USBH_UsrLog("Press the USER1 button to capture one frame");

  while (1)
  {
    /* USER1 belongs to the AOI thread in Phase 4 (main.c): a press there
       toggles between the live preview and a frozen inspection result, so the
       second press must resume, not start another capture. The camera path
       only offers AOI_Camera_RequestHires(). video_button_poll() stays for the
       standalone Phase 2 build; the cast keeps it referenced so -Wall does not
       flag it as unused. */
    (VOID)video_button_poll;
    video_uart_trigger_poll();

    /* Scripted-test hook: 'q' over UART quiesces the camera (stop stream, alt 0)
       and parks the thread so the MCU can be reflashed without wedging the
       HY-6110's bridge. Re-arms only on a power cycle. */
    if (video_quiesce_req != 0U)
    {
      video_quiesce_req = 0U;
      if ((video != UX_NULL) &&
          (video->ux_host_class_video_state == UX_HOST_CLASS_INSTANCE_LIVE))
      {
        _ux_host_class_video_stop(video);
      }
      video_payload_buffers_release();
      video_capture_state_reset();
      video_streaming_state = VIDEO_WAIT;
      video_quiesced = 1U;
      USBH_UsrLog("QUIESCED: camera stream stopped (alt 0). Safe to reflash.");
    }
    if (video_quiesced != 0U)
    {
      tx_thread_sleep(MS_TO_TICK(100));
      continue;
    }

    /* 'v' over UART, or VIDEO_VBUS_RECOVER_ROUNDS silent capture modes in a
       row: take VBUS away from CN18 and give it back. USBX sees the camera
       disconnect and enumerate again, which is the only thing that revives its
       bridge short of someone pulling the cable. */
    if (video_vbus_cycle_req != 0U)
    {
      int32_t rc_off;
      int32_t rc_on;

      video_vbus_cycle_req = 0U;

      if ((video != UX_NULL) &&
          (video->ux_host_class_video_state == UX_HOST_CLASS_INSTANCE_LIVE))
      {
        _ux_host_class_video_stop(video);
      }
      video_payload_buffers_release();
      video_capture_state_reset();
      video_streaming_state = VIDEO_IDLE;
      video_no_data_rounds  = 0U;
      video_vbus_tries++;

      rc_off = AOI_CameraPort_VbusOff();
      USBH_UsrLog("VBUS off at CN18 (rc=%ld); camera unpowered for %lu ms",
                  (long)rc_off, (unsigned long)video_vbus_off_ms);

      tx_thread_sleep(MS_TO_TICK(video_vbus_off_ms));

      if (video_vbus_off_ms < VIDEO_VBUS_OFF_MAX_MS)
      {
        video_vbus_off_ms *= 2U;   /* next attempt holds it down twice as long */
      }

      rc_on = AOI_CameraPort_VbusOn();
      USBH_UsrLog("VBUS back on at CN18 (rc=%ld); waiting for the camera to "
                  "enumerate", (long)rc_on);
      continue;
    }

#ifdef AOI_LCD_PREVIEW
    {
      /* The preview thread brings the panel up on its first frame; report the
         outcome once from here so only one thread writes the UART. */
      static UINT lcd_ready_logged = 0U;

      if ((lcd_ready_logged == 0U) && (video_preview_init_rc != 1))
      {
        if (video_preview_init_rc == 0)
        {
          USBH_UsrLog("LCD preview ready");
        }
        else
        {
          USBH_ErrLog("LCD preview init failed rc=%d", video_preview_init_rc);
        }
        lcd_ready_logged = 1U;
      }
    }

    /* USER1 -> temporary 1080p -> RGB888 in PSRAM -> back to the preview. */
    video_hires_poll();
#endif

#ifndef AOI_LCD_PREVIEW
    /*
     * Demo consumer for AOI_Camera_CaptureRequest() in the standalone Phase 2
     * build: takes the frozen image through the public module interface and
     * prints it as base64. Not in the AOI build: there video_hires_poll() owns
     * every frozen frame, and a stray snapshot reaching this block used to
     * block the video thread for a second printing ~80 KB of base64.
     */
    if (video_snapshot_ready != 0U)
    {
      AOI_CameraImage_t image;

      if (AOI_Camera_CaptureWait(&image, 0U) == AOI_CAMERA_OK)
      {
        AOI_Camera_DumpBase64(&image);
        AOI_Camera_CaptureRelease();
      }
    }
#endif

    /*
     * Only touch the USBX video instance while it exists
     * and USBX reports it as LIVE.
     */
    if ((video != UX_NULL) &&
        (video->ux_host_class_video_state ==
         UX_HOST_CLASS_INSTANCE_LIVE))
    {
      switch (video_streaming_state)
      {

        /* ============================================================= */
        case VIDEO_IDLE:
        {
          /*
           * Print endpoint information once for every
           * physical camera connection.
           */
          if (endpoint_dump_done == 0U)
          {
            video_streaming_endpoints_dump(video);
            video_still_capability_dump(video);

            endpoint_dump_done = 1U;
          }

          /*
           * Commit the fixed capture resolution (1080p, or the 720p fallback).
           * The frame index is looked up from the descriptors - it differs
           * between camera firmware revisions - but the resolution is not
           * negotiated.
           */
          status = video_mode_select(video, &selected_mode);
          if (status != UX_SUCCESS)
          {
            video_streaming_state = VIDEO_WAIT;

            /* Back off: without this the thread would re-walk every descriptor
               in a tight loop, flooding the camera with control transfers. */
            tx_thread_sleep(MS_TO_TICK(100));

            break;
          }

          /*
           * Payload size committed by UVC for the selected mode.
           */
          max_payload_size =
              ux_host_class_video_max_payload_get(video);

          if (max_payload_size == 0U)
          {
            USBH_ErrLog(
                "Camera returned max_payload_size=0");

            video_streaming_state = VIDEO_WAIT;
            break;
          }

          /*
           * VIDEO_START forces the endpoint to VIDEO_USB_BANDWIDTH, so if the
           * camera asked for more per microframe it expects a wider endpoint
           * than we select and payloads will come back truncated.
           */
          if (max_payload_size > VIDEO_USB_BANDWIDTH)
          {
            USBH_UsrLog(
                "WARN camera negotiated %lu bytes/payload, "
                "endpoint forced to %lu",
                (unsigned long)max_payload_size,
                (unsigned long)VIDEO_USB_BANDWIDTH);
          }

          video_streaming_state = VIDEO_START;

          break;
        }


        /* ============================================================= */
        case VIDEO_START:
        {
          /*
           * The HY-6110's only video streaming alternate setting:
           *
           * 1024 bytes / transaction
           * x 2 transactions / microframe
           * = 2048 bytes / microframe.
           *
           * Our USBX/HCD/HAL path has already been patched to support the
           * 2-transactions-per-microframe (mult=1) isochronous endpoint.
           */
          ux_utility_memory_set(
              &channel_parameter,
              0,
              sizeof(channel_parameter));

          channel_parameter
              .ux_host_class_video_parameter_channel_bandwidth_selection =
              VIDEO_USB_BANDWIDTH;

          channel_parameter
              .ux_host_class_video_parameter_format_requested =
              selected_mode.format_index;

          channel_parameter
              .ux_host_class_video_parameter_frame_requested =
              selected_mode.frame_index;

          channel_parameter
              .ux_host_class_video_parameter_frame_interval_requested =
              selected_mode.interval;

          USBH_UsrLog(
              "DBG forcing USB bandwidth=%lu",
              (unsigned long)VIDEO_USB_BANDWIDTH);

          status =
              _ux_host_class_video_channel_start(
                  video,
                  &channel_parameter);

          USBH_UsrLog(
              "DBG video_channel_start status=0x%02X",
              status);

          if (status != UX_SUCCESS)
          {
            USBH_ErrLog(
                "video_channel_start failed: "
                "status=0x%02X format=%lu frame=%lu bandwidth=%lu",
                status,
                (unsigned long)selected_mode.format_index,
                (unsigned long)selected_mode.frame_index,
                (unsigned long)VIDEO_USB_BANDWIDTH);

            video_streaming_state = VIDEO_WAIT;

            break;
          }

          /*
           * channel_start() stores the bandwidth of the
           * selected streaming endpoint.
           */
          max_payload_size =
              ux_host_class_video_max_payload_get(video);

          USBH_UsrLog(
              "DBG selected_payload_size=%lu",
              (unsigned long)max_payload_size);

          if ((max_payload_size == 0U) ||
              (max_payload_size > VIDEO_USB_BANDWIDTH))
          {
            USBH_ErrLog(
                "Invalid selected payload size=%lu",
                (unsigned long)max_payload_size);

            video_streaming_state = VIDEO_WAIT;

            break;
          }

          /*
           * Defensive cleanup: never keep payload buffers from a previous
           * session.  The JPEG assembly buffer is static and needs none.
           */
          video_payload_buffers_release();

          if (video_payload_buffers_allocate(max_payload_size) != UX_SUCCESS)
          {
            video_streaming_state = VIDEO_WAIT;

            break;
          }

          video_capture_state_reset();

          /*
           * Remove semaphore tokens left by:
           *
           * - previous completion callback
           * - USB device removal
           * - aborted transfer
           */
          video_transfer_sync_reset();

          /*
           * Queue every payload buffer before the camera starts sending.
           * From here on the callback recycles them through the ring.
           */
          _ux_host_class_video_transfer_callback_set(video,
                                                     video_transfer_callback);

          /*
           * Rewind USBX's own request ring before priming.
           *
           * Neither _ux_host_class_video_stop() nor channel_start() resets
           * these, so they keep drifting across every restart. After a couple
           * of fallbacks the capacity check inside transfer_buffers_add()
           * decides the array is full and refuses the whole batch, with
           * nothing left holding buffers.
           */
          video->ux_host_class_video_transfer_request_start_index = 0;
          video->ux_host_class_video_transfer_request_end_index   = 0;

          status = video_buffers_requeue(video_payload_buffers,
                                         video_payload_count);

          if (status != UX_SUCCESS)
          {
            /* The channel is already started, and transfer_buffers_add() may
               have queued part of the batch before refusing the rest: stop the
               stream before those buffers go back to the pool. */
            _ux_host_class_video_stop(video);
            video_payload_buffers_release();

            video_streaming_state = VIDEO_WAIT;

            break;
          }

          if ((video_hires_active != 0U) && (video_hires_t_stream == 0U))
          {
            video_hires_t_stream = HAL_GetTick();
          }

          USBH_UsrLog(
              "DBG streaming started at %lux%lu: %lu payload buffers of %lu bytes",
              (unsigned long)selected_mode.width,
              (unsigned long)selected_mode.height,
              (unsigned long)video_payload_count,
              (unsigned long)max_payload_size);

          /* Best-effort, never fatal - see video_enable_auto_controls(). */
          video_enable_auto_controls(video);

          video_active_width  = selected_mode.width;
          video_active_height = selected_mode.height;

          video_stream_data_seen  = 0U;
          video_stream_frame_seen = 0U;
          video_stream_start_time = tx_time_get();
          video_last_frame_time   = video_stream_start_time;

          video_streaming_state = VIDEO_READ;

          break;
        }


        /* ============================================================= */
        case VIDEO_READ:
        {
          /*
           * Wait for the completion callback, but with a timeout so that
           * camera removal is noticed even when no transfer ever completes.
           */
          /*
           * One ThreadX tick, which is 10 ms here: UX_PERIODIC_RATE is 100 and
           * MS_TO_TICK divides by 1000, so anything under 10 ms truncates to 0
           * and 0 means TX_NO_WAIT. That turns this into a busy spin that
           * starves the USBX host thread which reaps completions and re-arms
           * the endpoint, which is exactly how payloads go missing.
           *
           * The tick only bounds the wait. Latency comes from the callback,
           * which signals as soon as the ring goes from empty to filled.
           */
          status =
              tx_semaphore_get(
                  &video_transfer_semaphore,
                  UX_MS_TO_TICK_NON_ZERO(10));

          /* Worst gap between drain passes, reported as DIAG loop_gap_max. */
          {
            static uint32_t last_wake_c = 0U;
            uint32_t now_c;

            /* Check TRCENA too: DWT_CTRL.CYCCNTENA survives a reset, but an
               ST-Link connect/disconnect clears DEMCR.TRCENA, after which the
               counter reads 0 with CYCCNTENA still set (seen: DEMCR=0x00100000,
               DWT_CTRL=0x80000001, CYCCNT=0 -> loop_gap_max=0us). */
            if (((DCB->DEMCR & DCB_DEMCR_TRCENA_Msk) == 0U) ||
                ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) == 0U))
            {
              DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
              DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;
            }
            now_c = DWT->CYCCNT;
            if (last_wake_c != 0U)
            {
              ULONG gap_us = (ULONG)(((uint64_t)(uint32_t)(now_c - last_wake_c) * 1000000ULL) /
                                     (uint64_t)SystemCoreClock);

              if (gap_us > diag_loop_gap_max_us)
              {
                diag_loop_gap_max_us = gap_us;
              }
            }
            last_wake_c  = now_c;
            diag_pass_c0 = now_c;
          }

          if ((status != TX_SUCCESS) && (status != TX_NO_INSTANCE))
          {
            USBH_ErrLog(
                "video semaphore get failed: status=0x%02X",
                status);

            video_streaming_state = VIDEO_WAIT;

            break;
          }

          /*
           * Drain every payload the callback has queued.  One semaphore token
           * may cover several ring entries, which is why this is a loop and
           * not a single dequeue.
           */
          {
            /* Anything USBX refused last round is offered again first. */
            if (video_pending_count != 0U)
            {
              if (video_buffers_requeue(video_pending,
                                        video_pending_count) == UX_SUCCESS)
              {
                video_pending_count = 0U;
              }
            }

            while (video_ring_tail != video_ring_head)
            {
              video_payload_record_t record;
              ULONG next;

              record = video_ring[video_ring_tail];

              next = video_ring_tail + 1U;
              if (next == VIDEO_RING_SIZE)
              {
                next = 0U;
              }
              video_ring_tail = next;

              stat_payloads++;

              if (record.length > 0U)
              {
                stat_payloads_data++;
                video_stream_data_seen = 1U;
              }

              {
                uint32_t proc_c0 = DWT->CYCCNT;
                uint32_t proc_c;

                video_payload_process(&record);

                proc_c = DWT->CYCCNT - proc_c0;
                diag_proc_sum_c += proc_c;
                if (proc_c > diag_proc_max_c)
                {
                  diag_proc_max_c = proc_c;
                }
                diag_pass_rec++;
              }

              /*
               * Re-queue in batches. _ux_host_class_video_transfer_buffer_add()
               * takes and releases the instance semaphore on every call, which
               * at one payload per 125 us is 8000 lock pairs a second; the
               * plural form does a whole batch under one acquisition.
               */
              if (video_pending_count < VIDEO_PAYLOAD_BUFFER_MAX)
              {
                video_pending[video_pending_count] = record.data;
                video_pending_count++;
              }

              if (video_pending_count >= VIDEO_RECYCLE_BATCH)
              {
                if (video_buffers_requeue(video_pending,
                                          video_pending_count) == UX_SUCCESS)
                {
                  video_pending_count = 0U;
                }
                else
                {
                  /* Held for the next round; stop draining so the queue gets
                     a chance to free slots. */
                  break;
                }
              }
            }

            if (video_pending_count != 0U)
            {
              if (video_buffers_requeue(video_pending,
                                        video_pending_count) == UX_SUCCESS)
              {
                video_pending_count = 0U;
              }
            }
          }

          /* End of this drain pass (DRAIN pass_max / rec_max). */
          {
            uint32_t pass_c = DWT->CYCCNT - diag_pass_c0;

            if (pass_c > diag_pass_max_c)
            {
              diag_pass_max_c = pass_c;
            }
            if (diag_pass_rec > diag_pass_rec_max)
            {
              diag_pass_rec_max = diag_pass_rec;
            }
            diag_pass_rec = 0U;
          }

          /*
           * Health line. Prints even when nothing arrives, so a silent camera
           * is distinguishable from a stalled application.
           *
           *   payloads    completed isochronous transfers
           *   with_data   how many carried at least one byte
           *   bytes       JPEG payload appended to the frame buffer
           *   frames      frames that passed the SOI/EOI check
           *   err         failed or malformed payloads
           *   drop        payload ring overflows
           *   partial     bytes held in the frame under assembly right now
           */
          {
            ULONG now = tx_time_get();

            /*
             * A camera will accept a mode it cannot actually deliver and then
             * send nothing but zero-length packets forever. Give up on it and
             * move to the next entry of video_capture_modes (1080p -> 720p).
             */
            ULONG elapsed = now - video_stream_start_time;

            UINT no_data  = (video_stream_data_seen == 0U) &&
                            (elapsed >= MS_TO_TICK(VIDEO_NO_DATA_TIMEOUT_MS));

            /* Data without a single complete frame means this resolution is
               not usable, however healthy the payload counters look. */
            UINT no_frame = (video_stream_frame_seen == 0U) &&
                            (elapsed >= MS_TO_TICK(VIDEO_NO_FRAME_TIMEOUT_MS));

            /* Produced frames once but has since gone quiet: the mode is not
               sustainable even though it managed one. Suppressed while a
               capture is held - the stream is deliberately paused then, not
               stalled, and must not be torn down under the consumer. */
            UINT frames_stalled = (video_stream_frame_seen != 0U) &&
                                  (video_frame_hold == 0U) &&
                                  ((now - video_last_frame_time) >=
                                   MS_TO_TICK(VIDEO_FRAME_IDLE_TIMEOUT_MS));

            UINT hires_capture = 0U;

#ifdef AOI_LCD_PREVIEW
            /* A USER1 capture has its own deadline (video_hires_poll): 1080p can
               need longer than these timeouts to settle, and falling back would
               only re-commit it. */
            hires_capture = video_hires_active;
#endif

            if ((video_frame_hold == 0U) && (hires_capture == 0U) &&
                (no_data || no_frame || frames_stalled))
            {
              const CHAR *why = no_data ? "No data"
                                        : (no_frame ? "No complete frame"
                                                    : "Frames stalled");

              USBH_ErrLog(
                  "%s at %lux%lu; trying the next capture mode",
                  why,
                  (unsigned long)selected_mode.width,
                  (unsigned long)selected_mode.height);

              /* Not a single payload arrived: the camera is not going to
                 stream at any resolution, so walking the mode list forever is
                 pointless. Count those rounds and power-cycle VBUS - the
                 bridge comes back. Rounds where data flowed but frames did not
                 assemble are a different problem and must not trigger it. */
              if (no_data)
              {
                video_no_data_rounds++;
                if (video_no_data_rounds >= VIDEO_VBUS_RECOVER_ROUNDS)
                {
                  if (video_vbus_tries < VIDEO_VBUS_RECOVER_TRIES)
                  {
                    USBH_ErrLog("no payload in %lu capture modes; power-cycling "
                                "VBUS to reset the camera",
                                (unsigned long)video_no_data_rounds);
                    video_vbus_cycle_req = 1U;
                  }
                  else if (video_vbus_tries == VIDEO_VBUS_RECOVER_TRIES)
                  {
                    video_vbus_tries++;   /* say this once, then stay quiet */
                    USBH_ErrLog("camera did not recover after %u VBUS cycles. "
                                "It is self-powered: UNPLUG CN18 and "
                                "power-cycle the camera's 12 V for ~10 s, or "
                                "press 'v' to try again.",
                                (unsigned)VIDEO_VBUS_RECOVER_TRIES);
                  }
                }
              }
              else
              {
                video_no_data_rounds = 0U;
              }

              /* Stop the stream before the payload buffers go away: this
                 aborts the pending isochronous transfers. */
              _ux_host_class_video_stop(video);

              video_payload_buffers_release();

              /* Advance to the fallback; wrap so a transient failure at both
                 does not strand the system - conditions change (camera warms
                 up, operator adjusts the microscope). */
              video_capture_mode_index++;
              if (video_capture_mode_index >= VIDEO_CAPTURE_MODE_COUNT)
              {
                video_capture_mode_index = 0U;
              }

              video_streaming_state = VIDEO_IDLE;

              break;
            }

            if ((now - stat_report_time) >= MS_TO_TICK(VIDEO_STAT_INTERVAL_MS))
            {
              USBH_UsrLog(
                  "STAT payloads=%lu with_data=%lu bytes=%lu frames=%lu "
                  "maxframe=%lu jpeg=%lux%lu eof=%lu short=%lu "
                  "cutEOI=%lu cutSOI=%lu hole=%lu defer=%lu err=%lu drop=%lu",
                  (unsigned long)stat_payloads,
                  (unsigned long)stat_payloads_data,
                  (unsigned long)stat_bytes,
                  (unsigned long)stat_frames,
                  (unsigned long)stat_frame_bytes_max,
                  (unsigned long)stat_jpeg_width,
                  (unsigned long)stat_jpeg_height,
                  (unsigned long)stat_eof_payloads,
                  (unsigned long)stat_short_payloads,
                  (unsigned long)stat_discarded_eoi,
                  (unsigned long)stat_discarded_soi,
                  (unsigned long)stat_discarded_hole,
                  (unsigned long)stat_requeue_deferred,
                  (unsigned long)stat_errors,
                  (unsigned long)video_ring_dropped);

              stat_payloads        = 0U;
              stat_payloads_data   = 0U;
              stat_bytes           = 0U;
              stat_errors          = 0U;
              stat_frames          = 0U;
              stat_discarded_eoi   = 0U;
              stat_discarded_soi   = 0U;
              stat_discarded_error = 0U;
              stat_discarded_hole  = 0U;
              stat_requeue_deferred = 0U;
              stat_eof_payloads    = 0U;
              stat_short_payloads  = 0U;
              video_ring_dropped   = 0U;

              USBH_UsrLog(
                  "DIAG end_len good[<=1024:%lu >1024:%lu =2048:%lu] "
                  "cut[<=1024:%lu >1024:%lu =2048:%lu] fid_end=%lu inflight_min=%ld "
                  "loop_gap_max=%luus",
                  (unsigned long)diag_good_le1024, (unsigned long)diag_good_gt1024,
                  (unsigned long)diag_good_eq2048,
                  (unsigned long)diag_cut_le1024, (unsigned long)diag_cut_gt1024,
                  (unsigned long)diag_cut_eq2048,
                  (unsigned long)diag_end_fid, (long)diag_inflight_min,
                  (unsigned long)diag_loop_gap_max_us);

              diag_loop_gap_max_us = 0U;

              USBH_UsrLog(
                  "DRAIN pass_max=%luus rec_max=%lu proc_max=%luus proc_sum=%luus "
                  "rq_max=%luus rq_sum=%luus isr_max=%luus isr_sum=%luus",
                  (unsigned long)diag_c_to_us(diag_pass_max_c),
                  (unsigned long)diag_pass_rec_max,
                  (unsigned long)diag_c_to_us(diag_proc_max_c),
                  (unsigned long)diag_c_to_us(diag_proc_sum_c),
                  (unsigned long)diag_c_to_us(diag_rq_max_c),
                  (unsigned long)diag_c_to_us(diag_rq_sum_c),
                  (unsigned long)diag_c_to_us(aoi_usb_isr_max_c),
                  (unsigned long)diag_c_to_us(aoi_usb_isr_sum_c));

              diag_pass_max_c   = 0U;
              diag_pass_rec_max = 0U;
              diag_proc_max_c   = 0U;
              diag_proc_sum_c   = 0U;
              diag_rq_max_c     = 0U;
              diag_rq_sum_c     = 0U;
              aoi_usb_isr_max_c = 0U;
              aoi_usb_isr_sum_c = 0U;

              diag_good_le1024  = 0U;
              diag_good_gt1024  = 0U;
              diag_good_eq2048  = 0U;
              diag_cut_le1024   = 0U;
              diag_cut_gt1024   = 0U;
              diag_cut_eq2048   = 0U;
              diag_end_fid      = 0U;
              diag_inflight_min = 0x7FFFFFFF;

              USBH_UsrLog(
                  "CUTEOI eoi_inside=%lu eoi_absent=%lu trail_avg=%lu trail_max=%lu trimmed=%lu",
                  (unsigned long)diag_cut_eoi_inside, (unsigned long)diag_cut_eoi_absent,
                  (unsigned long)((diag_cut_eoi_inside != 0U) ?
                                  (diag_cut_trail_sum / diag_cut_eoi_inside) : 0U),
                  (unsigned long)diag_cut_trail_max, (unsigned long)stat_eoi_trimmed);

              stat_eoi_trimmed    = 0U;
              diag_cut_eoi_inside = 0U;
              diag_cut_eoi_absent = 0U;
              diag_cut_trail_sum  = 0U;
              diag_cut_trail_max  = 0U;

#ifdef AOI_LCD_PREVIEW
              {
                extern volatile uint32_t aoi_lcd_t_decode_us, aoi_lcd_t_decode_max_us,
                                         aoi_lcd_t_convert_us, aoi_lcd_t_convert_max_us,
                                         aoi_lcd_t_scale_us, aoi_lcd_t_scale_max_us,
                                         aoi_lcd_dbg_dma2d_frames, aoi_lcd_dbg_dma2d_fail,
                                         aoi_lcd_dbg_sw_frames,
                                         aoi_lcd_dbg_jin_len, aoi_lcd_dbg_to_small,
                                         aoi_lcd_dbg_to_big, aoi_lcd_dbg_jin_pos,
                                         aoi_lcd_dbg_jout;

                USBH_UsrLog("LCDT2 timeouts small=%lu big=%lu last[len=%lu in=%lu out=%lu]",
                            (unsigned long)aoi_lcd_dbg_to_small,
                            (unsigned long)aoi_lcd_dbg_to_big,
                            (unsigned long)aoi_lcd_dbg_jin_len,
                            (unsigned long)aoi_lcd_dbg_jin_pos,
                            (unsigned long)aoi_lcd_dbg_jout);

                USBH_UsrLog("LCDD dma2d_frames=%lu dma2d_last_fail=%lu sw_frames=%lu "
                            "try_pad[%lu %lu %lu %lu] to_pad[%lu %lu %lu %lu] "
                            "err_n=%lu last_err=%d captures=%lu",
                            (unsigned long)aoi_lcd_dbg_dma2d_frames,
                            (unsigned long)aoi_lcd_dbg_dma2d_fail,
                            (unsigned long)aoi_lcd_dbg_sw_frames,
                            (unsigned long)diag_lcd_try_pad[0],
                            (unsigned long)diag_lcd_try_pad[1],
                            (unsigned long)diag_lcd_try_pad[2],
                            (unsigned long)diag_lcd_try_pad[3],
                            (unsigned long)diag_lcd_to_pad[0],
                            (unsigned long)diag_lcd_to_pad[1],
                            (unsigned long)diag_lcd_to_pad[2],
                            (unsigned long)diag_lcd_to_pad[3],
                            (unsigned long)video_preview_err_n,
                            video_preview_last_err,
                            (unsigned long)aoi_capture_count);

                USBH_UsrLog(
                    "LCDT show avg=%lums max=%lums n=%lu | decode %lu/%luus "
                    "convert %lu/%luus scale+awb %lu/%luus (last/max)",
                    (unsigned long)((diag_show_n != 0U) ? (diag_show_ms_sum / diag_show_n) : 0U),
                    (unsigned long)diag_show_ms_max, (unsigned long)diag_show_n,
                    (unsigned long)aoi_lcd_t_decode_us, (unsigned long)aoi_lcd_t_decode_max_us,
                    (unsigned long)aoi_lcd_t_convert_us, (unsigned long)aoi_lcd_t_convert_max_us,
                    (unsigned long)aoi_lcd_t_scale_us, (unsigned long)aoi_lcd_t_scale_max_us);

                diag_show_ms_sum         = 0U;
                diag_show_ms_max         = 0U;
                diag_show_n              = 0U;
                aoi_lcd_t_decode_max_us  = 0U;
                aoi_lcd_t_convert_max_us = 0U;
                aoi_lcd_t_scale_max_us   = 0U;
              }
#endif

              stat_report_time = now;
            }
          }

          break;
        }


        /* ============================================================= */
        case VIDEO_WAIT:
        default:
        {
          /*
           * Recovery, not a resting place.
           *
           * Every error path lands here, and leaving it as a bare sleep made it
           * a silent dead end: the thread stayed alive, printed nothing, and
           * the stream never came back. Back off, step to the next capture mode
           * and retry, so a failure at one resolution cannot strand the system.
           */
          USBH_ErrLog("Stream fault at %lux%lu; retrying from the next capture mode",
                      (unsigned long)selected_mode.width,
                      (unsigned long)selected_mode.height);

          /* Some of the ways in here leave the isochronous stream running with
             buffers still queued in USBX (a failed transfer_buffers_add() or
             semaphore get in VIDEO_READ). Freeing them first would let the
             controller keep DMAing payloads into memory back in the pool -
             the same class of bug as the 0x19 double frees. Stop the stream
             before releasing, as the no-data/no-frame path in VIDEO_READ does.
             Skipped when no buffers exist, i.e. nothing was streaming. */
          if (video_payload_count != 0U)
          {
            _ux_host_class_video_stop(video);
          }
          video_payload_buffers_release();

          video_active_width  = 0U;
          video_active_height = 0U;

          tx_thread_sleep(MS_TO_TICK(500));

          video_capture_mode_index++;
          if (video_capture_mode_index >= VIDEO_CAPTURE_MODE_COUNT)
          {
            video_capture_mode_index = 0U;
          }

          video_streaming_state = VIDEO_IDLE;

          break;
        }
      }
    }
    else
    {
      /*
       * No LIVE video-class device.
       *
       * Release the payload buffers so the next camera insertion starts from
       * scratch.
       */
      if (video_payload_buffers[0] != UX_NULL)
      {
        video_payload_buffers_release();

        video_capture_state_reset();
      }

      ux_utility_memory_set(&selected_mode, 0, sizeof(selected_mode));

      /* Next insertion starts again from the preferred capture mode. */
      video_capture_mode_index = 0U;

      endpoint_dump_done = 0U;

      /* A device sitting at the port that never becomes a video instance is
         its own failure mode, and a silent one: USBX prints nothing, the LCD
         stays black and the log only shows the health line. Seen after the
         HY-6110's bridge wedged - HPRT said connect=1, port enabled, and no
         enumeration ever completed. Report it, and spend the same bounded
         VBUS cycles on it as on a silent stream. */
      {
        static ULONG no_instance_since = 0U;
        ULONG        now_t             = tx_time_get();
        uint8_t      gdp               = 0U;
        uint32_t     hprt              = 0U;

        if (no_instance_since == 0U)
        {
          no_instance_since = now_t;
        }
        else if ((now_t - no_instance_since) >= MS_TO_TICK(15000U))
        {
          no_instance_since = now_t;

          AOI_CameraPort_Status(&gdp, &hprt);
          if ((hprt & 1UL) != 0UL)   /* something is attached, just not usable */
          {
            USBH_ErrLog("camera attached (HPRT=0x%08lX) but no video instance "
                        "after 15 s", (unsigned long)hprt);
            if (video_vbus_tries < VIDEO_VBUS_RECOVER_TRIES)
            {
              video_vbus_cycle_req = 1U;
            }
            else if (video_vbus_tries == VIDEO_VBUS_RECOVER_TRIES)
            {
              video_vbus_tries++;
              USBH_ErrLog("camera did not recover after %u VBUS cycles. It is "
                          "self-powered: UNPLUG CN18 and power-cycle the "
                          "camera's 12 V for ~10 s, or press 'v' to try again.",
                          (unsigned)VIDEO_VBUS_RECOVER_TRIES);
            }
          }
        }

        if (video != UX_NULL)
        {
          no_instance_since = 0U;   /* it came back; restart the patience */
        }
      }

      tx_thread_sleep(
          MS_TO_TICK(10));
    }
  }
}


/**
  * @brief  USBX isochronous video transfer completion callback.
  * @param  transfer_request completed USBX transfer
  * @retval none
  * @note   May run in interrupt context.  It must not block, so it only
  *         records the payload and wakes the video thread, which does the
  *         parsing and re-queues the buffer.
  */
VOID video_transfer_callback(UX_TRANSFER *transfer_request)
{
  ULONG next;

  if (transfer_request == UX_NULL)
  {
    return;
  }

  /* This buffer has left the queue. Reaching zero means the endpoint has no
     buffer for the next microframe and its payload is lost. */
  video_inflight--;

  if (video_inflight < diag_inflight_min)
  {
    diag_inflight_min = video_inflight;
  }

  if (video_inflight <= 0)
  {
    video_queue_starved = 1U;
  }

  next = video_ring_head + 1U;
  if (next == VIDEO_RING_SIZE)
  {
    next = 0U;
  }

  if (next == video_ring_tail)
  {
    /*
     * Unreachable while VIDEO_RING_SIZE > VIDEO_PAYLOAD_BUFFER_MAX, since
     * at most that many payloads can be in flight.  Kept as
     * a guard: overwriting an unconsumed entry would leak its buffer.
     */
    video_ring_dropped++;

    return;
  }

  video_ring[video_ring_head].data =
      transfer_request->ux_transfer_request_data_pointer;

  video_ring[video_ring_head].length =
      transfer_request->ux_transfer_request_actual_length;

  video_ring[video_ring_head].status =
      transfer_request->ux_transfer_request_completion_code;

  /*
   * Clear the residual length before this UX_TRANSFER slot is reused.
   *
   * _ux_host_class_video_transfer_buffer_add() does not reset it, and the
   * STM32 HCD arms the DMA at
   *   ed->ux_stm32_ed_data + ux_transfer_request_actual_length
   * (ux_hcd_stm32_callback.c:392, ux_hcd_stm32_periodic_schedule.c:265).
   * Leaving the previous count in place would make the next transfer on this
   * slot write past the end of its payload buffer.
   *
   * Safe to do here: the HCD has already chained to the next transfer by the
   * time this callback runs (ux_hcd_stm32_callback.c:411).
   */
  transfer_request->ux_transfer_request_actual_length = 0U;

  video_ring_head = next;

  /*
   * Do not put the semaphore for every payload: at one per 125 us that is 8000
   * ThreadX operations and context switches a second at priority 30, which
   * starved the priority-31 preview thread. Wake the video thread once
   * VIDEO_WAKE_BATCH records have queued: 8 records is 1 ms, far inside the
   * 38-buffer (4.75 ms) budget, and the thread's 1-tick semaphore timeout
   * still bounds the latency if the stream stops short of a batch.
   *
   * (This used to also wake on "a payload with data landing in an empty ring",
   * but that test read ux_transfer_request_actual_length after the line above
   * had cleared it, so it never fired. The 29 fps 720p preview and the 1080p
   * captures were all measured with batch-only wake-ups; making the dead test
   * live would add a wake-up per payload during every frame burst, so it was
   * removed rather than fixed.)
   */
#define VIDEO_WAKE_BATCH  8U
  {
    ULONG queued = (video_ring_head >= video_ring_tail) ?
                   (video_ring_head - video_ring_tail) :
                   ((VIDEO_RING_SIZE - video_ring_tail) + video_ring_head);

    if (queued == VIDEO_WAKE_BATCH)
    {
      tx_semaphore_put(&video_transfer_semaphore);
    }
  }
}

/* USER CODE END 1 */
