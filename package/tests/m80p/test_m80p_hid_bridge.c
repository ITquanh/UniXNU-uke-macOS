// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../../../tools/m80p/UkeM80pProtocol.h"

static const uint8_t kCapturedM80pDesc[] = {
    0x05,0x01,0x09,0x02,0xa1,0x01,0x09,0x01,0xa1,0x00,0x85,0x01,0x05,0x09,0x19,0x01,0x29,0x08,0x15,0x00,0x25,0x01,0x95,0x08,0x75,0x01,0x81,0x02,0x05,0x01,
    0x09,0x30,0x09,0x31,0x15,0x80,0x25,0x7f,0x75,0x08,0x95,0x02,0x81,0x06,0x09,0x38,0x15,0x80,0x25,0x7f,0x75,0x08,0x95,0x01,0x81,0x06,0xc0,0xc0,0x05,0x01,
    0x09,0x06,0xa1,0x01,0x85,0x02,0x05,0x07,0x19,0x4b,0x29,0x6e,0x15,0x4b,0x25,0x6e,0x75,0x08,0x95,0x01,0x81,0x00,0xc0,0x09,0x57,0xa1,0x01,0x85,0x05,0x15,
    0x00,0x26,0x00,0x40,0x75,0x10,0x95,0x04,0x09,0x57,0x81,0x06,0x15,0x00,0x25,0xff,0x75,0x08,0x95,0x06,0x09,0x57,0x81,0x06,0xc0
};

int main(void) {
    assert(sizeof(kCapturedM80pDesc) == 115);
    assert(kCapturedM80pDesc[10] == 0x85 && kCapturedM80pDesc[11] == 0x01);
    assert(kCapturedM80pDesc[64] == 0x85 && kCapturedM80pDesc[65] == 0x02);
    assert(kCapturedM80pDesc[69] == 0x4B && kCapturedM80pDesc[71] == 0x6E);
    assert(kCapturedM80pDesc[87] == 0x85 && kCapturedM80pDesc[88] == 0x05);

    uint16_t raw = 999; uint32_t kprop = 0;
    uint8_t r5_hover[15] = { 5, 0x00, 0x00 };
    assert(uke_m80p_parse_pressure_report(r5_hover, sizeof(r5_hover), &raw, &kprop) == 1);
    assert(raw == 0 && kprop == UKE_M80P_HOVER_TAG);

    uint8_t r5_draw[15] = { 5, (uint8_t)(6526 & 0xFF), (uint8_t)(6526 >> 8) };
    assert(uke_m80p_parse_pressure_report(r5_draw, sizeof(r5_draw), &raw, &kprop) == 1);
    assert(raw == 6526 && kprop == 6526U);

    uint8_t r5_oob[15] = { 5, 0x00, 0x20 };
    assert(uke_m80p_parse_pressure_report(r5_oob, sizeof(r5_oob), &raw, &kprop) == 0);

    struct uke_m80p_btn_state st;
    uke_m80p_btn_init(&st);
    int bchg = 0;
    uint8_t key_lower[2]  = { 2, UKE_M80P_KEY_LOWER };
    uint8_t key_middle[2] = { 2, UKE_M80P_KEY_MIDDLE };
    uint8_t key_focus[2]  = { 2, UKE_M80P_KEY_FOCUS };
    uint8_t key_up[2]     = { 2, 0x00 };

    assert(uke_m80p_handle_key_report(&st, key_lower, 2, 1000, &bchg) == UKE_M80P_ACT_NONE && !bchg);
    assert(uke_m80p_handle_key_report(&st, key_up, 2, 1120, &bchg) == UKE_M80P_ACT_RIGHT_CLICK && !bchg);

    assert(uke_m80p_handle_key_report(&st, key_lower, 2, 2000, &bchg) == UKE_M80P_ACT_NONE);
    assert(uke_m80p_btn_tick(&st, 2230) == 1 && st.barrel_mode == UKE_M80P_BARREL_ERASER);
    assert(uke_m80p_handle_key_report(&st, key_up, 2, 2600, &bchg) == UKE_M80P_ACT_NONE && bchg == 1);
    assert(st.barrel_mode == UKE_M80P_BARREL_NONE);

    assert(uke_m80p_handle_key_report(&st, key_middle, 2, 3000, &bchg) == UKE_M80P_ACT_UNDO_CMD_Z);
    assert(uke_m80p_handle_key_report(&st, key_up, 2, 3100, &bchg) == UKE_M80P_ACT_NONE);

    assert(uke_m80p_handle_key_report(&st, key_focus, 2, 4000, &bchg) == UKE_M80P_ACT_NONE);
    assert(uke_m80p_handle_key_report(&st, key_up, 2, 4150, &bchg) == UKE_M80P_ACT_SCREENSHOT_AREA);

    uint8_t r1_move[5] = { 1, 0x00, 0x03, 0xFF, 0x00 };
    assert(uke_m80p_handle_key_report(&st, key_focus, 2, 5000, &bchg) == UKE_M80P_ACT_NONE);
    uke_m80p_note_air_mouse_motion(&st, r1_move, sizeof(r1_move));
    assert(uke_m80p_handle_key_report(&st, key_up, 2, 5120, &bchg) == UKE_M80P_ACT_NONE);

    printf("PASS: test_m80p_hid_bridge\n");
    return 0;
}
