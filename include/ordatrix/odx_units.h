/* SPDX-License-Identifier: Apache-2.0 */
/**
 * @file odx_units.h
 * @brief Compact engineering unit codes (`unit_code`) and SI decimal prefixes (`si_prefix`).
 */
#ifndef ODX_UNITS_H
#define ODX_UNITS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @cond INTERNAL */
#ifdef __cplusplus
#define ODX_UNIT_CAST_(T, v) static_cast<T>(v)
#else
#define ODX_UNIT_CAST_(T, v) ((T)(v))
#endif
/** @endcond */

/** @brief Decimal SI power-of-10 exponent (`[-24 .. +24]`). */
typedef int8_t odx_si_prefix_t;

#define ODX_SI_YOCTO ODX_UNIT_CAST_(int8_t, -24) /**< `10^-24` yocto prefix. */
#define ODX_SI_ZEPTO ODX_UNIT_CAST_(int8_t, -21) /**< `10^-21` zepto prefix. */
#define ODX_SI_ATTO ODX_UNIT_CAST_(int8_t, -18)  /**< `10^-18` atto prefix. */
#define ODX_SI_FEMTO ODX_UNIT_CAST_(int8_t, -15) /**< `10^-15` femto prefix. */
#define ODX_SI_PICO ODX_UNIT_CAST_(int8_t, -12)  /**< `10^-12` pico prefix. */
#define ODX_SI_NANO ODX_UNIT_CAST_(int8_t, -9)   /**< `10^-9` nano prefix. */
#define ODX_SI_MICRO ODX_UNIT_CAST_(int8_t, -6)  /**< `10^-6` micro prefix. */
#define ODX_SI_MILLI ODX_UNIT_CAST_(int8_t, -3)  /**< `10^-3` milli prefix. */
#define ODX_SI_CENTI ODX_UNIT_CAST_(int8_t, -2)  /**< `10^-2` centi prefix. */
#define ODX_SI_DECI ODX_UNIT_CAST_(int8_t, -1)   /**< `10^-1` deci prefix. */
#define ODX_SI_NONE ODX_UNIT_CAST_(int8_t, 0)    /**< `10^0` unity prefix. */
#define ODX_SI_DECA ODX_UNIT_CAST_(int8_t, 1)    /**< `10^1` deca prefix. */
#define ODX_SI_HECTO ODX_UNIT_CAST_(int8_t, 2)   /**< `10^2` hecto prefix. */
#define ODX_SI_KILO ODX_UNIT_CAST_(int8_t, 3)    /**< `10^3` kilo prefix. */
#define ODX_SI_MEGA ODX_UNIT_CAST_(int8_t, 6)    /**< `10^6` mega prefix. */
#define ODX_SI_GIGA ODX_UNIT_CAST_(int8_t, 9)    /**< `10^9` giga prefix. */
#define ODX_SI_TERA ODX_UNIT_CAST_(int8_t, 12)   /**< `10^12` tera prefix. */
#define ODX_SI_PETA ODX_UNIT_CAST_(int8_t, 15)   /**< `10^15` peta prefix. */
#define ODX_SI_EXA ODX_UNIT_CAST_(int8_t, 18)    /**< `10^18` exa prefix. */
#define ODX_SI_ZETTA ODX_UNIT_CAST_(int8_t, 21)  /**< `10^21` zetta prefix. */
#define ODX_SI_YOTTA ODX_UNIT_CAST_(int8_t, 24)  /**< `10^24` yotta prefix. */

/** @brief Return true if decimal SI exponent `exp` lies within `[-24 .. +24]`. */
static inline bool odx_si_prefix_valid(int8_t exp) { return (exp >= -24) && (exp <= 24); }

#define ODX_UNIT_NONE ODX_UNIT_CAST_(uint16_t, 0U)    /**< No unit assigned. */
#define ODX_UNIT_ONE ODX_UNIT_CAST_(uint16_t, 1U)     /**< Dimensionless unit ratio (`1`). */
#define ODX_UNIT_PERCENT ODX_UNIT_CAST_(uint16_t, 2U) /**< Percent (`%`). */
#define ODX_UNIT_PPM ODX_UNIT_CAST_(uint16_t, 3U)     /**< Parts per million (`ppm`). */
#define ODX_UNIT_DECIBEL ODX_UNIT_CAST_(uint16_t, 4U) /**< Decibel (`dB`). */

#define ODX_UNIT_SECOND ODX_UNIT_CAST_(uint16_t, 10U) /**< Second (`s`). */
#define ODX_UNIT_HERTZ ODX_UNIT_CAST_(uint16_t, 11U)  /**< Hertz (`Hz`). */
#define ODX_UNIT_RPM ODX_UNIT_CAST_(uint16_t, 12U)    /**< Revolutions per minute (`rpm`). */

#define ODX_UNIT_METER ODX_UNIT_CAST_(uint16_t, 20U)          /**< Meter (`m`). */
#define ODX_UNIT_SQUARE_METER ODX_UNIT_CAST_(uint16_t, 21U)   /**< Square meter (`m2`). */
#define ODX_UNIT_CUBIC_METER ODX_UNIT_CAST_(uint16_t, 22U)    /**< Cubic meter (`m3`). */
#define ODX_UNIT_LITER ODX_UNIT_CAST_(uint16_t, 23U)          /**< Liter (`L`). */
#define ODX_UNIT_METER_PER_SEC ODX_UNIT_CAST_(uint16_t, 24U)  /**< Meter per second (`m/s`). */
#define ODX_UNIT_METER_PER_SEC2 ODX_UNIT_CAST_(uint16_t, 25U) /**< Meter per second squared (`m/s2`). */
#define ODX_UNIT_RADIAN ODX_UNIT_CAST_(uint16_t, 26U)         /**< Radian (`rad`). */
#define ODX_UNIT_DEGREE_ANGLE ODX_UNIT_CAST_(uint16_t, 27U)   /**< Angular degree (`deg`). */
#define ODX_UNIT_RAD_PER_SEC ODX_UNIT_CAST_(uint16_t, 28U)    /**< Radian per second (`rad/s`). */
#define ODX_UNIT_RAD_PER_SEC2 ODX_UNIT_CAST_(uint16_t, 29U)   /**< Radian per second squared (`rad/s2`). */

#define ODX_UNIT_GRAM ODX_UNIT_CAST_(uint16_t, 40U)                /**< Gram (`g`). */
#define ODX_UNIT_KILOGRAM ODX_UNIT_CAST_(uint16_t, 41U)            /**< Kilogram (`kg`). */
#define ODX_UNIT_NEWTON ODX_UNIT_CAST_(uint16_t, 42U)              /**< Newton (`N`). */
#define ODX_UNIT_NEWTON_METER ODX_UNIT_CAST_(uint16_t, 43U)        /**< Newton-meter (`N*m`). */
#define ODX_UNIT_PASCAL ODX_UNIT_CAST_(uint16_t, 44U)              /**< Pascal (`Pa`). */
#define ODX_UNIT_BAR ODX_UNIT_CAST_(uint16_t, 45U)                 /**< Bar (`bar`). */
#define ODX_UNIT_CUBIC_METER_PER_SEC ODX_UNIT_CAST_(uint16_t, 46U) /**< Volumetric flow (`m3/s`). */
#define ODX_UNIT_LITER_PER_MIN ODX_UNIT_CAST_(uint16_t, 47U)       /**< Volumetric flow (`L/min`). */
#define ODX_UNIT_KILOGRAM_PER_SEC ODX_UNIT_CAST_(uint16_t, 48U)    /**< Mass flow (`kg/s`). */

#define ODX_UNIT_VOLT ODX_UNIT_CAST_(uint16_t, 60U)        /**< Volt (`V`). */
#define ODX_UNIT_AMPERE ODX_UNIT_CAST_(uint16_t, 61U)      /**< Ampere (`A`). */
#define ODX_UNIT_WATT ODX_UNIT_CAST_(uint16_t, 62U)        /**< Watt (`W`). */
#define ODX_UNIT_VOLT_AMPERE ODX_UNIT_CAST_(uint16_t, 63U) /**< Volt-ampere (`VA`). */
#define ODX_UNIT_VAR ODX_UNIT_CAST_(uint16_t, 64U)         /**< Reactive power (`var`). */
#define ODX_UNIT_JOULE ODX_UNIT_CAST_(uint16_t, 65U)       /**< Joule (`J`). */
#define ODX_UNIT_WATT_HOUR ODX_UNIT_CAST_(uint16_t, 66U)   /**< Watt-hour (`Wh`). */
#define ODX_UNIT_COULOMB ODX_UNIT_CAST_(uint16_t, 67U)     /**< Coulomb (`C`). */
#define ODX_UNIT_AMPERE_HOUR ODX_UNIT_CAST_(uint16_t, 68U) /**< Ampere-hour (`Ah`). */
#define ODX_UNIT_OHM ODX_UNIT_CAST_(uint16_t, 69U)         /**< Ohm (`Ohm`). */
#define ODX_UNIT_SIEMENS ODX_UNIT_CAST_(uint16_t, 70U)     /**< Siemens (`S`). */
#define ODX_UNIT_FARAD ODX_UNIT_CAST_(uint16_t, 71U)       /**< Farad (`F`). */
#define ODX_UNIT_HENRY ODX_UNIT_CAST_(uint16_t, 72U)       /**< Henry (`H`). */
#define ODX_UNIT_WEBER ODX_UNIT_CAST_(uint16_t, 73U)       /**< Weber (`Wb`). */
#define ODX_UNIT_TESLA ODX_UNIT_CAST_(uint16_t, 74U)       /**< Tesla (`T`). */

#define ODX_UNIT_KELVIN ODX_UNIT_CAST_(uint16_t, 80U)  /**< Kelvin (`K`). */
#define ODX_UNIT_CELSIUS ODX_UNIT_CAST_(uint16_t, 81U) /**< Degree Celsius (`degC`). */
#define ODX_UNIT_LUX ODX_UNIT_CAST_(uint16_t, 82U)     /**< Lux (`lx`). */
#define ODX_UNIT_LUMEN ODX_UNIT_CAST_(uint16_t, 83U)   /**< Lumen (`lm`). */
#define ODX_UNIT_CANDELA ODX_UNIT_CAST_(uint16_t, 84U) /**< Candela (`cd`). */
#define ODX_UNIT_MOLE ODX_UNIT_CAST_(uint16_t, 85U)    /**< Mole (`mol`). */
#define ODX_UNIT_PH ODX_UNIT_CAST_(uint16_t, 86U)      /**< pH acidity index (`pH`). */

#define ODX_UNIT_BIT ODX_UNIT_CAST_(uint16_t, 90U)          /**< Bit (`bit`). */
#define ODX_UNIT_BYTE ODX_UNIT_CAST_(uint16_t, 91U)         /**< Byte (`B`). */
#define ODX_UNIT_BIT_PER_SEC ODX_UNIT_CAST_(uint16_t, 92U)  /**< Bits per second (`bit/s`). */
#define ODX_UNIT_BYTE_PER_SEC ODX_UNIT_CAST_(uint16_t, 93U) /**< Bytes per second (`B/s`). */

/** @brief Inclusive start of custom user-defined unit codes (`0x8000..0xFFFF`). */
#define ODX_UNIT_USER_MIN ODX_UNIT_CAST_(uint16_t, 0x8000U)

/** @brief Return ASCII unit symbol for `unit_code`, or `""` if none/custom/unknown. */
const char *odx_unit_symbol(uint16_t unit_code);
/** @brief Return ASCII SI prefix symbol for decimal exponent `si_prefix`, or `""` if none/unknown.
 */
const char *odx_si_prefix_symbol(int8_t si_prefix);

#ifdef __cplusplus
}
#endif

#endif /* ODX_UNITS_H */
