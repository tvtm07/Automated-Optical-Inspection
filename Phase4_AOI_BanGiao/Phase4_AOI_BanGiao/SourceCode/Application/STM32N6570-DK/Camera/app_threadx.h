/**
  ******************************************************************************
  * @file    app_threadx.h
  * @brief   ThreadX application entry points for the Phase 4 AOI firmware.
  ******************************************************************************
  */
#ifndef __APP_THREADX_H
#define __APP_THREADX_H

#ifdef __cplusplus
extern "C" {
#endif

#include "tx_api.h"

/** Priorities, all in one place so the ordering is reviewable:
  *   10  USBX host stack threads (enumeration, HCD) - app_usbx_host.h
  *   20  AOI inspection thread (main.c) - runs the models, owns USER1
  *   30  video thread - drains USB payloads into whole JPEG frames
  *   31  LCD preview thread - JPEG decode + scale + blit
  * The AOI thread sits above the camera threads on purpose: inference must not
  * be starved by the preview, and an inspection run tolerates a paused preview.
  */
#define AOI_THREAD_PRIO        20U
#define AOI_THREAD_STACK_SIZE  (16U * 1024U)

/** @brief Create the application's own threads. Called from tx_application_define(). */
UINT App_ThreadX_Init(VOID *memory_ptr);

/** @brief Start the ThreadX kernel. Never returns. */
void MX_ThreadX_Init(void);

/** @brief The AOI inspection thread body - implemented in main.c. */
VOID AOI_Thread_Entry(ULONG thread_input);

/** @brief Bytes of the AOI thread's stack never touched so far, and its size. */
ULONG AOI_Thread_StackFree(VOID);
ULONG AOI_Thread_StackSize(VOID);

#ifdef __cplusplus
}
#endif
#endif /* __APP_THREADX_H */
