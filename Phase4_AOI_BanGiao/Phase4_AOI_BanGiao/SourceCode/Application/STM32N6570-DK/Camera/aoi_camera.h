/**
  ******************************************************************************
  * @file    aoi_camera.h
  * @brief   Camera acquisition module for the AOI system.
  ******************************************************************************
  *
  * Covers stage 2 of the AOI development plan: obtain a complete MJPEG frame
  * from the HY-6110 over USB-UVC. Everything downstream - JPEG decode, LCD
  * preview, pad detection, classification - consumes frames through this
  * interface and needs to know nothing about USBX, UVC or isochronous
  * transfers.
  *
  * Model of operation
  * ------------------
  * A background thread keeps the camera streaming and assembles payloads into
  * whole JPEG frames. The stream itself is not exposed: frames arrive far
  * faster than inspection needs them, and most are discarded. What the
  * application asks for is a single good frame, on demand:
  *
  *     AOI_Camera_CaptureRequest();
  *     if (AOI_Camera_CaptureWait(&image, 5000) == AOI_CAMERA_OK)
  *     {
  *         ... decode image.data, image.size ...
  *         AOI_Camera_CaptureRelease();
  *     }
  *
  * The buffer handed back stays valid until AOI_Camera_CaptureRelease(), which
  * must be called before another capture can be taken. There is no copy: the
  * frame is frozen in place in the one assembly buffer and the stream pauses
  * assembling into it until you release. Inspection does not need new frames
  * while it decodes and runs the models, and the saved ~640 KB of RAM goes to
  * those models instead. Keep the hold short - release as soon as the JPEG is
  * decoded into your own buffer.
  *
  * Resolution
  * ----------
  * Fixed at AOI_CAMERA_TARGET_WIDTH x AOI_CAMERA_TARGET_HEIGHT (1920x1080).
  * That is the HY-6110's real optical resolution: its sensor reads out at
  * 1080p and everything it advertises above that (2084x1536, 2592x1944,
  * "4K" 3840x2160) is the bridge chip upscaling a ~2 MP image - no extra
  * detail for inspection, and a 4K commit just quadruples the isochronous
  * payloads per frame, so a single dropped payload truncates the JPEG far
  * more often. 1080p MJPEG is committed directly, no mode negotiation; if
  * the camera refuses it the module drops once to 1280x720.
  * Ask AOI_Camera_GetActiveMode() what it settled on rather than assuming, and
  * scale ROI coordinates from the size reported in AOI_CameraImage_t.
  *
  * Integrity
  * ---------
  * Only frames that are whole are ever returned. A JPEG missing payloads in the
  * middle still starts with SOI and ends with EOI and decodes into a picture
  * that is correct at the top and garbage below - unusable for inspection and
  * dangerous because it looks plausible. Such frames are rejected internally
  * and counted in AOI_CameraStats_t.
  *
  ******************************************************************************
  */

#ifndef __AOI_CAMERA_H__
#define __AOI_CAMERA_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "ux_api.h"

/* Resolution committed to the camera. The HY-6110's sensor is ~2 MP; this is
   its native readout. The module may drop to 1280x720 if 1080p will not
   stream, but never asks for more. */
#define AOI_CAMERA_TARGET_WIDTH      1920U
#define AOI_CAMERA_TARGET_HEIGHT     1080U

/** Return codes. */
typedef enum
{
  AOI_CAMERA_OK = 0,        /**< operation succeeded                        */
  AOI_CAMERA_TIMEOUT,       /**< no complete frame within the timeout       */
  AOI_CAMERA_NOT_STREAMING, /**< camera absent or not yet negotiated        */
  AOI_CAMERA_BUSY,          /**< previous image not released yet            */
  AOI_CAMERA_PARAM          /**< bad argument                               */
} AOI_CameraStatus_t;

/** Where the acquisition thread currently is. */
typedef enum
{
  AOI_CAMERA_STATE_NO_DEVICE = 0, /**< nothing enumerated                   */
  AOI_CAMERA_STATE_NEGOTIATING,   /**< probing modes                        */
  AOI_CAMERA_STATE_STREAMING,     /**< delivering frames                    */
  AOI_CAMERA_STATE_FAULT          /**< gave up on every advertised mode     */
} AOI_CameraState_t;

/**
  * @brief One complete JPEG frame.
  * @note  data points into module-owned memory and is valid only until
  *        AOI_Camera_CaptureRelease().
  */
typedef struct
{
  UCHAR *data;    /**< JPEG bytes, starting at SOI                          */
  ULONG  size;    /**< length in bytes                                      */
  ULONG  width;   /**< as encoded in the JPEG SOF marker, not as requested  */
  ULONG  height;
} AOI_CameraImage_t;

/**
  * @brief Acquisition health, for logging and for the integration tests in
  *        stage 8 of the plan.
  */
typedef struct
{
  ULONG frames_completed;  /**< whole frames since streaming began          */
  ULONG frames_truncated;  /**< camera stopped mid-frame                    */
  ULONG frames_holed;      /**< payloads lost by the host                   */
  ULONG last_frame_bytes;  /**< size of the most recent complete frame      */
  ULONG largest_frame_bytes; /**< high water mark, use this to size buffers */
  ULONG active_width;      /**< mode actually streaming                     */
  ULONG active_height;
} AOI_CameraStats_t;

/**
  * @brief  Start the acquisition thread. Call once at start-up.
  * @note   Returns as soon as the thread is running; the camera may not be
  *         plugged in yet. Poll AOI_Camera_GetState() or simply call
  *         AOI_Camera_CaptureWait() with a generous timeout.
  */
AOI_CameraStatus_t AOI_Camera_Init(void);

/**
  * @brief  Ask for the next complete frame to be kept.
  * @retval AOI_CAMERA_BUSY if a previous image has not been released.
  */
AOI_CameraStatus_t AOI_Camera_CaptureRequest(void);

/**
  * @brief  Block until the requested frame is ready.
  * @param  image      filled in on success
  * @param  timeout_ms how long to wait
  * @note   A complete frame normally lands within a few hundred ms, but allow
  *         a second or two: frames with a lost payload are rejected and the
  *         next whole one is waited for.
  */
AOI_CameraStatus_t AOI_Camera_CaptureWait(AOI_CameraImage_t *image,
                                          ULONG timeout_ms);

/**
  * @brief  Release the captured image so another capture can be taken.
  */
VOID AOI_Camera_CaptureRelease(void);

/**
  * @brief  Convenience wrapper: request, wait, and return one frame.
  */
AOI_CameraStatus_t AOI_Camera_Capture(AOI_CameraImage_t *image,
                                      ULONG timeout_ms);

/** @brief Current acquisition state. */
AOI_CameraState_t AOI_Camera_GetState(void);

/** @brief Resolution actually being streamed. Zero while not streaming. */
AOI_CameraStatus_t AOI_Camera_GetActiveMode(ULONG *width, ULONG *height);

/** @brief Acquisition counters. */
VOID AOI_Camera_GetStats(AOI_CameraStats_t *stats);

/**
  * @brief  Write one image to the UART as base64, framed by
  *         -----BEGIN JPEG BASE64----- / -----END JPEG BASE64-----.
  * @note   Development aid for getting a picture onto a PC before the LCD and
  *         storage paths exist. Blocking, and slow in proportion to image size.
  */
VOID AOI_Camera_DumpBase64(const AOI_CameraImage_t *image);

#ifdef __cplusplus
}
#endif

#endif /* __AOI_CAMERA_H__ */
