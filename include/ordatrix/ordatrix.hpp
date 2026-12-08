/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file ordatrix.hpp
 * @brief Umbrella C++20 header-only wrapper for the Ordatrix protocol library (`namespace odx`).
 * @note Optional embedded modules (`odx_router.hpp`, `odx_arq.hpp`, `odx_rs485.hpp`, `odx_scope.hpp`,
 *       `odx_persist.hpp`, `odx_ota.hpp`) and optional transport, RTOS, MCU, and hardware CRC
 *       adapters under `adapters/` are included independently when their CMake targets are linked.
 */
#ifndef ORDATRIX_HPP
#define ORDATRIX_HPP

#include "ordatrix/ordatrix.h"
#include "ordatrix/detail/odx_cbor_bind.hpp"
#include "ordatrix/detail/odx_cpp_core.hpp"
#include "ordatrix/detail/odx_reflect.hpp"
#include "ordatrix/detail/odx_cpp_opts.hpp"
#include "ordatrix/detail/odx_cpp_dgram.hpp"
#include "ordatrix/detail/odx_cpp_session.hpp"
#include "ordatrix/detail/odx_cpp_schema.hpp"
#include "ordatrix/detail/odx_cpp_link.hpp"
#include "ordatrix/detail/odx_cpp_node_fwd.hpp"

#endif /* ORDATRIX_HPP */
