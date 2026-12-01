/**
  ******************************************************************************
  * @file    usb_frame_rx.c
  * @brief   Frame-assembly state machine on top of the raw USBX_CDC_Read()
  *          byte stream - see usb_frame_rx.h for the wire format.
  ******************************************************************************
  */
#include <string.h>
#include <stdio.h>

#include "usb_frame_rx.h"
#include "usbx_cdc.h"

static const uint8_t LIVE_MAGIC[4]  = { 0xAA, 0x55, 0xAA, 0x55 };
static const uint8_t HIRES_MAGIC[4] = { 0x1A, 0x2B, 0x3C, 0x4D };
/* Board -> PC capture request (see aoi_capture.c). Arbitrary single byte;
 * the PC side (Tools/pc_send_webcam.py) just checks for any incoming byte. */
static const uint8_t CAPTURE_REQUEST_BYTE = 'C';

typedef enum
{
  RX_WAIT_MAGIC = 0,
  RX_WAIT_PAYLOAD
} usb_frame_rx_state_t;

typedef enum
{
  FRAME_NONE = 0,
  FRAME_LIVE,
  FRAME_HIRES
} usb_frame_kind_t;

static usb_frame_rx_state_t state;
static usb_frame_kind_t     current_kind;
static uint8_t  magic_buf[4];
static uint32_t magic_have;
static uint32_t recv_have;

/* LIVE: small enough to double-buffer (staging + latest) like before. */
__attribute__((section(".psram_bss")))
static uint8_t  live_recv_buf[USB_LIVE_FRAME_SIZE];
__attribute__((section(".psram_bss")))
static uint8_t  latest_live_frame[USB_LIVE_FRAME_SIZE];
static int      latest_live_valid;

/* HIRES: big (~6MB) and only ever one in flight (request -> one frame ->
 * consumed) - write straight into the destination, no staging copy. */
__attribute__((section(".psram_bss")))
static uint8_t  hires_frame[USB_HIRES_FRAME_SIZE];
static volatile int hires_ready;

void USBFrameRx_Init(void)
{
  state = RX_WAIT_MAGIC;
  current_kind = FRAME_NONE;
  magic_have = 0;
  recv_have = 0;
  latest_live_valid = 0;
  hires_ready = 0;
}

int USBFrameRx_Poll(void)
{
  uint8_t chunk_buf[512];
  int new_live_frame = 0;

  /* Drain several USB packets per call, not just one. The main loop can be
   * away for milliseconds at a time (LCD paint, inference) and a single
   * 512-byte read per visit cannot keep pace with the PC's stream - the
   * OUT endpoint backs up. Cap the burst (~48 KB) so painting still gets a
   * turn. */
  for (int burst = 0; burst < 96; burst++)
  {
  uint32_t got = USBX_CDC_Read(chunk_buf, sizeof(chunk_buf));
  uint32_t idx = 0;

  if (got == 0)
  {
    break;
  }

  while (idx < got)
  {
    if (state == RX_WAIT_MAGIC)
    {
      magic_buf[magic_have++] = chunk_buf[idx++];
      if (magic_have == 4)
      {
        if (memcmp(magic_buf, LIVE_MAGIC, 4) == 0)
        {
          state = RX_WAIT_PAYLOAD;
          current_kind = FRAME_LIVE;
          recv_have = 0;
        }
        else if (memcmp(magic_buf, HIRES_MAGIC, 4) == 0)
        {
          state = RX_WAIT_PAYLOAD;
          current_kind = FRAME_HIRES;
          recv_have = 0;
          printf("  [rx] HIRES magic seen - assembling %lu bytes\n",
                 (unsigned long)USB_HIRES_FRAME_SIZE);
        }
        else
        {
          /* Not a magic sequence yet - slide the 4-byte window by one byte
           * and keep scanning (re-sync with the stream). */
          memmove(magic_buf, magic_buf + 1, 3);
          magic_have = 3;
        }
      }
    }
    else /* RX_WAIT_PAYLOAD */
    {
      uint32_t frame_size = (current_kind == FRAME_LIVE) ? USB_LIVE_FRAME_SIZE : USB_HIRES_FRAME_SIZE;
      uint8_t *dst = (current_kind == FRAME_LIVE) ? live_recv_buf : hires_frame;
      uint32_t remain = frame_size - recv_have;
      uint32_t avail = got - idx;
      uint32_t take = (avail < remain) ? avail : remain;

      memcpy(dst + recv_have, chunk_buf + idx, take);
      recv_have += take;
      idx += take;

      if (recv_have == frame_size)
      {
        if (current_kind == FRAME_LIVE)
        {
          memcpy(latest_live_frame, live_recv_buf, USB_LIVE_FRAME_SIZE);
          latest_live_valid = 1;
          new_live_frame = 1;
        }
        else
        {
          /* hires_frame was filled in place - just flag it ready. */
          hires_ready = 1;
        }
        state = RX_WAIT_MAGIC;
        current_kind = FRAME_NONE;
        magic_have = 0;
      }
    }
  }
  } /* burst */

  return new_live_frame;
}

uint8_t *USBFrameRx_GetLatestFrame(void)
{
  return latest_live_valid ? latest_live_frame : NULL;
}

int USBFrameRx_RequestCapture(void)
{
  hires_ready = 0;
  return (int)USBX_CDC_Write(&CAPTURE_REQUEST_BYTE, 1);
}

int USBFrameRx_HiresReady(void)
{
  return hires_ready;
}

uint8_t *USBFrameRx_TakeHiresFrame(void)
{
  hires_ready = 0;
  return hires_frame;
}
