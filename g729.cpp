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

#include "log.h"
#include "amci/amci.h"
#include "amci/codecs.h"
#include "AmLcConfig.h"

#include <confuse.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <cstring>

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

/* bcg729 build selected for the current CPU in g729_load() */
static const bcg729_impl_t *bcg729 = nullptr;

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

#define CFG_OPT_IMPLEMENTATION "implementation"

/* the implementation option of the module section in sems.conf:
 *   module "g729bcg" { implementation = auto|base|v2|v3 } */
static int g729_configured_implementation(std::string &name)
{
    auto it = AmConfig.module_config.find(MOD_NAME);
    if (it == AmConfig.module_config.end())
        return 0;

    cfg_opt_t opt[] = { CFG_STR(CFG_OPT_IMPLEMENTATION, "auto", CFGF_NONE), CFG_END() };
    cfg_t *cfg = cfg_init(opt, CFGF_NONE);
    if (!cfg)
        return -1;
    if (cfg_parse_buf(cfg, it->second.c_str()) != CFG_SUCCESS) {
        ERROR("configuration of module %s parse error", MOD_NAME);
        cfg_free(cfg);
        return -1;
    }
    name = cfg_getstr(cfg, CFG_OPT_IMPLEMENTATION);
    cfg_free(cfg);
    return 0;
}

static int g729_load(void)
{
    int forced;
    const char *env;
    std::string name = "auto";

    if (g729_configured_implementation(name))
        return -1;

    if (name != "auto") {
        const bcg729_impl_t *impl = bcg729_impl_find(name.c_str());
        if (!impl) {
            std::string known = "auto";
            for (const bcg729_impl_t *const *p = bcg729_impls; *p; p++)
                known += std::string(", ") + (*p)->name;
            ERROR("g729: unknown %s '%s', expected one of: %s", CFG_OPT_IMPLEMENTATION, name.c_str(), known.c_str());
            return -1;
        }
        if (bcg729_impl_supported(impl)) {
            bcg729 = impl;
            INFO("g729: using bcg729 '%s' implementation (configured)", bcg729->name);
            return 0;
        }
        WARN("g729: configured bcg729 implementation '%s' is not supported by this CPU, selecting automatically",
             name.c_str());
    }

    /* G729BCG_IMPL in the environment is kept for tests and sems-bcg729-bench */
    env = getenv("G729BCG_IMPL");
    bcg729 = bcg729_select(&forced);
    if (env && *env && !forced)
        WARN("g729: G729BCG_IMPL='%s' is unknown or not supported by this CPU, ignored", env);
    INFO("g729: using bcg729 '%s' implementation%s", bcg729->name,
         forced ? " (forced by G729BCG_IMPL)" : "");
    return 0;
}

struct G729_codec
{
    bcg729DecoderChannelContextStruct* dec;
    bcg729EncoderChannelContextStruct* enc;
};

long g729_create(const char* format_parameters, amci_codec_fmt_info_t* format_description)
{
    struct G729_codec *codec;

    codec = new struct G729_codec;
    codec->enc = bcg729->initEncoder(G729_ENABLE_VAD);
    codec->dec = bcg729->initDecoder();

    return (long) codec;
}

static void
g729_destroy(long h_codec)
{
    struct G729_codec *codec = (struct G729_codec *) h_codec;

    if (!h_codec)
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

    if (!h_codec)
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

    if (!h_codec)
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
