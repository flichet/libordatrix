/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/odx_units.h"

#include <stddef.h>

const char *odx_unit_symbol(uint16_t unit_code) {
    typedef struct {
        uint16_t code;
        char sym[8];
    } odx_unit_entry_t;
    static const odx_unit_entry_t k_units[] = {
        {ODX_UNIT_ONE, "1"},
        {ODX_UNIT_PERCENT, "%"},
        {ODX_UNIT_PPM, "ppm"},
        {ODX_UNIT_DECIBEL, "dB"},
        {ODX_UNIT_SECOND, "s"},
        {ODX_UNIT_HERTZ, "Hz"},
        {ODX_UNIT_RPM, "rpm"},
        {ODX_UNIT_METER, "m"},
        {ODX_UNIT_SQUARE_METER, "m2"},
        {ODX_UNIT_CUBIC_METER, "m3"},
        {ODX_UNIT_LITER, "L"},
        {ODX_UNIT_METER_PER_SEC, "m/s"},
        {ODX_UNIT_METER_PER_SEC2, "m/s2"},
        {ODX_UNIT_RADIAN, "rad"},
        {ODX_UNIT_DEGREE_ANGLE, "deg"},
        {ODX_UNIT_RAD_PER_SEC, "rad/s"},
        {ODX_UNIT_RAD_PER_SEC2, "rad/s2"},
        {ODX_UNIT_GRAM, "g"},
        {ODX_UNIT_KILOGRAM, "kg"},
        {ODX_UNIT_NEWTON, "N"},
        {ODX_UNIT_NEWTON_METER, "N*m"},
        {ODX_UNIT_PASCAL, "Pa"},
        {ODX_UNIT_BAR, "bar"},
        {ODX_UNIT_CUBIC_METER_PER_SEC, "m3/s"},
        {ODX_UNIT_LITER_PER_MIN, "L/min"},
        {ODX_UNIT_KILOGRAM_PER_SEC, "kg/s"},
        {ODX_UNIT_VOLT, "V"},
        {ODX_UNIT_AMPERE, "A"},
        {ODX_UNIT_WATT, "W"},
        {ODX_UNIT_VOLT_AMPERE, "VA"},
        {ODX_UNIT_VAR, "var"},
        {ODX_UNIT_JOULE, "J"},
        {ODX_UNIT_WATT_HOUR, "Wh"},
        {ODX_UNIT_COULOMB, "C"},
        {ODX_UNIT_AMPERE_HOUR, "Ah"},
        {ODX_UNIT_OHM, "Ohm"},
        {ODX_UNIT_SIEMENS, "S"},
        {ODX_UNIT_FARAD, "F"},
        {ODX_UNIT_HENRY, "H"},
        {ODX_UNIT_WEBER, "Wb"},
        {ODX_UNIT_TESLA, "T"},
        {ODX_UNIT_KELVIN, "K"},
        {ODX_UNIT_CELSIUS, "degC"},
        {ODX_UNIT_LUX, "lx"},
        {ODX_UNIT_LUMEN, "lm"},
        {ODX_UNIT_CANDELA, "cd"},
        {ODX_UNIT_MOLE, "mol"},
        {ODX_UNIT_PH, "pH"},
        {ODX_UNIT_BIT, "bit"},
        {ODX_UNIT_BYTE, "B"},
        {ODX_UNIT_BIT_PER_SEC, "bit/s"},
        {ODX_UNIT_BYTE_PER_SEC, "B/s"},
    };
    for (size_t i = 0U; i < (sizeof(k_units) / sizeof(k_units[0])); ++i) {
        if (k_units[i].code == unit_code) { return k_units[i].sym; }
    }
    return "";
}

const char *odx_si_prefix_symbol(int8_t si_prefix) {
    typedef struct {
        int8_t prefix;
        char sym[4];
    } odx_si_entry_t;
    static const odx_si_entry_t k_si[] = {
        {ODX_SI_YOCTO, "y"}, {ODX_SI_ZEPTO, "z"}, {ODX_SI_ATTO, "a"},  {ODX_SI_FEMTO, "f"}, {ODX_SI_PICO, "p"},
        {ODX_SI_NANO, "n"},  {ODX_SI_MICRO, "u"}, {ODX_SI_MILLI, "m"}, {ODX_SI_CENTI, "c"}, {ODX_SI_DECI, "d"},
        {ODX_SI_DECA, "da"}, {ODX_SI_HECTO, "h"}, {ODX_SI_KILO, "k"},  {ODX_SI_MEGA, "M"},  {ODX_SI_GIGA, "G"},
        {ODX_SI_TERA, "T"},  {ODX_SI_PETA, "P"},  {ODX_SI_EXA, "E"},   {ODX_SI_ZETTA, "Z"}, {ODX_SI_YOTTA, "Y"},
    };
    for (size_t i = 0U; i < (sizeof(k_si) / sizeof(k_si[0])); ++i) {
        if (k_si[i].prefix == si_prefix) { return k_si[i].sym; }
    }
    return "";
}
