/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_version.h
 * @brief Library semantic version and protocol version macros and helpers.
 */
#ifndef ODX_VERSION_H
#define ODX_VERSION_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/// @brief Token-paste helper for unsigned integer version macros.
#define ODX_VER_U_(x) x##U
/// @brief Convert a numeric version component macro to an unsigned constant.
#define ODX_VER_U(x) ODX_VER_U_(x)

/// @brief Major version number (numeric token).
#define ODX_VERSION_MAJOR_NUM 1
/// @brief Minor version number (numeric token).
#define ODX_VERSION_MINOR_NUM 0
/// @brief Patch version number (numeric token).
#define ODX_VERSION_PATCH_NUM 0

/// @brief Unsigned major library version constant.
#define ODX_VERSION_MAJOR ODX_VER_U(ODX_VERSION_MAJOR_NUM)
/// @brief Unsigned minor library version constant.
#define ODX_VERSION_MINOR ODX_VER_U(ODX_VERSION_MINOR_NUM)
/// @brief Unsigned patch library version constant.
#define ODX_VERSION_PATCH ODX_VER_U(ODX_VERSION_PATCH_NUM)
/// @brief On-wire Ordatrix protocol version byte written to every frame header.
#define ODX_PROTO_VERSION 1U

/** @brief Return the human-readable library version string (e.g. `"1.0.0"`). */
const char *odx_version_string(void);
/** @brief Return the packed `(major << 16) | (minor << 8) | patch` library version. */
uint32_t odx_version_packed(void);

#ifdef __cplusplus
}
#endif

#endif /* ODX_VERSION_H */
