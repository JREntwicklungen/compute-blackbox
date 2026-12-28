// SPDX-License-Identifier: GPL-3.0-only
#include "volume.h"

void llfx_process(void *state, const uint8_t *parameters, int32_t *stereo, unsigned frames)
{
    LlfxVolume *volume = state;
    llfx_volume_target(volume, parameters[0] * .01f);

    while (frames && volume->phase > 1) {
        float gain = llfx_volume_tick(volume);
        if (gain != 1.f) {
            stereo[0] = llfx_audio_sample(stereo[0] * gain);
            stereo[1] = llfx_audio_sample(stereo[1] * gain);
        }
        stereo += 2;
        --frames;
    }

    float gain = volume->gain;
    if (gain == 1.f) return;
    if (gain == 0.f) {
        for (unsigned i = 0; i < 2 * frames; ++i) stereo[i] = 0;
        return;
    }
    for (unsigned i = 0; i < 2 * frames; ++i)
        stereo[i] = llfx_audio_sample(stereo[i] * gain);
}
