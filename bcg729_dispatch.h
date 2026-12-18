/*
 * Runtime selection between bcg729 builds for different x86-64 levels.
 * All variants are compiled from the same sources and produce bit-exact
 * output; they differ only in the instruction set the compiler may use.
 */
#ifndef BCG729_DISPATCH_H
#define BCG729_DISPATCH_H

#include <bcg729/encoder.h>
#include <bcg729/decoder.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;

    bcg729EncoderChannelContextStruct *(*initEncoder)(uint8_t enableVAD);
    void (*closeEncoder)(bcg729EncoderChannelContextStruct *ctx);
    void (*encode)(bcg729EncoderChannelContextStruct *ctx, const int16_t inputFrame[],
                   uint8_t bitStream[], uint8_t *bitStreamLength);
    void (*getRFC3389Payload)(bcg729EncoderChannelContextStruct *ctx, uint8_t payload[]);

    bcg729DecoderChannelContextStruct *(*initDecoder)(void);
    void (*closeDecoder)(bcg729DecoderChannelContextStruct *ctx);
    void (*decode)(bcg729DecoderChannelContextStruct *ctx, const uint8_t bitStream[],
                   uint8_t bitStreamLength, uint8_t frameErasureFlag, uint8_t SIDFrameFlag,
                   uint8_t rfc3389PayloadFlag, int16_t signal[]);
} bcg729_impl_t;

/* all built variants, baseline first, NULL terminated */
extern const bcg729_impl_t *const bcg729_impls[];

/* 1 if the current CPU can run the variant */
int bcg729_impl_supported(const bcg729_impl_t *impl);

/* variant by name, NULL if not built */
const bcg729_impl_t *bcg729_impl_find(const char *name);

/*
 * Best variant supported by the current CPU.
 * The G729BCG_IMPL environment variable forces a variant by name if it is
 * built and supported; *forced is set to 1 in that case (may be NULL).
 */
const bcg729_impl_t *bcg729_select(int *forced);

#ifdef __cplusplus
}
#endif

#endif /* BCG729_DISPATCH_H */
