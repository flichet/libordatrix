/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_TEST_SHARED_CPP_ENUM_HPP
#define ODX_TEST_SHARED_CPP_ENUM_HPP

#include <cstdint>

#include "ordatrix/odx_enum.h"

namespace shared_cpp {

enum class Valve : uint8_t { CLOSED = 1U, OPEN = 2U };
ODX_ENUM(Valve, CLOSED, OPEN);

enum class CollisionEnum : uint8_t { items = 1U, desc = 2U };
ODX_ENUM(CollisionEnum, items, desc);

} /* namespace shared_cpp */

#endif /* ODX_TEST_SHARED_CPP_ENUM_HPP */
