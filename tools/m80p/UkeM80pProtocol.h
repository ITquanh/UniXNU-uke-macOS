// SPDX-License-Identifier: Apache-2.0
// Pure C11 parser & 3-button state machine for Xiaomi Focus Pen (M80p, VID 0x0022 / PID 0x4D80).
// Verified against real uke device capture (2026-12-29, 115-byte HID descriptor + 17,237 events).
#ifndef UKE_M80P_PROTOCOL_H
#define UKE_M80P_PROTOCOL_H

#include <stdint.h>
#include <stddef.h>

#define UKE_M80P_VID                0x0022U
#define UKE_M80P_PID                0x4D80U

#define UKE_M80P_REPORT_MOUSE       1U  // Relative air-mouse (Focus key held + motion)
#define UKE_M80P_REPORT_KEYS        2U  // Keyboard Usage Page 0x07 (keycodes 0x4B..0x6E)
#define UKE_M80P_REPORT_PRESSURE    5U  // 14-byte payload: bytes[1..2] = uint16 pressure (0..8191)

#define UKE_M80P_PRESSURE_MAX       8191U
#define UKE_M80P_HOVER_TAG          0x2000U

// Verified HID Keyboard Usage IDs (bottom -> middle -> top Focus button)
#define UKE_M80P_KEY_LOWER          0x4EU // KEY_PAGEDOWN
#define UKE_M80P_KEY_MIDDLE         0x4BU // KEY_PAGEUP
#define UKE_M80P_KEY_FOCUS          0x6EU // KEY_F19

#define UKE_M80P_BARREL_NONE        0U
#define UKE_M80P_BARREL_RIGHT_CLICK 1U
#define UKE_M80P_BARREL_ERASER      2U

enum uke_m80p_action {
    UKE_M80P_ACT_NONE            = 0,
    UKE_M80P_ACT_RIGHT_CLICK     = 1, // Lower (0x4E) short tap
    UKE_M80P_ACT_UNDO_CMD_Z      = 2, // Middle (0x4B) press
    UKE_M80P_ACT_SCREENSHOT_AREA = 3, // Focus (0x6E) short tap without air-mouse motion
};

#define UKE_M80P_LONG_PRESS_MS      220ULL
#define UKE_M80P_FOCUS_SHORT_MS     260ULL

struct uke_m80p_btn_state {
    uint8_t lower_down;
    uint8_t middle_down;
    uint8_t focus_down;
    uint8_t focus_moved;
    uint64_t lower_down_ms;
    uint64_t focus_down_ms;
    uint32_t barrel_mode;
};

#ifdef __cplusplus
extern "C" {
#endif

static inline void uke_m80p_btn_init(struct uke_m80p_btn_state *st) {
    if (!st) return;
    st->lower_down = 0;
    st->middle_down = 0;
    st->focus_down = 0;
    st->focus_moved = 0;
    st->lower_down_ms = 0;
    st->focus_down_ms = 0;
    st->barrel_mode = UKE_M80P_BARREL_NONE;
}

static inline int uke_m80p_parse_pressure_report(const uint8_t *report, size_t len,
                                                 uint16_t *raw_pressure_out,
                                                 uint32_t *kernel_prop_out) {
    if (!report || len < 3U || report[0] != UKE_M80P_REPORT_PRESSURE) return 0;
    uint16_t p = (uint16_t)((uint16_t)report[1] | ((uint16_t)report[2] << 8));
    if (p > UKE_M80P_PRESSURE_MAX) return 0;
    if (raw_pressure_out) *raw_pressure_out = p;
    if (kernel_prop_out) *kernel_prop_out = (p == 0U) ? UKE_M80P_HOVER_TAG : (uint32_t)p;
    return 1;
}

static inline void uke_m80p_note_air_mouse_motion(struct uke_m80p_btn_state *st,
                                                  const uint8_t *report, size_t len) {
    if (!st || !report || len < 4U || report[0] != UKE_M80P_REPORT_MOUSE) return;
    if (st->focus_down && (report[2] != 0 || report[3] != 0)) {
        st->focus_moved = 1;
    }
}

static inline int uke_m80p_btn_tick(struct uke_m80p_btn_state *st, uint64_t now_ms) {
    if (!st) return 0;
    if (st->lower_down && st->barrel_mode != UKE_M80P_BARREL_ERASER &&
        now_ms >= st->lower_down_ms && (now_ms - st->lower_down_ms) >= UKE_M80P_LONG_PRESS_MS) {
        st->barrel_mode = UKE_M80P_BARREL_ERASER;
        return 1;
    }
    return 0;
}

static inline enum uke_m80p_action uke_m80p_handle_key_report(struct uke_m80p_btn_state *st,
                                                              const uint8_t *report, size_t len,
                                                              uint64_t now_ms,
                                                              int *barrel_changed_out) {
    if (barrel_changed_out) *barrel_changed_out = 0;
    if (!st || !report || len < 2U || report[0] != UKE_M80P_REPORT_KEYS) return UKE_M80P_ACT_NONE;

    const uint8_t code = report[1];
    const uint32_t prev_barrel = st->barrel_mode;
    enum uke_m80p_action act = UKE_M80P_ACT_NONE;

    if (code == UKE_M80P_KEY_LOWER) {
        if (!st->lower_down) {
            st->lower_down = 1;
            st->lower_down_ms = now_ms;
        }
    } else if (code == UKE_M80P_KEY_MIDDLE) {
        if (!st->middle_down) {
            st->middle_down = 1;
            act = UKE_M80P_ACT_UNDO_CMD_Z;
        }
    } else if (code == UKE_M80P_KEY_FOCUS) {
        if (!st->focus_down) {
            st->focus_down = 1;
            st->focus_moved = 0;
            st->focus_down_ms = now_ms;
        }
    } else if (code == 0U) {
        if (st->lower_down) {
            st->lower_down = 0;
            if (st->barrel_mode == UKE_M80P_BARREL_ERASER) {
                st->barrel_mode = UKE_M80P_BARREL_NONE;
            } else if (now_ms >= st->lower_down_ms && (now_ms - st->lower_down_ms) < UKE_M80P_LONG_PRESS_MS) {
                act = UKE_M80P_ACT_RIGHT_CLICK;
            }
        }
        if (st->middle_down) st->middle_down = 0;
        if (st->focus_down) {
            st->focus_down = 0;
            if (!st->focus_moved && now_ms >= st->focus_down_ms &&
                (now_ms - st->focus_down_ms) < UKE_M80P_FOCUS_SHORT_MS) {
                act = UKE_M80P_ACT_SCREENSHOT_AREA;
            }
            st->focus_moved = 0;
        }
    }

    if (barrel_changed_out && st->barrel_mode != prev_barrel) *barrel_changed_out = 1;
    return act;
}

#ifdef __cplusplus
}
#endif
#endif // UKE_M80P_PROTOCOL_H
