/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file ordatrix.h
 * @brief Umbrella C11 header for the Ordatrix core protocol library.
 * @note Optional embedded modules (`odx_router.h`, `odx_arq.h`, `odx_rs485.h`, `odx_scope.h`,
 *       `odx_persist.h`, `odx_ota.h`) and optional transport, RTOS, MCU, and hardware CRC adapters
 *       under `adapters/` are included independently when their CMake targets are linked.
 */
#ifndef ORDATRIX_H
#define ORDATRIX_H

#include "ordatrix/odx_version.h"
#include "ordatrix/odx_types.h"
#include "ordatrix/odx_units.h"
#include "ordatrix/odx_endian.h"
#include "ordatrix/odx_crc.h"
#include "ordatrix/odx_frame.h"
#include "ordatrix/odx_io.h"
#include "ordatrix/odx_callbacks.h"
#include "ordatrix/odx_dgram.h"
#include "ordatrix/odx_cbor.h"
#include "ordatrix/odx_session.h"
#include "ordatrix/odx_schema.h"
#include "ordatrix/odx_enum.h"
#include "ordatrix/odx_blob.h"
#include "ordatrix/odx_xfer.h"
#include "ordatrix/odx_link.h"

#endif /* ORDATRIX_H */
