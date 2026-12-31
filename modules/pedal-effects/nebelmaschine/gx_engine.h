// SPDX-License-Identifier: GPL-3.0-only
// Adapted from isod89/pocket-nebula, firmware/apps/nebula/gx_engine.h.
// COMPUTE port, November 2026. History and DSP state belong to the slot.
#pragma once
#include "../dsp.h"

enum { GX_HISTORY = 32768, GX_MASK = GX_HISTORY - 1, GX_VOICES = 48, GX_RATE = 24000 };

typedef struct {
    uint32_t pos, phase;          // wrapping Q16 history position and Q32 envelope
    // Zero multiplier selects a fixed signed Q16 step with a proven safe path.
    // Other voices retain the float trajectory and get the seam taper.
    union { int32_t step; float rate; };
    float multiplier;
    uint32_t increment, last_phase;
    float left, right;
} Grain;

typedef struct {
    unsigned random, norm_clock;
    float resume_from;
    unsigned write;
    float window[65];
    uint16_t gain_ramp;
    uint8_t window_cursor, window_pending;
    float size, variation, overlap, mean_length, launch_step, sync_hz, shape, pitch, spread, reverse, position, spray;
    float glide_ratio, rate_limit;
    uint8_t scale, resume_left;
    unsigned voices;
    float scan, motion_rate, depth, glide, width, jitter, norm;
    float lowpass, highpass, feedback_target, dry_target, wet_target;
    float countdown, motion, scan_offset, fb_last, fb_dc, feedback, dry, wet;
    float lp[2], hp[2];
    Filter dec[2], up[2][2];
    Grain grains[GX_VOICES];     // contiguous, in summation order
    uint8_t saved[17], assignment, last_press, latch, frozen, cancel;
    int16_t history[GX_HISTORY+1]; // final element mirrors history[0]
} Nebel;
