 /**
 ******************************************************************************
 * @file    app_config.h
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

#ifndef APP_CONFIG
#define APP_CONFIG

#include "arm_math.h"

#define USE_DCACHE

/*Defines: CMW_MIRRORFLIP_NONE; CMW_MIRRORFLIP_FLIP; CMW_MIRRORFLIP_MIRROR; CMW_MIRRORFLIP_FLIP_MIRROR;*/
#define CAMERA_FLIP CMW_MIRRORFLIP_NONE

#define ASPECT_RATIO_CROP       (1) /* Crop both pipes to nn input aspect ratio; Original aspect ratio kept */
#define ASPECT_RATIO_FIT        (2) /* Resize both pipe to NN input aspect ratio; Original aspect ratio not kept */
#define ASPECT_RATIO_FULLSCREEN (3) /* Resize camera image to NN input size and display a maximized image. See Doc/Build-Options.md#aspect-ratio-mode */
#define ASPECT_RATIO_MODE ASPECT_RATIO_CROP

/* Model Related Info */
/* model1_yolov8n_v1's output was intentionally left FLOAT32 (not quantized to
 * int8) by the earlier quantization fix, so the postprocess wrapper must be
 * the float-output variant (UF), not UI (which expects an int8 output with a
 * scale/zero-point array - dereferencing the (absent) scale array's NULL
 * data pointer caused a HardFault in app_postprocess_init(), before any
 * UART/LCD output - this is what was silently stuck at boot). */
#define POSTPROCESS_TYPE    POSTPROCESS_OD_YOLO_V8_UF

#define COLOR_BGR (0)
#define COLOR_RGB (1)
#define COLOR_MODE    COLOR_RGB

/* Classes */
#define NB_CLASSES   (1)
#define CLASSES_TABLE const char* classes_table[NB_CLASSES] = {\
   "pad"}\

/* I/O configuration */
/* Postprocessing YOLOv8 configuration (model1_yolov8n_v1 best_int8, 640x256, single class) */
#define AI_OD_YOLOV8_PP_TOTAL_BOXES       (3360)
#define AI_OD_YOLOV8_PP_NB_CLASSES        (1)

/* Postprocessing */
#define AI_OD_YOLOV8_PP_CONF_THRESHOLD    (0.3500000000f) /* HW-confirmed; 0.1 leaked spurious low-conf boxes + slowed NMS */
#define AI_OD_YOLOV8_PP_IOU_THRESHOLD     (0.4000000000f) /* pads are ~66 px apart; 0.4 merges split/double detections */
#define AI_OD_YOLOV8_PP_MAX_BOXES_LIMIT   (100)

/* Display */
#define WELCOME_MSG_1         "model1_yolov8n_v1 best_int8 (pad detection)"
#define WELCOME_MSG_2         "Model Running in STM32 MCU internal memory"

#endif
