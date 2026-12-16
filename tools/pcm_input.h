/* raw PCM input helpers shared by sems-bcg729-bench and tests/variants_equal */
#ifndef PCM_INPUT_H
#define PCM_INPUT_H

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define FRAME_SAMPLES 80

typedef struct {
    const char *name;
    int16_t *pcm;
    size_t frames;
} pcm_input_t;

/* raw 16-bit native endian 8 kHz mono; returns 0 on success */
static int pcm_load(pcm_input_t *in, const char *path)
{
    FILE *f = fopen(path, "rb");
    long size;

    if (!f)
        return -1;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    in->frames = size / (FRAME_SAMPLES * sizeof(int16_t));
    in->pcm = malloc(in->frames * FRAME_SAMPLES * sizeof(int16_t) + 1);
    if (!in->pcm || fread(in->pcm, FRAME_SAMPLES * sizeof(int16_t), in->frames, f) != in->frames) {
        fclose(f);
        return -1;
    }
    fclose(f);
    in->name = path;
    return 0;
}

/*
 * deterministic tone + noise mix with loud and silent parts,
 * so VAD/DTX and the full amplitude range get exercised
 */
static void pcm_synth(pcm_input_t *in, size_t frames)
{
    uint32_t s = 1;
    size_t i;

    in->name = "synthetic";
    in->frames = frames;
    in->pcm = malloc(frames * FRAME_SAMPLES * sizeof(int16_t));
    for (i = 0; i < frames * FRAME_SAMPLES; i++) {
        double env = (i / 8000) % 4 == 3 ? 0.002 : 1.0; /* every 4th second near silence */
        double v;
        s = s * 1103515245u + 12345u;
        v = env * (14000 * sin(i * 0.05) * sin(i * 0.0007) + 6000 * sin(i * 0.31)) +
            (double)((int)(s >> 16) % 2000 - 1000) * (env < 1 ? 0.05 : 1);
        if (v > 32767)
            v = 32767;
        if (v < -32768)
            v = -32768;
        in->pcm[i] = (int16_t)v;
    }
}

#endif
