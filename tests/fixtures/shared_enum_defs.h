/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_TEST_SHARED_ENUM_DEFS_H
#define ODX_TEST_SHARED_ENUM_DEFS_H

#include "ordatrix/odx_enum.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { ODX_SM_FAULT = -1, ODX_SM_IDLE = 0, ODX_SM_RUN = 1 } shared_motor_mode_t;

#ifdef __cplusplus
}
#endif

ODX_ENUM(shared_motor_mode_t, ODX_SM_FAULT, ODX_SM_IDLE, ODX_SM_RUN);

#endif /* ODX_TEST_SHARED_ENUM_DEFS_H */
