/*
  This file is part of SEMS, a free SIP media server.
 Copyright (c) 2007, Vadim Lebedev
 Copyright (c) 2010, Stefan Sayer
 All rights reserved.

 Redistribution and use in source and binary forms, with or without
 modification, are permitted provided that the following conditions are met:
     * Redistributions of source code must retain the above copyright
       notice, this list of conditions and the following disclaimer.
     * Redistributions in binary form must reproduce the above copyright
       notice, this list of conditions and the following disclaimer in the
       documentation and/or other materials provided with the distribution.
     * Neither the name of the <organization> nor the
       names of its contributors may be used to endorse or promote products
       derived from this software without specific prior written permission.
 THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
 ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 DISCLAIMED. IN NO EVENT SHALL <COPYRIGHT HOLDER> BE LIABLE FOR ANY
 DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

/* log.h falls back to its own LOG_BUFFER_LEN, while SEMS sizes log_buf with the one it
   is built with: the build must pass SEMS's value (pkg-config libsems), or a long log line
   writes past the end of log_buf */
#ifndef LOG_BUFFER_LEN
#error "LOG_BUFFER_LEN is not set: SEMS's compile definitions are missing"
#endif
#include "log.h"
#include "amci/amci.h"
#include "amci/codecs.h"
#include <confuse.h>
#include <cstdarg>
#include <cstdio>

#include <stdio.h>
#include <stdlib.h>
#include <cstring>
#include <new>

#include "bcg729_dispatch.h"

#define G729_PAYLOAD_ID          18
#define G729_BYTES_PER_FRAME     10
#define G729_SID_BYTES           2  /* G.729 Annex B comfort noise frame */
#define PCM_SAMPLES_PER_FRAME    80
#define G729_SAMPLES_PER_FRAME   10
#define PCM_BYTES_PER_FRAME      160

#define G729_ENABLE_VAD          0

static int pcm16_2_g729(
    unsigned char* out_buf, unsigned char* in_buf, unsigned int size, 
    unsigned int channels, unsigned int rate, long h_codec);

static int g729_2_pcm16(
    unsigned char* out_buf, unsigned char* in_buf, unsigned int size, 
    unsigned int channels, unsigned int rate, long h_codec);

static long g729_create(const char* format_parameters, amci_codec_fmt_info_t* format_description);
static void g729_destroy(long h_codec);

static unsigned int g729_bytes2samples(long, unsigned int);
static unsigned int g729_samples2bytes(long, unsigned int);

static int g729_load(void);

/* bcg729 build selected in g729_load() */
static const bcg729_impl_t *bcg729 = nullptr;

/*
 * Description of the module in core.show.modules (sems with amci_description, see amci.h): the
 * instruction set of the codec build g729_load() selected, and how: configured, auto or default
 */
static char module_description[160];

static const char *module_description_get(void)
{
    return module_description;
}

#ifdef AMCI_DESCRIPTION
AMCI_DESCRIPTION(module_description_get)
#endif

/* instruction set of a codec build, by its variant name (the -march of cmake/bcg729.cmake) */
static const char *variant_isa(const char *variant)
{
    static const struct {
        const char *variant, *isa;
    } isa[] = {
        { "base", "SSE2 (x86-64)" },
        { "sse42", "SSE4.2 (x86-64-v2)" },
        { "avx2", "AVX2 (x86-64-v3)" },
    };
    for (const auto &i : isa)
        if (!strcmp(variant, i.variant))
            return i.isa;
    return variant;
}

/*
 * The module's section in sems.conf (sems with amci_configure, see amci.h), parsed before
 * module_load:
 *
 *   module "sems-modules-g729-bcg/g729bcg" {
 *       implementation = avx2    # the codec build: base, sse42, avx2, or auto
 *   }
 *
 * implementation: the build to use; auto: the best for the CPU; not set: base. One this CPU
 * cannot run, an unknown one, or an unknown option fails the loading of the module, and so the
 * start of sems.
 */
static const bcg729_impl_t *configured  = nullptr;
static bool                 auto_select = false;

static void config_error(cfg_t *, const char *fmt, va_list ap)
{
    char buf[256];
    vsnprintf(buf, sizeof(buf), fmt, ap);
    ERROR("g729: configuration: %s", buf);
}

static int module_configure(const char *config)
{
    cfg_opt_t opts[] = { CFG_STR("implementation", nullptr, CFGF_NODEFAULT), CFG_END() };
    cfg_t    *cfg    = cfg_init(opts, CFGF_NONE);
    if (!cfg)
        return -1;
    cfg_set_error_function(cfg, config_error);

    configured  = nullptr;
    auto_select = false;
    int ret    = cfg_parse_buf(cfg, config ? config : "") == CFG_SUCCESS ? 0 : -1;
    if (!ret && cfg_size(cfg, "implementation")) {
        const char *name = cfg_getstr(cfg, "implementation");
        const bcg729_impl_t  *impl = bcg729_impl_find(name);
        if (!strcmp(name, "auto")) {
            auto_select = true;
        } else if (!impl) {
            char names[96] = "";
            for (const bcg729_impl_t *const *i = bcg729_impls; *i; i++)
                snprintf(names + strlen(names), sizeof(names) - strlen(names), "%s%s", i == bcg729_impls ? "" : ", ",
                         (*i)->name);
            ERROR("g729: configuration: implementation '%s' is unknown (%s, auto)", name, names);
            ret = -1;
        } else if (!bcg729_impl_supported(impl)) {
            ERROR("g729: configuration: implementation '%s' is not supported by this CPU", name);
            ret = -1;
        } else {
            configured = impl;
        }
    }
    cfg_free(cfg);
    return ret;
}

#ifdef AMCI_CONFIGURE
AMCI_CONFIGURE(module_configure)
#endif

BEGIN_EXPORTS( "g729", g729_load, AMCI_NO_MODULEDESTROY)

    BEGIN_CODECS
    CODEC(
        CODEC_G729, pcm16_2_g729, g729_2_pcm16, AMCI_NO_CODEC_PLC,
        (amci_codec_init_t)g729_create, (amci_codec_destroy_t)g729_destroy,
        g729_bytes2samples, g729_samples2bytes)
    END_CODECS

    BEGIN_PAYLOADS
        PAYLOAD( G729_PAYLOAD_ID, "G729", 8000, 8000, 1, CODEC_G729, AMCI_PT_AUDIO_FRAME )
    END_PAYLOADS

    BEGIN_FILE_FORMATS
    END_FILE_FORMATS

END_EXPORTS

/*
 * The variant configured in sems.conf (module_configure()): one by name, or auto for the best
 * for this CPU; else base (the first one built).
 */
static int g729_load(void)
{
    const char *how = configured ? "configured" : auto_select ? "auto" : "default";
    bcg729          = configured ? configured : auto_select ? bcg729_select() : bcg729_impls[0];
    INFO("g729: using bcg729 '%s' implementation (%s)", bcg729->name, how);
    snprintf(module_description, sizeof(module_description), "bcg729: %s build, %s",
             variant_isa(bcg729->name), how);
    return 0;
}

struct G729_codec
{
    bcg729DecoderChannelContextStruct* dec;
    bcg729EncoderChannelContextStruct* enc;
};

/* sems takes -1 from the codec init as a failure (AMCI), but keeps it as the handle and
 * passes it to the other functions: neither 0 nor -1 is a codec */
static inline bool g729_valid(long h_codec)
{
    return h_codec != 0 && h_codec != -1;
}

long g729_create(const char* format_parameters, amci_codec_fmt_info_t* format_description)
{
    struct G729_codec *codec;

    /* no exception through the C interface: an allocation failure fails this codec only */
    codec = new (std::nothrow) struct G729_codec;
    if (!codec) {
        ERROR("g729: out of memory");
        return -1;
    }
    codec->enc = bcg729->initEncoder(G729_ENABLE_VAD);
    codec->dec = bcg729->initDecoder();
    if (!codec->enc || !codec->dec) {
        ERROR("g729: out of memory");
        if (codec->enc)
            bcg729->closeEncoder(codec->enc);
        if (codec->dec)
            bcg729->closeDecoder(codec->dec);
        delete codec;
        return -1;
    }

    return (long) codec;
}

static void
g729_destroy(long h_codec)
{
    struct G729_codec *codec = (struct G729_codec *) h_codec;

    if (!g729_valid(h_codec))
        return;

    bcg729->closeDecoder(codec->dec);
    bcg729->closeEncoder(codec->enc);
    delete codec;
}

static int pcm16_2_g729(
    unsigned char* out_buf, unsigned char* in_buf, unsigned int size, 
    unsigned int channels, unsigned int rate, long h_codec )
{
    struct G729_codec *codec = (struct G729_codec *) h_codec;
    unsigned int x, out_size = 0;
    uint8_t frameSize;

    if (!g729_valid(h_codec))
        return -1;

    /*if (size % PCM_BYTES_PER_FRAME != 0) {
        WARN("pcm16_2_g729: number of blocks should be integral (size = %u, block size = %u)", size, PCM_BYTES_PER_FRAME);
    }*/

    for(x = 0; x + PCM_BYTES_PER_FRAME <= size; x+=PCM_BYTES_PER_FRAME){
        bcg729->encode(codec->enc, (int16_t *)in_buf, out_buf, &frameSize);
        in_buf += PCM_BYTES_PER_FRAME;
        out_buf += G729_BYTES_PER_FRAME;
        out_size += G729_BYTES_PER_FRAME;
    }

    /* a partial frame at the end (resampled 11.025/22.05 kHz prompts) is encoded
     * padded with silence, never read past the input nor carried to the next call */
    unsigned int rest = (size - x) & ~1u; /* whole samples */
    if (rest) {
        int16_t last[PCM_SAMPLES_PER_FRAME] = {};
        memcpy(last, in_buf, rest);
        bcg729->encode(codec->enc, last, out_buf, &frameSize);
        out_size += G729_BYTES_PER_FRAME;
    }

    return out_size;
}

/*
 * RTP payload as in RFC 3551 4.5.6: any number of 10 byte frames, optionally
 * followed by one 2 byte SID frame (G.729 Annex B). Each frame decodes to 80
 * samples. Bytes not forming a frame are ignored: the decoder is never given
 * less than a whole frame, and the output never exceeds g729_bytes2samples(size).
 */
static int g729_2_pcm16(
    unsigned char* out_buf, unsigned char* in_buf, unsigned int size,
    unsigned int channels, unsigned int rate, long h_codec )
{
    struct G729_codec *codec = (struct G729_codec *) h_codec;
    unsigned int frames = size / G729_BYTES_PER_FRAME;
    unsigned int rest = size % G729_BYTES_PER_FRAME;
    unsigned int x, out_size = 0;

    if (!g729_valid(h_codec))
        return -1;

    for (x = 0; x < frames; x++) {
        bcg729->decode(codec->dec, in_buf, G729_BYTES_PER_FRAME, 0, 0, 0, (int16_t *)out_buf);
        in_buf += G729_BYTES_PER_FRAME;
        out_buf += PCM_BYTES_PER_FRAME;
        out_size += PCM_BYTES_PER_FRAME;
    }

    if (rest == G729_SID_BYTES) {
        bcg729->decode(codec->dec, in_buf, G729_SID_BYTES, 0, 1, 0, (int16_t *)out_buf);
        out_size += PCM_BYTES_PER_FRAME;
    }

    return out_size;
}

/* same frame parsing as g729_2_pcm16: a trailing SID frame also gives 80 samples */
static unsigned int g729_bytes2samples(long h_codec, unsigned int num_bytes) {
    return (num_bytes / G729_BYTES_PER_FRAME) * PCM_SAMPLES_PER_FRAME
        + ((num_bytes % G729_BYTES_PER_FRAME) == G729_SID_BYTES ? PCM_SAMPLES_PER_FRAME : 0);
}

static unsigned int g729_samples2bytes(long h_codec, unsigned int num_samples) {
    return num_samples>>3;
}
