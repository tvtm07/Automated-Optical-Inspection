/**
  ******************************************************************************
  * @file    network_cls.h
  * @author  STEdgeAI
  * @date    2026-11-02 10:43:04
  * @brief   Minimal description of the generated c-implemention of the network
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2025-2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  ******************************************************************************
  */
#ifndef LL_ATON_NETWORK_CLS_H
#define LL_ATON_NETWORK_CLS_H

/******************************************************************************/
#define LL_ATON_NETWORK_CLS_C_MODEL_NAME        "network_cls"
#define LL_ATON_NETWORK_CLS_ORIGIN_MODEL_NAME   "model2_int8"

/************************** USER ALLOCATED IOs ********************************/
// No user allocated inputs
// No user allocated outputs

/************************** INPUTS ********************************************/
#define LL_ATON_NETWORK_CLS_IN_NUM        (1)    // Total number of input buffers
// Input buffer 1 -- Input_2_out_0
#define LL_ATON_NETWORK_CLS_IN_1_ALIGNMENT   (32)
#define LL_ATON_NETWORK_CLS_IN_1_SIZE_BYTES  (49152)

/************************** OUTPUTS *******************************************/
#define LL_ATON_NETWORK_CLS_OUT_NUM        (1)    // Total number of output buffers
// Output buffer 1 -- Quantize_250_out_0
#define LL_ATON_NETWORK_CLS_OUT_1_ALIGNMENT   (32)
#define LL_ATON_NETWORK_CLS_OUT_1_SIZE_BYTES  (2)

#endif /* LL_ATON_NETWORK_CLS_H */
