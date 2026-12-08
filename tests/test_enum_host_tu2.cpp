/* SPDX-License-Identifier: Apache-2.0 */
#include "fixtures/shared_cpp_enum.hpp"
#include "ordatrix/ordatrix.hpp"

const odx_enum_desc_t *tu2_valve_enum_desc() noexcept { return odx::LinkValueTraits<shared_cpp::Valve>::enum_desc(); }

const odx_enum_desc_t *tu2_collision_enum_desc() noexcept {
    return odx::LinkValueTraits<shared_cpp::CollisionEnum>::enum_desc();
}
