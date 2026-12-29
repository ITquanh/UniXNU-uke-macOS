// SPDX-License-Identifier: Apache-2.0
// Clean-room integer-only M80p active stylus tip-plane estimator for Xiaomi Pad 7 (uke).
// Calibrated to the uke CSOT o82 panel (3200x2136 -> 32000x21360 10x sub-pixel coordinates,
// verified on-device via NVTCapacitivePenM80p event12). Plain C, no FP, no heap allocation.
#ifndef UKE_M80P_HOVER_H
#define UKE_M80P_HOVER_H

#include <stdint.h>
#include <stddef.h>

#define UKE_M80P_LONG_NODES       60
#define UKE_M80P_SHORT_NODES      40
#define UKE_M80P_LONG_AXIS_MAX    32000
#define UKE_M80P_SHORT_AXIS_MAX   21360

#define UKE_M80P_FRAME_DTYPE_OFF  0x38U
#define UKE_M80P_FRAME_DTYPE_PEN  0x1DU
// Two 480-sample int16 capacitive planes (960 bytes each = 1920 bytes) follow the 0x40+36 THP pen header.
#define UKE_M80P_PLANES_OFFSET    (257U + 0x40U + 36U)
#define UKE_M80P_PLANE_BYTES      960U
#define UKE_M80P_SHORT_FRAME_LEN  (UKE_M80P_PLANES_OFFSET + 2U * UKE_M80P_PLANE_BYTES)

#define UKE_M80P_LOCAL_GATE       110
#define UKE_M80P_FULL_GATE        190
#define UKE_M80P_TIP_FALLBACK_SIG 520
#define UKE_M80P_ROI_HALF_SPAN    5
#define UKE_M80P_DROP_HOLD_MAX    3U

struct uke_m80p_state {
    int in_range;
    int hint_long_peak;
    int hint_short_peak;
    int smooth_x;       // 0..UKE_M80P_LONG_AXIS_MAX - 1 (60-node axis)
    int smooth_y;       // 0..UKE_M80P_SHORT_AXIS_MAX - 1 (40-node axis)
    int last_signal;
    unsigned miss_frames;
};

struct uke_m80p_sample {
    int in_range;
    int x;              // 0..UKE_M80P_LONG_AXIS_MAX - 1
    int y;              // 0..UKE_M80P_SHORT_AXIS_MAX - 1
    int signal;         // peak energy above floor (min of two axes)
};

#ifdef __cplusplus
extern "C" {
#endif

static inline void uke_m80p_reset(struct uke_m80p_state *st) {
    if (!st) return;
    st->in_range = 0;
    st->hint_long_peak = -1;
    st->hint_short_peak = -1;
    st->smooth_x = 0;
    st->smooth_y = 0;
    st->last_signal = 0;
    st->miss_frames = 0;
}

static inline int uke_m80p_read_i16(const uint8_t *buf, int idx) {
    return (int)(int16_t)((uint16_t)buf[idx * 2] | ((uint16_t)buf[idx * 2 + 1] << 8));
}

// Compute physical electrode center (in 10x pixel units) uniformly across the uke panel.
// Node k in [0..nodes-1] is centered at ((2*k + 1) * axis_max) / (2 * nodes).
static inline int uke_m80p_node_center(int node, int nodes, int axis_max) {
    return (int)(((int64_t)(2 * node + 1) * axis_max) / (2 * nodes));
}

static inline int uke_m80p_interp_peak(const int *prof, int nodes, int peak, int floor_val, int axis_max) {
    int center = uke_m80p_node_center(peak, nodes, axis_max);
    int pitch = axis_max / nodes;
    int h = prof[peak] - floor_val;
    if (h <= 0) return center;

    if (peak == 0 || peak + 1 == nodes) {
        int nb = prof[peak == 0 ? 1 : nodes - 2] - floor_val;
        int mag = nb < 0 ? -nb : nb;
        if (mag == 0) mag = 1;
        int shift = (int)((int64_t)(pitch / 2) * (h - mag) / (h + mag));
        if (shift > pitch / 2) shift = pitch / 2;
        if (shift < -(pitch / 2)) shift = -(pitch / 2);
        return peak == 0 ? (center - shift) : (center + shift);
    }

    int left = prof[peak - 1] - floor_val;
    int right = prof[peak + 1] - floor_val;
    int denom = 2 * h - left - right;
    if (denom <= 0) return center;
    // Parabolic sub-node offset in [-pitch/2, +pitch/2].
    int64_t delta = ((int64_t)(right - left) * pitch) / (2LL * denom);
    if (delta > pitch / 2) delta = pitch / 2;
    if (delta < -(pitch / 2)) delta = -(pitch / 2);
    int pos = center + (int)delta;
    if (pos < 0) pos = 0;
    if (pos >= axis_max) pos = axis_max - 1;
    return pos;
}

// Scan one 480-sample capacitive tip plane (lines = 480/nodes) within [min_n..max_n].
static inline int uke_m80p_scan_plane(const uint8_t *plane, int nodes, int stride,
                                      int axis_max, int gate, int min_n, int max_n,
                                      int *peak_out, int *sig_out) {
    int lines = 480 / nodes;
    int best = 0;
    int best_line = 0;
    int best_node = -1;

    if (min_n < 0) min_n = 0;
    if (max_n >= nodes) max_n = nodes - 1;

    for (int l = 0; l < lines; ++l) {
        int base = (stride == 1) ? (l * nodes) : l;
        for (int n = min_n; n <= max_n; ++n) {
            int v = uke_m80p_read_i16(plane, base + n * stride);
            if (v > best) {
                best = v;
                best_line = l;
                best_node = n;
            }
        }
    }
    if (best_node < 0 || best <= 0) {
        if (sig_out) *sig_out = 0;
        return -1;
    }

    // Build 1D node profile from best line + stronger neighbor line (reduces single-slot noise).
    int adj_line = best_line;
    if (lines > 1) {
        int up = (best_line > 0)
            ? uke_m80p_read_i16(plane, ((stride == 1) ? ((best_line - 1) * nodes) : (best_line - 1)) + best_node * stride)
            : -32768;
        int dn = (best_line + 1 < lines)
            ? uke_m80p_read_i16(plane, ((stride == 1) ? ((best_line + 1) * nodes) : (best_line + 1)) + best_node * stride)
            : -32768;
        adj_line = (up >= dn && best_line > 0) ? (best_line - 1) : (best_line + 1 < lines ? best_line + 1 : best_line);
    }

    int prof[UKE_M80P_LONG_NODES];
    int base0 = (stride == 1) ? (best_line * nodes) : best_line;
    int base1 = (stride == 1) ? (adj_line * nodes) : adj_line;
    int sum = 0;
    int bg_cnt = 0;
    for (int n = 0; n < nodes; ++n) {
        int v = uke_m80p_read_i16(plane, base0 + n * stride);
        if (adj_line != best_line) {
            v = (v + uke_m80p_read_i16(plane, base1 + n * stride)) / 2;
        }
        prof[n] = v;
        if (n < best_node - 3 || n > best_node + 3) {
            sum += v;
            ++bg_cnt;
        }
    }
    int floor_val = bg_cnt > 0 ? (sum / bg_cnt) : 0;
    int energy = prof[best_node] - floor_val;
    if (sig_out) *sig_out = energy > 0 ? energy : 0;
    if (energy < gate) return -1;

    if (peak_out) *peak_out = best_node;
    return uke_m80p_interp_peak(prof, nodes, best_node, floor_val, axis_max);
}

static inline int uke_m80p_scan_with_roi(const uint8_t *plane, int nodes, int stride,
                                         int axis_max, int hint_peak,
                                         int *peak_out, int *sig_out) {
    if (hint_peak >= 0 && hint_peak < nodes) {
        int lo = hint_peak - UKE_M80P_ROI_HALF_SPAN;
        int hi = hint_peak + UKE_M80P_ROI_HALF_SPAN;
        int pos = uke_m80p_scan_plane(plane, nodes, stride, axis_max,
                                      UKE_M80P_LOCAL_GATE, lo, hi, peak_out, sig_out);
        if (pos >= 0) return pos;
    }
    return uke_m80p_scan_plane(plane, nodes, stride, axis_max,
                               UKE_M80P_FULL_GATE, 0, nodes - 1, peak_out, sig_out);
}

// Decode one NT36532 0x1d pen frame (frame must be at least UKE_M80P_SHORT_FRAME_LEN bytes).
// Plane 0: 40-node short axis (stride=1, 12x40); Plane 1: 60-node long axis (stride=8, 8x60).
static inline int uke_m80p_decode_frame(struct uke_m80p_state *st,
                                        const uint8_t *frame, size_t frame_len,
                                        struct uke_m80p_sample *out) {
    if (!st || !frame || !out || frame_len < UKE_M80P_SHORT_FRAME_LEN) return 0;
    const uint8_t *short_plane = frame + UKE_M80P_PLANES_OFFSET;
    const uint8_t *long_plane  = frame + UKE_M80P_PLANES_OFFSET + UKE_M80P_PLANE_BYTES;

    int short_peak = -1, long_peak = -1;
    int short_sig = 0, long_sig = 0;

    int raw_y = uke_m80p_scan_with_roi(short_plane, UKE_M80P_SHORT_NODES, 1,
                                       UKE_M80P_SHORT_AXIS_MAX, st->hint_short_peak,
                                       &short_peak, &short_sig);
    int raw_x = uke_m80p_scan_with_roi(long_plane, UKE_M80P_LONG_NODES, 8,
                                       UKE_M80P_LONG_AXIS_MAX, st->hint_long_peak,
                                       &long_peak, &long_sig);

    if (raw_x >= 0 && raw_y >= 0) {
        int sig = short_sig < long_sig ? short_sig : long_sig;
        if (!st->in_range) {
            st->smooth_x = raw_x;
            st->smooth_y = raw_y;
        } else {
            // Adaptive integer EMA: light smoothing for slow strokes, near-direct for fast motion.
            int dx = raw_x - st->smooth_x; if (dx < 0) dx = -dx;
            int dy = raw_y - st->smooth_y; if (dy < 0) dy = -dy;
            int dist = dx + dy;
            int alpha_num = dist > 260 ? 7 : (dist > 80 ? 5 : 3); // out of 8
            st->smooth_x = (st->smooth_x * (8 - alpha_num) + raw_x * alpha_num + 4) / 8;
            st->smooth_y = (st->smooth_y * (8 - alpha_num) + raw_y * alpha_num + 4) / 8;
        }
        st->in_range = 1;
        st->hint_long_peak = long_peak;
        st->hint_short_peak = short_peak;
        st->last_signal = sig;
        st->miss_frames = 0;

        out->in_range = 1;
        out->x = st->smooth_x;
        out->y = st->smooth_y;
        out->signal = sig;
        return 1;
    }

    if (st->in_range && st->miss_frames < UKE_M80P_DROP_HOLD_MAX) {
        ++st->miss_frames;
        out->in_range = 1;
        out->x = st->smooth_x;
        out->y = st->smooth_y;
        out->signal = st->last_signal;
        return 1;
    }

    st->in_range = 0;
    st->hint_long_peak = -1;
    st->hint_short_peak = -1;
    st->last_signal = 0;
    st->miss_frames = 0;

    out->in_range = 0;
    out->x = st->smooth_x;
    out->y = st->smooth_y;
    out->signal = 0;
    return 1;
}

#ifdef __cplusplus
}
#endif
#endif // UKE_M80P_HOVER_H
