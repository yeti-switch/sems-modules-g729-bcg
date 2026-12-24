/*
 * Encodes a raw 8 kHz s16 pcm file (VAD off) with every bcg729 variant the CPU can
 * run and compares the bitstream with a reference produced by upstream bcg729 1.1.2
 * with the fixes of bcg729-changes.md, in plain C (no SIMD).
 *
 * usage: bcg729_bitstream_ref <pcm> <reference bitstream>
 *
 * data/phi_scaling.pcm: a synthetic three-tone signal where Phi(0,0) of the fixed
 * codebook search reaches [0x3e666667, 0x3fffffff], where upstream PhiScaling wrapped
 * below zero (65509..65534). data/phi_scaling.bit: upstream 1.1.2 with
 * BelledonneCommunications/bcg729#26 applied, which computes the scaling unsigned.
 */
#include "bcg729_dispatch.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FRAME_SAMPLES 80
#define FRAME_BYTES 10

static unsigned char *read_file(const char *path, long *size)
{
    FILE *f = fopen(path, "rb");
    unsigned char *buf;

    if (!f) {
        perror(path);
        exit(2);
    }
    fseek(f, 0, SEEK_END);
    *size = ftell(f);
    rewind(f);
    buf = malloc(*size ? *size : 1);
    if (fread(buf, 1, *size, f) != (size_t)*size) {
        perror(path);
        exit(2);
    }
    fclose(f);
    return buf;
}

int main(int argc, char **argv)
{
    const bcg729_impl_t *const *p;
    unsigned char *pcm, *ref;
    long pcm_size, ref_size, frames;
    int failed = 0, tested = 0;

    if (argc != 3) {
        fprintf(stderr, "usage: %s <pcm> <reference bitstream>\n", argv[0]);
        return 2;
    }
    pcm = read_file(argv[1], &pcm_size);
    ref = read_file(argv[2], &ref_size);
    frames = pcm_size / (FRAME_SAMPLES * 2);
    if (ref_size != frames * FRAME_BYTES) {
        fprintf(stderr, "%s: %ld bytes, %ld expected for %ld frames\n", argv[2], ref_size,
                frames * FRAME_BYTES, frames);
        return 2;
    }

    for (p = bcg729_impls; *p; p++) {
        const bcg729_impl_t *impl = *p;
        bcg729EncoderChannelContextStruct *enc;
        long f;

        if (!bcg729_impl_supported(impl)) {
            printf("%-5s not supported by this CPU, skipped\n", impl->name);
            continue;
        }
        tested++;
        enc = impl->initEncoder(0);
        for (f = 0; f < frames; f++) {
            int16_t in[FRAME_SAMPLES];
            uint8_t bs[FRAME_BYTES], len = 0;

            memcpy(in, pcm + f * FRAME_SAMPLES * 2, sizeof(in));
            impl->encode(enc, in, bs, &len);
            if (len != FRAME_BYTES || memcmp(bs, ref + f * FRAME_BYTES, FRAME_BYTES)) {
                printf("%-5s differs from the reference at frame %ld\n", impl->name, f);
                failed = 1;
                break;
            }
        }
        if (f == frames)
            printf("%-5s %ld frames identical to the reference\n", impl->name, frames);
        impl->closeEncoder(enc);
    }

    free(pcm);
    free(ref);
    return failed || !tested;
}
