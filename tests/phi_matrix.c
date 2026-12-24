/*
 * computeImpulseResponseCorrelationMatrix() (fixed codebook search, Phi matrix and its
 * scaling) of one bcg729 build against a plain 64 bit computation of the same definition,
 * on random impulse responses of every magnitude:
 *
 *   - sum of h^2 above 32 bits: upstream wrapped it, now summed on 64 bits;
 *   - Phi(0,0) in [0x3e666667, 0x3fffffff]: upstream PhiScaling wrapped below 0;
 *   - the usual scaled and unscaled cases.
 *
 * The codec itself does not reach the first case on any input found so far (the ITU
 * inputs of the test patterns and tests/data stay below), so it is checked here directly.
 *
 * usage: bcg729_phi_matrix_<variant> <variant>   (exit 77 if the CPU cannot run it)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define L_SUBFRAME 40

/* internal function of bcg729 (src/fixedCodebookSearch.c) */
void computeImpulseResponseCorrelationMatrix(int16_t impulseResponse[], int16_t correlationSignal[],
                                             int correlationSignalSign[], int32_t Phi[L_SUBFRAME][L_SUBFRAME]);

static uint32_t rng = 12345;

static int32_t random_in(int32_t limit) /* in [-limit, limit] */
{
    rng = rng * 1103515245u + 12345u;
    return (int32_t)((rng >> 8) % (uint32_t)(2 * limit + 1)) - limit;
}

static int leading_zeros_unsigned(uint32_t x)
{
    int n = 0;
    if (!x)
        return 32;
    while (!(x & 0x80000000u)) {
        n++;
        x <<= 1;
    }
    return n;
}

/* sum(m = 0..39-i) h(m)*h(m+i-j) for j <= i, on 64 bits */
static int64_t correlation(const int16_t h[], int i, int j)
{
    int64_t acc = 0;
    int m;
    for (m = 0; m <= L_SUBFRAME - 1 - i; m++)
        acc += (int64_t)h[m] * h[m + i - j];
    return acc;
}

/* scaling of the matrix, from Phi(0,0) (the sum of all h^2, halved) */
static int phi_scaling(int64_t phi00)
{
    int scaling = 0;
    if (phi00 > 0x3fffffff) {
        while (phi00 > 0x6666666 && scaling < 31) {
            phi00 >>= 1;
            scaling++;
        }
    } else if (phi00 > 0x6666666) {
        scaling = 4 - leading_zeros_unsigned(((uint32_t)phi00 << 1) + 0x3333333u);
    }
    return scaling;
}

enum { CASE_SMALL, CASE_SCALED, CASE_OLD_WRAP, CASE_WIDE, CASES };
static const char *const case_names[CASES] = { "unscaled", "scaled", "old PhiScaling wrap", "sum of h^2 over 32 bits" };

static int check(const int16_t h[], const int16_t correlationIn[], int *caseOut)
{
    int16_t hCopy[L_SUBFRAME], correlation16[L_SUBFRAME];
    int sign[L_SUBFRAME];
    static int32_t Phi[L_SUBFRAME][L_SUBFRAME];
    int64_t phi00 = correlation(h, 0, 0) >> 1;
    int scaling = phi_scaling(phi00);
    int i, j;

    *caseOut = phi00 > 0x3fffffff ? CASE_WIDE : phi00 > 0x3e666666 ? CASE_OLD_WRAP : phi00 > 0x6666666 ? CASE_SCALED : CASE_SMALL;

    memcpy(hCopy, h, sizeof(hCopy));
    memcpy(correlation16, correlationIn, sizeof(correlation16));
    memset(Phi, 0x5a, sizeof(Phi));
    computeImpulseResponseCorrelationMatrix(hCopy, correlation16, sign, Phi);

    for (i = 0; i < L_SUBFRAME; i++) {
        int expectedSign = correlationIn[i] >= 0 ? 1 : -1;
        if (sign[i] != expectedSign || correlation16[i] != (int16_t)(correlationIn[i] * expectedSign)) {
            fprintf(stderr, "sign of correlation %d: got %d (%d), expected %d\n", i, sign[i], correlation16[i], expectedSign);
            return 1;
        }
    }
    for (i = 0; i < L_SUBFRAME; i++) {
        for (j = 0; j <= i; j++) {
            int32_t expected;
            if (i == j) {
                expected = (int32_t)((correlation(h, i, i) >> 1) >> scaling);
            } else if ((i - j) % 5 == 0) {
                continue; /* same track: not computed, never read */
            } else {
                expected = (int32_t)(correlation(h, i, j) >> scaling) * sign[i] * sign[j];
            }
            if (Phi[i][j] != expected || Phi[j][i] != expected) {
                fprintf(stderr, "Phi(%d,%d) = %d, Phi(%d,%d) = %d, expected %d (Phi(0,0) %lld, scaling %d)\n", i, j,
                        Phi[i][j], j, i, Phi[j][i], expected, (long long)phi00, scaling);
                return 1;
            }
        }
    }
    return 0;
}

int main(int argc, char *argv[])
{
    static const int32_t amplitudes[] = { 300, 3000, 8000, 12000, 16000, 24000, 32767 };
    int counts[CASES] = { 0 };
    int trial, c, failed = 0;

    if (argc != 2) {
        fprintf(stderr, "usage: %s <variant>\n", argv[0]);
        return 2;
    }
#if defined(__x86_64__)
    __builtin_cpu_init();
    if ((!strcmp(argv[1], "sse42") && !__builtin_cpu_supports("x86-64-v2")) ||
        (!strcmp(argv[1], "avx2") && !__builtin_cpu_supports("x86-64-v3"))) {
        printf("variant '%s' is not supported by this CPU, skipping\n", argv[1]);
        return 77;
    }
#endif

    for (trial = 0; trial < 4000 && !failed; trial++) {
        int16_t h[L_SUBFRAME], correlationIn[L_SUBFRAME];
        int32_t amplitude = amplitudes[trial % (sizeof(amplitudes) / sizeof(amplitudes[0]))];
        int i, kind;

        for (i = 0; i < L_SUBFRAME; i++) {
            h[i] = (int16_t)random_in(amplitude);
            correlationIn[i] = (int16_t)random_in(8191);
        }
        if (trial % 4 == 3) {
            /* scale h so that Phi(0,0) lands in the range where upstream PhiScaling wrapped */
            int64_t target = 0x3e666667 + (int64_t)(rng % (0x3fffffff - 0x3e666667 + 1)), sum = correlation(h, 0, 0) >> 1;
            double factor = sum > 0 ? __builtin_sqrt((double)target / (double)sum) : 1.0;
            for (i = 0; i < L_SUBFRAME; i++) {
                double v = h[i] * factor;
                h[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            }
        }
        failed = check(h, correlationIn, &kind);
        counts[kind]++;
    }

    for (c = 0; c < CASES; c++) {
        printf("%-24s %d impulse responses\n", case_names[c], counts[c]);
        if (!counts[c]) {
            fprintf(stderr, "case '%s' not reached\n", case_names[c]);
            failed = 1;
        }
    }
    printf("%s: %s\n", argv[1], failed ? "FAILED" : "Phi identical to the 64 bit computation");
    return failed;
}
