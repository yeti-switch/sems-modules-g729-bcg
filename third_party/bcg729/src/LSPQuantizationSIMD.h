/*
 LSPQuantizationSIMD.h

 SSE4.1/AVX2 versions of the L1, L2 and L3 codebook searches of LSPQuantization().
 Bit-exact with the scalar loops:
  - SATURATE(SUB32(a, b), MAXINT16) on 16 bit inputs is a saturating 16 bit subtract
  - all products and sums are done in 32 bit wrapping arithmetic, as the scalar code
    (mullo keeps the low 32 bits), so the summation order does not change the result
  - SATURATE(x, MAXINT16) on 32 bit values is a min/max clamp
  - ties pick the lowest index, as the scalar strict '<' searches do

 This program is free software; you can redistribute it and/or
 modify it under the terms of the GNU General Public License
 as published by the Free Software Foundation; either version 2
 of the License, or (at your option) any later version.
*/
#ifndef LSPQUANTIZATIONSIMD_H
#define LSPQUANTIZATIONSIMD_H

#if (defined(__AVX2__) || defined(__SSE4_1__)) && !defined(BCG729_NO_SIMD)
#include <immintrin.h>
#include <pthread.h>

#define BCG729_SIMD_LSP_SEARCH 1

/* L1 codebook regrouped by coefficient pairs:
 * L1Pairs[p][i] holds L1[i][2p] in the low and L1[i][2p+1] in the high 16 bits */
static int32_t L1Pairs[NB_LSP_COEFF/2][L1_RANGE] __attribute__((aligned(32)));
/* L2L3 codebook transposed: L2L3T[j][i] = L2L3[i][j] */
static int32_t L2L3T[NB_LSP_COEFF][L2_RANGE] __attribute__((aligned(32)));

/* Filled on the first encoder creation, not by a constructor: this file is compiled with
 * SSE4.1/AVX2 enabled, and every variant is linked in, so a constructor would run that code
 * at load time even on CPUs where the variant is never selected. */
static pthread_once_t LSPQuantizationSIMDOnce = PTHREAD_ONCE_INIT;

static void fillLSPQuantizationSIMDTables(void)
{
	int i, j;
	for (j=0; j<NB_LSP_COEFF/2; j++) {
		for (i=0; i<L1_RANGE; i++) {
			L1Pairs[j][i] = (int32_t)((uint32_t)(uword16_t)L1[i][2*j] | ((uint32_t)(uword16_t)L1[i][2*j+1] << 16));
		}
	}
	for (j=0; j<NB_LSP_COEFF; j++) {
		for (i=0; i<L2_RANGE; i++) {
			L2L3T[j][i] = L2L3[i][j];
		}
	}
}

static inline void initLSPQuantizationSIMD(void)
{
	pthread_once(&LSPQuantizationSIMDOnce, fillLSPQuantizationSIMDTables);
}

static inline int32_t packPair(word16_t lo, word16_t hi)
{
	return (int32_t)((uint32_t)(uword16_t)lo | ((uint32_t)(uword16_t)hi << 16));
}

#ifdef __AVX2__
#define LSP_SIMD_WIDTH 8
typedef __m256i lspv_t;
#define lspv_set1(x)      _mm256_set1_epi32(x)
#define lspv_zero()       _mm256_setzero_si256()
#define lspv_load(p)      _mm256_load_si256((const __m256i *)(p))
#define lspv_store(p, v)  _mm256_store_si256((__m256i *)(p), v)
#define lspv_add(a, b)    _mm256_add_epi32(a, b)
#define lspv_sub(a, b)    _mm256_sub_epi32(a, b)
#define lspv_subs16(a, b) _mm256_subs_epi16(a, b)
#define lspv_madd16(a, b) _mm256_madd_epi16(a, b)
#define lspv_mullo(a, b)  _mm256_mullo_epi32(a, b)
#define lspv_srai(a, n)   _mm256_srai_epi32(a, n)
#define lspv_min(a, b)    _mm256_min_epi32(a, b)
#define lspv_max(a, b)    _mm256_max_epi32(a, b)
#define lspv_eqmask(a, b) _mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpeq_epi32(a, b)))
static inline __m128i lspv_hmin_to128(lspv_t v)
{
	return _mm_min_epi32(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1));
}
#else
#define LSP_SIMD_WIDTH 4
typedef __m128i lspv_t;
#define lspv_set1(x)      _mm_set1_epi32(x)
#define lspv_zero()       _mm_setzero_si128()
#define lspv_load(p)      _mm_load_si128((const __m128i *)(p))
#define lspv_store(p, v)  _mm_store_si128((__m128i *)(p), v)
#define lspv_add(a, b)    _mm_add_epi32(a, b)
#define lspv_sub(a, b)    _mm_sub_epi32(a, b)
#define lspv_subs16(a, b) _mm_subs_epi16(a, b)
#define lspv_madd16(a, b) _mm_madd_epi16(a, b)
#define lspv_mullo(a, b)  _mm_mullo_epi32(a, b)
#define lspv_srai(a, n)   _mm_srai_epi32(a, n)
#define lspv_min(a, b)    _mm_min_epi32(a, b)
#define lspv_max(a, b)    _mm_max_epi32(a, b)
#define lspv_eqmask(a, b) _mm_movemask_ps(_mm_castsi128_ps(_mm_cmpeq_epi32(a, b)))
static inline __m128i lspv_hmin_to128(lspv_t v)
{
	return v;
}
#endif

/* index of the first smallest value of sums[0..n-1], n multiple of LSP_SIMD_WIDTH, sums aligned */
static inline int firstMinIndex(const int32_t *sums, int n, lspv_t vmin)
{
	__m128i m = lspv_hmin_to128(vmin);
	lspv_t vbest;
	int i;

	m = _mm_min_epi32(m, _mm_shuffle_epi32(m, _MM_SHUFFLE(1, 0, 3, 2)));
	m = _mm_min_epi32(m, _mm_shuffle_epi32(m, _MM_SHUFFLE(2, 3, 0, 1)));
	vbest = lspv_set1(_mm_cvtsi128_si32(m));
	for (i=0; i<n; i+=LSP_SIMD_WIDTH) {
		int mask = lspv_eqmask(lspv_load(&sums[i]), vbest);
		if (mask) {
			return i + __builtin_ctz(mask);
		}
	}
	return 0; /* not reached: the minimum is always one of the sums */
}

/* index of the first L1 entry with the smallest sum of saturate16(targetVector[j] - L1[i][j])^2 */
static inline int L1CodebookSearch(const word16_t targetVector[NB_LSP_COEFF])
{
	int32_t sums[L1_RANGE] __attribute__((aligned(32)));
	lspv_t t[NB_LSP_COEFF/2];
	lspv_t vmin = lspv_set1(MAXINT32);
	int i, p;

	for (p=0; p<NB_LSP_COEFF/2; p++) {
		t[p] = lspv_set1(packPair(targetVector[2*p], targetVector[2*p+1]));
	}
	for (i=0; i<L1_RANGE; i+=LSP_SIMD_WIDTH) {
		lspv_t acc = lspv_zero();
		for (p=0; p<NB_LSP_COEFF/2; p++) {
			lspv_t d = lspv_subs16(t[p], lspv_load(&L1Pairs[p][i]));
			acc = lspv_add(acc, lspv_madd16(d, d));
		}
		lspv_store(&sums[i], acc);
		vmin = lspv_min(vmin, acc);
	}
	return firstMinIndex(sums, L1_RANGE, vmin);
}

/*
 * L2 (first = 0) or L3 (first = NB_LSP_COEFF/2) search: index of the first L2L3 entry
 * with the smallest sum over j in [first, first+5[ of d * MULT16_16_Q11(d, weights[j]) where
 * d = SATURATE(MULT16_16_Q15(targetVector[j] - L1Vector[j] - L2L3[i][j], predictorSum[j]), MAXINT16)
 */
static inline int L2L3CodebookSearch(const word16_t targetVector[NB_LSP_COEFF], const word16_t L1Vector[NB_LSP_COEFF],
	const word16_t predictorSum[NB_LSP_COEFF], const uword16_t weights[NB_LSP_COEFF], int first)
{
	int32_t sums[L2_RANGE] __attribute__((aligned(32)));
	lspv_t vmin = lspv_set1(MAXINT32);
	const lspv_t maxv = lspv_set1(MAXINT16), minv = lspv_set1(-MAXINT16-1);
	int i, j;

	for (i=0; i<L2_RANGE; i+=LSP_SIMD_WIDTH) {
		lspv_t acc = lspv_zero();
		for (j=first; j<first+NB_LSP_COEFF/2; j++) {
			lspv_t u = lspv_sub(lspv_set1((word32_t)targetVector[j] - L1Vector[j]), lspv_load(&L2L3T[j][i]));
			lspv_t d = lspv_srai(lspv_mullo(u, lspv_set1(predictorSum[j])), 15);
			lspv_t q;
			d = lspv_max(lspv_min(d, maxv), minv);
			q = lspv_srai(lspv_mullo(d, lspv_set1(weights[j])), 11);
			acc = lspv_add(acc, lspv_mullo(d, q));
		}
		lspv_store(&sums[i], acc);
		vmin = lspv_min(vmin, acc);
	}
	return firstMinIndex(sums, L2_RANGE, vmin);
}

#endif /* (__AVX2__ || __SSE4_1__) && !BCG729_NO_SIMD */
#endif /* LSPQUANTIZATIONSIMD_H */
