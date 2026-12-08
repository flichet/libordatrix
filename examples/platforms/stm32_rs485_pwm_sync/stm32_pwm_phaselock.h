/* SPDX-License-Identifier: Apache-2.0 */
#ifndef ODX_STM32_PWM_PHASELOCK_H
#define ODX_STM32_PWM_PHASELOCK_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "ordatrix/odx_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t nominal_period_ticks;
    uint32_t line_delay_ticks;
    uint32_t active_arr_ticks;
    int32_t max_trim_ticks;
    int32_t kp_num;
    int32_t ki_num;
    int32_t gain_den;
    int64_t integral_acc;
    int32_t last_phase_err_ticks;
    int32_t current_trim_ticks;
    uint16_t lock_streak;
    bool locked;
    bool delay_calibrated;
} odx_pwm_phaselock_t;

static inline odx_status_t odx_pwm_phaselock_init(odx_pwm_phaselock_t *pl, uint32_t nominal_period_ticks,
                                                  int32_t max_trim_ticks, int32_t kp_num, int32_t ki_num,
                                                  int32_t gain_den) {
    if ((pl == NULL) || (nominal_period_ticks < 8U) || (nominal_period_ticks > 0x3FFFFFFFU) || (max_trim_ticks <= 0) ||
        (ODX_CAST_(uint32_t, max_trim_ticks) >= nominal_period_ticks) || (kp_num < 0) || (ki_num < 0) ||
        (kp_num > 0xFFFF) || (ki_num > 0xFFFF) || (gain_den <= 0) || (gain_den > 0x00FFFFFF)) {
        return ODX_ERR_INVALID_ARG;
    }
    memset(pl, 0, sizeof(*pl));
    pl->nominal_period_ticks = nominal_period_ticks;
    pl->active_arr_ticks = nominal_period_ticks;
    pl->max_trim_ticks = max_trim_ticks;
    pl->kp_num = kp_num;
    pl->ki_num = ki_num;
    pl->gain_den = gain_den;
    return ODX_OK;
}

static inline odx_status_t odx_pwm_phaselock_calibrate_delay(odx_pwm_phaselock_t *pl, int64_t t1, int64_t t2,
                                                             int64_t t3, int64_t t4) {
    if ((pl == NULL) || (t4 < t1) || (t3 < t2)) { return ODX_ERR_INVALID_ARG; }
    uint64_t d_outer = ODX_CAST_(uint64_t, t4) - ODX_CAST_(uint64_t, t1);
    uint64_t d_inner = ODX_CAST_(uint64_t, t3) - ODX_CAST_(uint64_t, t2);
    uint64_t half_rtt = (d_outer > d_inner) ? ((d_outer - d_inner) / 2ULL) : 0ULL;
    pl->line_delay_ticks = (half_rtt > ODX_CAST_(uint64_t, UINT32_MAX)) ? UINT32_MAX : ODX_CAST_(uint32_t, half_rtt);
    pl->delay_calibrated = true;
    return ODX_OK;
}

static inline int32_t odx_pwm_phaselock_wrap_err(int64_t raw_err, uint32_t period_ticks) {
    int64_t p = ODX_CAST_(int64_t, period_ticks);
    int64_t mod = raw_err % p;
    if (mod > (p / 2)) {
        mod -= p;
    } else if (mod < -(p / 2)) {
        mod += p;
    }
    return ODX_CAST_(int32_t, mod);
}

static inline odx_status_t odx_pwm_phaselock_update(odx_pwm_phaselock_t *pl, uint32_t captured_ccr1_ticks) {
    if ((pl == NULL) || (pl->nominal_period_ticks < 8U) || (pl->gain_den <= 0)) { return ODX_ERR_INVALID_ARG; }
    uint32_t period = pl->nominal_period_ticks;
    uint32_t expected_arrival_phase = pl->line_delay_ticks % period;
    int32_t err = odx_pwm_phaselock_wrap_err(
        ODX_CAST_(int64_t, captured_ccr1_ticks % period) - ODX_CAST_(int64_t, expected_arrival_phase), period);
    pl->last_phase_err_ticks = err;

    int64_t i_max = ODX_CAST_(int64_t, pl->max_trim_ticks) * ODX_CAST_(int64_t, pl->gain_den);
    int32_t cap_zone = ODX_CAST_(int32_t, period / 16U);
    if (cap_zone < 8) { cap_zone = 8; }
    int64_t next_i = pl->integral_acc;
    if ((err >= -cap_zone) && (err <= cap_zone)) {
        next_i += ODX_CAST_(int64_t, err);
        if (next_i > i_max) {
            next_i = i_max;
        } else if (next_i < -i_max) {
            next_i = -i_max;
        }
    }
    int64_t ctrl =
        (ODX_CAST_(int64_t, pl->kp_num) * ODX_CAST_(int64_t, err)) + (ODX_CAST_(int64_t, pl->ki_num) * next_i);
    int64_t trim =
        (ctrl >= 0) ? ((ctrl + (pl->gain_den / 2)) / pl->gain_den) : ((ctrl - (pl->gain_den / 2)) / pl->gain_den);
    bool saturated = false;
    if (trim > ODX_CAST_(int64_t, pl->max_trim_ticks)) {
        trim = ODX_CAST_(int64_t, pl->max_trim_ticks);
        saturated = (err > 0);
    } else if (trim < -ODX_CAST_(int64_t, pl->max_trim_ticks)) {
        trim = -ODX_CAST_(int64_t, pl->max_trim_ticks);
        saturated = (err < 0);
    }
    if (!saturated) { pl->integral_acc = next_i; }
    pl->current_trim_ticks = ODX_CAST_(int32_t, trim);
    pl->active_arr_ticks = ODX_CAST_(uint32_t, ODX_CAST_(int64_t, period) + trim);

    if ((err >= -1) && (err <= 1)) {
        if (pl->lock_streak < 0xFFFFU) { pl->lock_streak++; }
        if (pl->lock_streak >= 2U) { pl->locked = true; }
    } else {
        pl->lock_streak = 0U;
        pl->locked = false;
    }
    return ODX_OK;
}

#ifdef __cplusplus
}
#endif

#endif /* ODX_STM32_PWM_PHASELOCK_H */
