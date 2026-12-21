#include "bcg729_dispatch.h"

#include <stdlib.h>
#include <string.h>

/* declarations and descriptor of the renamed API of one variant (see cmake/bcg729.cmake) */
#define BCG729_VARIANT(v)                                                                                   \
    bcg729EncoderChannelContextStruct *initBcg729EncoderChannel_##v(uint8_t);                               \
    void closeBcg729EncoderChannel_##v(bcg729EncoderChannelContextStruct *);                                \
    void bcg729Encoder_##v(bcg729EncoderChannelContextStruct *, const int16_t[], uint8_t[], uint8_t *);     \
    void bcg729GetRFC3389Payload_##v(bcg729EncoderChannelContextStruct *, uint8_t[]);                       \
    bcg729DecoderChannelContextStruct *initBcg729DecoderChannel_##v(void);                                  \
    void closeBcg729DecoderChannel_##v(bcg729DecoderChannelContextStruct *);                                \
    void bcg729Decoder_##v(bcg729DecoderChannelContextStruct *, const uint8_t[], uint8_t, uint8_t, uint8_t, \
                           uint8_t, int16_t[]);                                                             \
    static const bcg729_impl_t impl_##v = {                                                                 \
        #v,                                                                                                 \
        initBcg729EncoderChannel_##v, closeBcg729EncoderChannel_##v, bcg729Encoder_##v,                     \
        bcg729GetRFC3389Payload_##v,                                                                        \
        initBcg729DecoderChannel_##v, closeBcg729DecoderChannel_##v, bcg729Decoder_##v,                     \
    };

BCG729_VARIANT(base)
#ifdef BCG729_HAVE_SSE42
BCG729_VARIANT(sse42)
#endif
#ifdef BCG729_HAVE_AVX2
BCG729_VARIANT(avx2)
#endif

const bcg729_impl_t *const bcg729_impls[] = {
    &impl_base,
#ifdef BCG729_HAVE_SSE42
    &impl_sse42,
#endif
#ifdef BCG729_HAVE_AVX2
    &impl_avx2,
#endif
    NULL
};

int bcg729_impl_supported(const bcg729_impl_t *impl)
{
    if (!impl)
        return 0;
#if defined(__x86_64__) && (defined(BCG729_HAVE_SSE42) || defined(BCG729_HAVE_AVX2))
    __builtin_cpu_init();
#ifdef BCG729_HAVE_SSE42
    if (impl == &impl_sse42)
        return __builtin_cpu_supports("x86-64-v2");
#endif
#ifdef BCG729_HAVE_AVX2
    if (impl == &impl_avx2)
        return __builtin_cpu_supports("x86-64-v3");
#endif
#endif
    return impl == &impl_base;
}

const bcg729_impl_t *bcg729_impl_find(const char *name)
{
    const bcg729_impl_t *const *p;
    for (p = bcg729_impls; *p; p++) {
        if (strcmp((*p)->name, name) == 0)
            return *p;
    }
    return NULL;
}

const bcg729_impl_t *bcg729_select(int *forced)
{
    const bcg729_impl_t *const *p;
    const bcg729_impl_t *best = &impl_base;
    const char *env = getenv("G729BCG_IMPL");

    if (forced)
        *forced = 0;

    if (env && *env) {
        const bcg729_impl_t *impl = bcg729_impl_find(env);
        if (bcg729_impl_supported(impl)) {
            if (forced)
                *forced = 1;
            return impl;
        }
    }

    /* variants are ordered from baseline to the most demanding */
    for (p = bcg729_impls; *p; p++) {
        if (bcg729_impl_supported(*p))
            best = *p;
    }
    return best;
}
