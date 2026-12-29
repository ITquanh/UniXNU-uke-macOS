// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "NvtProtocol.h"

struct mock_nvt {
    uint32_t page;
    uint8_t mem[0x3000];
    int fail_select_ack;
    unsigned cmd04_on_count;
    unsigned cmd04_off_count;
    unsigned select_7b_count;
};

static const struct nvt_map kMockMap = {
    .name = "NT36532E-mock",
    .event_buf = 0x21C00,
};

static int mock_xfer(void *ctx, const uint8_t *tx, uint8_t *rx, size_t len) {
    struct mock_nvt *m = (struct mock_nvt *)ctx;
    if (!tx || len < 2) return NVT_ERR_PARAM;
    if (tx[0] == 0xFF && len == 3) {
        m->page = ((uint32_t)tx[1] << 15) | ((uint32_t)tx[2] << 7);
        return 0;
    }
    uint32_t addr = m->page | (tx[0] & 0x7FU);
    if (tx[0] & 0x80U) {
        size_t payload = len - 1;
        if (addr == kMockMap.event_buf + NVT_EVENT_HOST_CMD) {
            if (payload == 5 && tx[1] == 0xBF && tx[2] == 0x04) {
                if (tx[4] == 1) ++m->cmd04_on_count;
                else if (tx[4] == 0) ++m->cmd04_off_count;
                m->mem[NVT_EVENT_HOST_CMD] = 0x00;
            } else if (payload == 2 && tx[1] == 0x7B && tx[2] == 0x01) {
                ++m->select_7b_count;
                m->mem[NVT_EVENT_HOST_CMD] = m->fail_select_ack ? 0x7B : 0x00;
            }
        }
        return 0;
    } else {
        assert(rx != NULL && len >= 3);
        size_t n = len - 2;
        uint32_t off = addr - kMockMap.event_buf;
        assert(off + n <= sizeof(m->mem));
        rx[0] = 0; rx[1] = 0;
        memcpy(rx + 2, m->mem + off, n);
        return 0;
    }
}

static void mock_delay(void *ctx, unsigned ms) { (void)ctx; (void)ms; }

int main(void) {
    struct mock_nvt m;
    memset(&m, 0, sizeof(m));
    uint8_t scratch[NVT_TRANSFER_LEN + 8];
    uint8_t rxbuf[NVT_READ_MAX + 2];
    struct nvt_bus bus = { &m, mock_xfer, mock_delay };
    struct nvt_chip chip;
    memset(&chip, 0, sizeof(chip));
    chip.bus = &bus;
    chip.scratch = scratch;
    chip.rxbuf = rxbuf;
    chip.map = &kMockMap;
    chip.pen_scan = -1;

    assert(nvt_sync_pen_scan(&chip, 1) == 0);
    assert(chip.pen_scan == 1 && chip.pen_stage == 3 && chip.pen_rc == 0);
    assert(m.cmd04_off_count == 1 && m.cmd04_on_count == 1 && m.select_7b_count == 1);

    assert(nvt_sync_pen_scan(&chip, 1) == 0);
    assert(m.select_7b_count == 1);

    assert(nvt_sync_pen_scan(&chip, 0) == 0);
    assert(chip.pen_scan == 0 && m.cmd04_off_count == 2);

    m.fail_select_ack = 1;
    assert(nvt_sync_pen_scan(&chip, 1) == NVT_ERR_TIMEOUT);
    assert(chip.pen_scan == 0 && chip.pen_stage == 2 && m.cmd04_off_count == 3);

    assert(NVT_THP_PEEK_LEN == 64);
    uint8_t *hdr = m.mem + (NVT_THP_HEADER_LEN - 1);
    memset(hdr, 0, 64);
    hdr[2] = 0x34; hdr[3] = 0x12;
    hdr[4] = 0xAA; hdr[5] = 0x55; hdr[12] = 0x55; hdr[13] = 0xAA;
    hdr[8] = 0x11; hdr[9] = 0x22; hdr[10] = 0x33; hdr[11] = 0x44;
    hdr[16] = 0xEE; hdr[17] = 0xDD; hdr[18] = 0xCC; hdr[19] = 0xBB;
    hdr[NVT_THP_PEEK_DTYPE_OFF] = NVT_THP_DTYPE_PEN;

    uint8_t pk[NVT_THP_PEEK_LEN];
    assert(nvt_peek_frame_header(&chip, pk) == 0);
    assert(nvt_peek_valid(pk) == 1);
    assert(nvt_peek_counter(pk) == 0x1234U);
    assert(pk[NVT_THP_PEEK_DTYPE_OFF] == NVT_THP_DTYPE_PEN);

    uint8_t frame[NVT_THP_FRAME_LEN];
    memset(frame, 0xCC, sizeof(frame));
    assert(nvt_read_frame_partial(&chip, frame, 257 + 0x40 + 36 + 1920) == 0);
    assert(frame[0] == 0 && nvt_frame_header_valid(frame) == 1);
    assert(frame[NVT_THP_HEADER_LEN + NVT_THP_PEEK_DTYPE_OFF] == NVT_THP_DTYPE_PEN);

    printf("PASS: test_m80p_protocol\n");
    return 0;
}
