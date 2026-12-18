/*
 * Checks that every bcg729 variant the CPU can run produces exactly the same
 * bitstream and decoded audio as the baseline variant.
 *
 * usage: bcg729_variants_equal [raw 8 kHz s16 pcm files...]
 * A synthetic signal is always tested in addition to the given files.
 * Each input is run with VAD/DTX off and on; the decoder also gets simulated
 * frame erasures so the concealment path is compared too.
 */
#include "bcg729_dispatch.h"
#include "pcm_input.h"

#include <string.h>

typedef struct {
    uint64_t bitstream;
    uint64_t audio;
    size_t sid_frames;
    size_t untransmitted;
} result_t;

static uint64_t fnv1a(uint64_t h, const void *data, size_t len)
{
    const uint8_t *p = data;
    while (len--) {
        h ^= *p++;
        h *= 0x100000001b3ull;
    }
    return h;
}

static result_t run(const bcg729_impl_t *impl, const pcm_input_t *in, int vad)
{
    bcg729EncoderChannelContextStruct *enc = impl->initEncoder(vad);
    bcg729DecoderChannelContextStruct *dec = impl->initDecoder();
    result_t r = { 0xcbf29ce484222325ull, 0xcbf29ce484222325ull, 0, 0 };
    size_t f;

    for (f = 0; f < in->frames; f++) {
        uint8_t bs[10], len = 0;
        int16_t out[FRAME_SAMPLES];
        uint8_t erased = (f % 37) == 36;

        impl->encode(enc, in->pcm + f * FRAME_SAMPLES, bs, &len);
        r.bitstream = fnv1a(r.bitstream, &len, 1);
        r.bitstream = fnv1a(r.bitstream, bs, len);

        if (len == 2)
            r.sid_frames++;

        if (len == 0) {
            /* DTX: nothing transmitted, decoder continues comfort noise */
            r.untransmitted++;
            impl->decode(dec, NULL, 0, 0, 1, 0, out);
        } else if (erased) {
            /* lost packet: decoder conceals using its state */
            impl->decode(dec, NULL, 0, 1, 0, 0, out);
        } else {
            impl->decode(dec, bs, len, 0, len == 2, 0, out);
        }
        r.audio = fnv1a(r.audio, out, sizeof(out));
    }

    impl->closeEncoder(enc);
    impl->closeDecoder(dec);
    return r;
}

static int check(const pcm_input_t *in)
{
    int failed = 0, vad;

    for (vad = 0; vad <= 1; vad++) {
        const bcg729_impl_t *const *p;
        result_t ref = run(bcg729_impls[0], in, vad);

        printf("%s, vad=%d: %zu frames, %zu SID, %zu not transmitted\n", in->name, vad, in->frames,
               ref.sid_frames, ref.untransmitted);
        printf("  %-5s bitstream %016llx audio %016llx\n", bcg729_impls[0]->name,
               (unsigned long long)ref.bitstream, (unsigned long long)ref.audio);

        for (p = bcg729_impls + 1; *p; p++) {
            result_t r;
            if (!bcg729_impl_supported(*p)) {
                printf("  %-5s skipped: not supported by this CPU\n", (*p)->name);
                continue;
            }
            r = run(*p, in, vad);
            printf("  %-5s bitstream %016llx audio %016llx %s\n", (*p)->name,
                   (unsigned long long)r.bitstream, (unsigned long long)r.audio,
                   (r.bitstream == ref.bitstream && r.audio == ref.audio) ? "OK" : "MISMATCH");
            if (r.bitstream != ref.bitstream || r.audio != ref.audio)
                failed = 1;
        }
    }
    return failed;
}

int main(int argc, char *argv[])
{
    pcm_input_t in;
    int failed = 0, i;

    pcm_synth(&in, 3000);
    failed |= check(&in);
    free(in.pcm);

    for (i = 1; i < argc; i++) {
        if (pcm_load(&in, argv[i])) {
            fprintf(stderr, "cannot read %s\n", argv[i]);
            return 2;
        }
        failed |= check(&in);
        free(in.pcm);
    }

    printf(failed ? "FAILED: variants differ\n" : "all variants are bit-exact\n");
    return failed;
}
