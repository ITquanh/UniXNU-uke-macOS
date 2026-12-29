// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "UkeM80pHover.h"

static void put_i16(uint8_t *buf, int idx, int16_t val) {
    buf[idx * 2]     = (uint8_t)((uint16_t)val & 0xFFU);
    buf[idx * 2 + 1] = (uint8_t)(((uint16_t)val >> 8) & 0xFFU);
}

static void inject_pen_peak(uint8_t *frame, int short_node, int long_node, int peak_val, int bg) {
    memset(frame, 0, UKE_M80P_SHORT_FRAME_LEN);
    frame[257 + UKE_M80P_FRAME_DTYPE_OFF] = UKE_M80P_FRAME_DTYPE_PEN;
    uint8_t *sp = frame + UKE_M80P_PLANES_OFFSET;
    uint8_t *lp = frame + UKE_M80P_PLANES_OFFSET + UKE_M80P_PLANE_BYTES;
    for (int i = 0; i < 480; ++i) { put_i16(sp, i, (int16_t)bg); put_i16(lp, i, (int16_t)bg); }

    for (int l = 4; l <= 5; ++l) {
        if (short_node > 0) put_i16(sp, l * 40 + short_node - 1, (int16_t)(bg + peak_val / 2));
        put_i16(sp, l * 40 + short_node, (int16_t)(bg + peak_val));
        if (short_node + 1 < 40) put_i16(sp, l * 40 + short_node + 1, (int16_t)(bg + peak_val / 2));
    }
    for (int l = 3; l <= 4; ++l) {
        if (long_node > 0) put_i16(lp, l + (long_node - 1) * 8, (int16_t)(bg + peak_val / 2));
        put_i16(lp, l + long_node * 8, (int16_t)(bg + peak_val));
        if (long_node + 1 < 60) put_i16(lp, l + (long_node + 1) * 8, (int16_t)(bg + peak_val / 2));
    }
}

int main(void) {
    struct uke_m80p_state st;
    struct uke_m80p_sample s;
    uint8_t frame[UKE_M80P_SHORT_FRAME_LEN];
    uke_m80p_reset(&st);

    inject_pen_peak(frame, 20, 30, 800, 100);
    assert(uke_m80p_decode_frame(&st, frame, sizeof(frame), &s) == 1);
    assert(s.in_range == 1 && s.signal >= 700);
    int exp_x = uke_m80p_node_center(30, 60, UKE_M80P_LONG_AXIS_MAX);
    int exp_y = uke_m80p_node_center(20, 40, UKE_M80P_SHORT_AXIS_MAX);
    assert(abs(s.x - exp_x) <= 5 && abs(s.y - exp_y) <= 5);

    uint8_t *sp = frame + UKE_M80P_PLANES_OFFSET;
    uint8_t *lp = frame + UKE_M80P_PLANES_OFFSET + UKE_M80P_PLANE_BYTES;
    put_i16(sp, 4 * 40 + 2, 3000); put_i16(sp, 5 * 40 + 2, 3000);
    put_i16(lp, 3 + 2 * 8, 3000);  put_i16(lp, 4 + 2 * 8, 3000);
    assert(uke_m80p_decode_frame(&st, frame, sizeof(frame), &s) == 1);
    assert(s.in_range == 1 && abs(s.x - exp_x) <= 20 && abs(s.y - exp_y) <= 20);

    uke_m80p_reset(&st);
    inject_pen_peak(frame, 0, 0, 700, 50);
    assert(uke_m80p_decode_frame(&st, frame, sizeof(frame), &s) == 1);
    assert(s.in_range == 1 && s.x >= 0 && s.x < 600 && s.y >= 0 && s.y < 600);

    uke_m80p_reset(&st);
    inject_pen_peak(frame, 39, 59, 700, 50);
    assert(uke_m80p_decode_frame(&st, frame, sizeof(frame), &s) == 1);
    assert(s.in_range == 1 && s.x > 31400 && s.x < UKE_M80P_LONG_AXIS_MAX);
    assert(s.y > 20700 && s.y < UKE_M80P_SHORT_AXIS_MAX);

    memset(frame, 0, sizeof(frame));
    for (unsigned i = 0; i < UKE_M80P_DROP_HOLD_MAX; ++i) {
        assert(uke_m80p_decode_frame(&st, frame, sizeof(frame), &s) == 1 && s.in_range == 1);
    }
    assert(uke_m80p_decode_frame(&st, frame, sizeof(frame), &s) == 1 && s.in_range == 0 && s.signal == 0);

    printf("PASS: test_m80p_hover\n");
    return 0;
}
