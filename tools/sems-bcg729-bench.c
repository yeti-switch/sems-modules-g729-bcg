/*
 * sems-bcg729-bench: G.729 encoder/decoder throughput of the bcg729 build
 * linked into the sems g729bcg module, and the resulting channel capacity.
 *
 * Every simulated channel has its own encoder and decoder; each 10 ms round
 * encodes one frame per channel and decodes the produced bitstream, as a
 * two-way call does. Many channels per thread (-c) bring the cache pressure
 * of a loaded server into the measurement, several threads (-t) the all-core
 * clock and shared cache effects.
 *
 * The numbers cover the codec only: sems itself (RTP, jitter buffer, timers...)
 * needs CPU per channel too.
 */
#define _GNU_SOURCE
#include "bcg729_dispatch.h"
#include "pcm_input.h"

#include <errno.h>
#include <getopt.h>
#include <pthread.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define G729_FRAME_BYTES 10
#define FRAMES_PER_SECOND 100 /* 10 ms frames */

typedef struct {
    const bcg729_impl_t *impl;
    const pcm_input_t *input;
    int channels;
    double seconds;
    int thread_index;
    pthread_barrier_t *start;
    /* results */
    unsigned long long frames; /* frames per direction processed by all channels */
    double encode_seconds;
    double decode_seconds;
    int failed;
} worker_t;

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static void *worker(void *arg)
{
    worker_t *w = arg;
    const bcg729_impl_t *impl = w->impl;
    bcg729EncoderChannelContextStruct **enc = calloc(w->channels, sizeof(*enc));
    bcg729DecoderChannelContextStruct **dec = calloc(w->channels, sizeof(*dec));
    uint8_t *bitstream = malloc((size_t)w->channels * G729_FRAME_BYTES);
    uint8_t *length = malloc(w->channels);
    size_t *position = malloc(w->channels * sizeof(size_t));
    int16_t out[FRAME_SAMPLES];
    double deadline;
    int c;

    if (!enc || !dec || !bitstream || !length || !position) {
        w->failed = 1;
        pthread_barrier_wait(w->start);
        return NULL;
    }
    for (c = 0; c < w->channels; c++) {
        enc[c] = impl->initEncoder(0);
        dec[c] = impl->initDecoder();
        /* channels start at different places of the input so they do not all carry the same audio */
        position[c] = ((size_t)c * 7919 + (size_t)w->thread_index * 104729) % w->input->frames;
    }

    pthread_barrier_wait(w->start);
    /* untimed warm-up: let the CPU clock ramp up and the caches fill */
    deadline = now() + 0.5;
    do {
        for (c = 0; c < w->channels; c++) {
            impl->encode(enc[c], w->input->pcm + position[c] * FRAME_SAMPLES, bitstream + c * G729_FRAME_BYTES, &length[c]);
            impl->decode(dec[c], bitstream + c * G729_FRAME_BYTES, length[c], 0, length[c] == 2, 0, out);
            if (++position[c] == w->input->frames)
                position[c] = 0;
        }
    } while (now() < deadline);

    deadline = now() + w->seconds;
    do {
        double t0, t1, t2;

        t0 = now();
        for (c = 0; c < w->channels; c++) {
            impl->encode(enc[c], w->input->pcm + position[c] * FRAME_SAMPLES, bitstream + c * G729_FRAME_BYTES, &length[c]);
            if (++position[c] == w->input->frames)
                position[c] = 0;
        }
        t1 = now();
        for (c = 0; c < w->channels; c++)
            impl->decode(dec[c], bitstream + c * G729_FRAME_BYTES, length[c], 0, length[c] == 2, 0, out);
        t2 = now();

        w->encode_seconds += t1 - t0;
        w->decode_seconds += t2 - t1;
        w->frames += w->channels;
    } while (now() < deadline);

    for (c = 0; c < w->channels; c++) {
        impl->closeEncoder(enc[c]);
        impl->closeDecoder(dec[c]);
    }
    free(enc);
    free(dec);
    free(bitstream);
    free(length);
    free(position);
    return NULL;
}

static int run(const bcg729_impl_t *impl, const pcm_input_t *input, int channels, int threads, double seconds)
{
    worker_t *workers = calloc(threads, sizeof(*workers));
    pthread_t *tids = calloc(threads, sizeof(*tids));
    pthread_barrier_t start;
    unsigned long long frames = 0;
    double encode_us, decode_us, frame_us, per_thread_frames_s = 0, worst_frame_us = 0;
    int t;

    if (!workers || !tids)
        return -1;
    pthread_barrier_init(&start, NULL, threads);
    for (t = 0; t < threads; t++) {
        workers[t].impl = impl;
        workers[t].input = input;
        workers[t].channels = channels;
        workers[t].seconds = seconds;
        workers[t].thread_index = t;
        workers[t].start = &start;
        if ((errno = pthread_create(&tids[t], NULL, worker, &workers[t]))) {
            perror("pthread_create");
            exit(1);
        }
    }

    encode_us = decode_us = 0;
    for (t = 0; t < threads; t++) {
        double w_frame_us;
        pthread_join(tids[t], NULL);
        if (workers[t].failed || !workers[t].frames) {
            fprintf(stderr, "worker %d failed\n", t);
            exit(1);
        }
        frames += workers[t].frames;
        encode_us += workers[t].encode_seconds * 1e6;
        decode_us += workers[t].decode_seconds * 1e6;
        w_frame_us = (workers[t].encode_seconds + workers[t].decode_seconds) * 1e6 / workers[t].frames;
        if (w_frame_us > worst_frame_us)
            worst_frame_us = w_frame_us;
        per_thread_frames_s += workers[t].frames / (workers[t].encode_seconds + workers[t].decode_seconds);
    }
    pthread_barrier_destroy(&start);

    encode_us /= frames;
    decode_us /= frames;
    frame_us = encode_us + decode_us;

    /* one two-way channel needs FRAMES_PER_SECOND encodes and decodes per second */
    printf("%-5s %8d %7d %11.2f %11.2f %10.4f%% %13.0f",
           impl->name, channels, threads, encode_us, decode_us,
           frame_us * FRAMES_PER_SECOND / 1e4, 1e6 / (frame_us * FRAMES_PER_SECOND));
    if (threads > 1)
        printf(" %13.0f", per_thread_frames_s / FRAMES_PER_SECOND);
    printf("\n");

    free(workers);
    free(tids);
    return 0;
}

static void cpu_model(char *buf, size_t size)
{
    FILE *f = fopen("/proc/cpuinfo", "r");
    char line[256];

    snprintf(buf, size, "unknown");
    if (!f)
        return;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "model name", 10) == 0) {
            char *v = strchr(line, ':');
            if (v) {
                v++;
                while (*v == ' ')
                    v++;
                v[strcspn(v, "\n")] = 0;
                snprintf(buf, size, "%s", v);
            }
            break;
        }
    }
    fclose(f);
}

static void usage(const char *name)
{
    printf("usage: %s [-i impl] [-c channels] [-t threads] [-d seconds] [pcm file]\n"
           "\n"
           "G.729 encoder+decoder throughput of the bcg729 build used by the sems g729bcg module.\n"
           "\n"
           "  -i impl      implementation: base, sse42, avx2, or 'all' for every one this CPU supports\n"
           "               (default: the one the module selects on this CPU; G729BCG_IMPL is\n"
           "               honoured, but sems reads it from its own environment, not this one)\n"
           "  -c channels  simulated two-way channels per thread, each with its own codec state\n"
           "               (default 1; use some hundreds to include cache effects of a loaded server)\n"
           "  -t threads   parallel threads, 0 for one per online CPU (default 1)\n"
           "  -d seconds   duration of each measurement (default 3)\n"
           "  pcm file     raw 8 kHz signed 16 bit mono input (default: synthetic signal)\n"
           "\n"
           "Columns: microseconds per 10 ms frame for encoding and decoding, share of one CPU used\n"
           "by one two-way channel, and the resulting channels per CPU. With several threads the\n"
           "values are per thread, i.e. per logical CPU when SMT/hyper-threading siblings are busy\n"
           "too, and 'all threads' is the total. Codec only: sems needs CPU per channel too.\n",
           name);
}

int main(int argc, char *argv[])
{
    const char *impl_name = NULL;
    int channels = 1, threads = 1, opt, selected_forced;
    double seconds = 3;
    pcm_input_t input;
    char model[128];
    const bcg729_impl_t *selected = bcg729_select(&selected_forced);
    const bcg729_impl_t *const *p;

    while ((opt = getopt(argc, argv, "i:c:t:d:h")) != -1) {
        switch (opt) {
        case 'i': impl_name = optarg; break;
        case 'c': channels = atoi(optarg); break;
        case 't': threads = atoi(optarg); break;
        case 'd': seconds = atof(optarg); break;
        case 'h': usage(argv[0]); return 0;
        default: usage(argv[0]); return 2;
        }
    }
    if (channels < 1 || threads < 0 || seconds <= 0) {
        usage(argv[0]);
        return 2;
    }
    if (threads == 0) {
        long n = sysconf(_SC_NPROCESSORS_ONLN);
        threads = n > 0 ? (int)n : 1;
    }

    if (impl_name && strcmp(impl_name, "all") != 0) {
        const bcg729_impl_t *impl = bcg729_impl_find(impl_name);
        if (!impl) {
            fprintf(stderr, "unknown implementation '%s'\n", impl_name);
            return 2;
        }
        if (!bcg729_impl_supported(impl)) {
            fprintf(stderr, "implementation '%s' is not supported by this CPU\n", impl_name);
            return 2;
        }
        selected = impl;
        selected_forced = 0;
    }

    if (optind < argc) {
        if (pcm_load(&input, argv[optind]) || input.frames == 0) {
            fprintf(stderr, "cannot read %s\n", argv[optind]);
            return 2;
        }
    } else {
        pcm_synth(&input, 6000); /* 60 s */
    }

    cpu_model(model, sizeof(model));
    printf("cpu:   %s\n", model);
    printf("impls:");
    for (p = bcg729_impls; *p; p++)
        printf(" %s%s", (*p)->name, bcg729_impl_supported(*p) ? "" : "(unsupported)");
    {
        const bcg729_impl_t *module_impl = bcg729_select(&selected_forced);
        printf(", module selects '%s'%s\n", module_impl->name,
               selected_forced ? " (G729BCG_IMPL of this shell, sems has its own environment)" : "");
    }
    printf("input: %s, %zu frames\n\n", input.name, input.frames);

    printf("%-5s %8s %7s %11s %11s %11s %13s%s\n", "impl", "channels", "threads", "enc us/fr", "dec us/fr",
           "CPU/channel", "channels/cpu", threads > 1 ? "   all threads" : "");

    if (impl_name && strcmp(impl_name, "all") == 0) {
        for (p = bcg729_impls; *p; p++) {
            if (bcg729_impl_supported(*p))
                run(*p, &input, channels, threads, seconds);
        }
    } else {
        run(selected, &input, channels, threads, seconds);
    }

    free(input.pcm);
    return 0;
}
