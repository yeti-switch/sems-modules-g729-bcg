/*
 fixedCodebookSearchSIMD.h

 SSE2 computation of 4 neighbouring Phi diagonals at once for
 computeImpulseResponseCorrelationMatrix(). Bit-exact with computePhiDiagonal():
 every lane does the same 32 bit wrapping accumulation as the scalar loop.

 This program is free software; you can redistribute it and/or
 modify it under the terms of the GNU General Public License
 as published by the Free Software Foundation; either version 2
 of the License, or (at your option) any later version.
*/
#ifndef FIXEDCODEBOOKSEARCHSIMD_H
#define FIXEDCODEBOOKSEARCHSIMD_H

#if defined(__SSE2__) && !defined(BCG729_NO_SIMD)
#include <emmintrin.h>

#define BCG729_SIMD_PHI_DIAGONALS 1

/*
 * Diagonals j = 5*group+l, l in [0, 3], as computePhiDiagonal(j, ...) for each:
 *   at step k: Phi(39-k, j-k) = sign * SHR(sum(m=0..k) h(m)*h(39-j+m), PhiScaling), mirrored to Phi(j-k, 39-k)
 * For a given k the 4 lanes write 4 consecutive elements of row 39-k.
 * hReversed[n] = h(39-n), sign extended to 32 bits.
 */
static inline void computePhiDiagonalGroup(int group, const word16_t impulseResponse[], const word32_t hReversed[L_SUBFRAME],
	word32_t Phi[L_SUBFRAME][L_SUBFRAME], uint16_t PhiScaling, const word32_t signMask[L_SUBFRAME])
{
	const int base = 5*group;
	const __m128i shift = _mm_cvtsi32_si128(PhiScaling); /* at most 4: used only when the sum of h^2 fits on 32 bits */
	__m128i acc = _mm_setzero_si128();
	int32_t lanes[4];
	int k, l;

	/* steps valid for all 4 diagonals: k in [0, base] */
	for (k=0; k<=base; k++) {
		const int r = L_SUBFRAME-1-k;
		const int c = base-k; /* column of lane 0 */
		/* h(k) in the low 16 bits only: madd gives h(k)*hReversed[c+l] per lane */
		__m128i hk = _mm_set1_epi32((uword16_t)impulseResponse[k]);
		__m128i hv = _mm_loadu_si128((const __m128i *)&hReversed[c]);
		__m128i m = _mm_xor_si128(_mm_set1_epi32(signMask[r]), _mm_loadu_si128((const __m128i *)&signMask[c]));
		__m128i v;

		acc = _mm_add_epi32(acc, _mm_madd_epi16(hk, hv));
		v = _mm_sra_epi32(acc, shift);
		v = _mm_sub_epi32(_mm_xor_si128(v, m), m);
		_mm_storeu_si128((__m128i *)&Phi[r][c], v);
		_mm_storeu_si128((__m128i *)lanes, v);
		Phi[c][r] = lanes[0];
		Phi[c+1][r] = lanes[1];
		Phi[c+2][r] = lanes[2];
		Phi[c+3][r] = lanes[3];
	}

	/* the longer diagonals continue for up to 3 more steps */
	_mm_storeu_si128((__m128i *)lanes, acc);
	for (l=1; l<4; l++) {
		word32_t a = lanes[l];
		for (k=base+1; k<=base+l; k++) {
			const int r = L_SUBFRAME-1-k;
			const int c = base+l-k;
			uword32_t m = (uword32_t)(signMask[r] ^ signMask[c]);
			a = MAC16_16(a, impulseResponse[k], impulseResponse[L_SUBFRAME-1-(base+l)+k]);
			Phi[r][c] = Phi[c][r] = (word32_t)((((uword32_t)SHR(a,PhiScaling)) ^ m) - m);
		}
	}
}

#endif /* __SSE2__ */

#if defined(__SSE4_2__) && !defined(BCG729_NO_SIMD)
#include <immintrin.h>

#define BCG729_SIMD_PULSE_SEARCH 1

/*
 * The m0/m1 part of the pulse search in fixedCodebookSearch(): for the 8 m0 positions
 * i = track0+5a and the 8 m1 positions j = track1+5b, in this order, a candidate replaces
 * the best one so far when bestE*C^2 > E*bestC^2, with
 *   C = correlationM2M3 + correlationSignal[i] + correlationSignal[j] (on 16 bits)
 *   E = energyM2M3 + Phi(i,i) + Phi(i,m2) + Phi(i,m3) + Phi(j,i) + Phi(j,j) + Phi(j,m2) + Phi(j,m3)
 *       (on 32 bits, wrapping: the sum order does not change it)
 * For one i, C^2 and E of the 8 j are computed in vector lanes. When the best E and all the
 * lane E are > 0, the comparison is the exact comparison of the ratios C^2/E (C^2 >= 0, products
 * on 64 bits): the sequential loop then ends on the first lane of greatest ratio if it beats the
 * best, which a tournament finds with no serial chain, a right candidate winning only when
 * strictly greater. Otherwise (E <= 0, never seen in practice) the lanes are compared one by one
 * in the scalar order.
 */
static inline void searchM0M1Group(const word32_t c2[], const word32_t e[], int n, int i, int j,
	word32_t *bestC2, word32_t *bestE, int *m0, int *m1)
{
	int k;
	for (k=0; k<n; k++, j+=5) {
		if (MULT32_32(*bestE, c2[k]) > MULT32_32(e[k], *bestC2)) {
			*bestC2 = c2[k];
			*bestE = e[k];
			*m0 = i;
			*m1 = j;
		}
	}
}

/* one tournament round on the pairs (low, high 32 bits) of each 64 bit lane of c2, e and index:
 * the winner goes to the low 32 bits, the high one wins if c2h/eh > c2l/el (e > 0) */
static inline void tournamentRound(__m128i *c2, __m128i *e, __m128i *index)
{
	/* _mm_mul_epi32 multiplies the sign extended low 32 bits of each 64 bit lane */
	const __m128i highWins = _mm_cmpgt_epi64(_mm_mul_epi32(*e, _mm_srli_epi64(*c2, 32)), _mm_mul_epi32(_mm_srli_epi64(*e, 32), *c2));
	*c2 = _mm_blendv_epi8(*c2, _mm_srli_epi64(*c2, 32), highWins);
	*e = _mm_blendv_epi8(*e, _mm_srli_epi64(*e, 32), highWins);
	*index = _mm_blendv_epi8(*index, _mm_srli_epi64(*index, 32), highWins);
}

#ifdef __AVX2__
static inline void tournamentRound256(__m256i *c2, __m256i *e, __m256i *index)
{
	const __m256i highWins = _mm256_cmpgt_epi64(_mm256_mul_epi32(*e, _mm256_srli_epi64(*c2, 32)), _mm256_mul_epi32(_mm256_srli_epi64(*e, 32), *c2));
	*c2 = _mm256_blendv_epi8(*c2, _mm256_srli_epi64(*c2, 32), highWins);
	*e = _mm256_blendv_epi8(*e, _mm256_srli_epi64(*e, 32), highWins);
	*index = _mm256_blendv_epi8(*index, _mm256_srli_epi64(*index, 32), highWins);
}
#endif

/* lanes 0 and 2 (winners of a round) to lanes 0 and 1 */
#define PAIR_WINNERS(v) _mm_shuffle_epi32((v), _MM_SHUFFLE(3, 1, 2, 0))

/* the 8 lanes as 2 halves, each with its winner in lane 0 after 2 rounds: final round, update the best */
static inline void tournamentFinal(__m128i c2Low, __m128i eLow, __m128i indexLow, __m128i c2High, __m128i eHigh, __m128i indexHigh,
	int i, int track1, word32_t *bestC2, word32_t *bestE, int *m0, int *m1)
{
	__m128i c2 = _mm_unpacklo_epi32(c2Low, c2High);
	__m128i e = _mm_unpacklo_epi32(eLow, eHigh);
	__m128i index = _mm_unpacklo_epi32(indexLow, indexHigh);
	word32_t winnerC2, winnerE;
	tournamentRound(&c2, &e, &index);
	winnerC2 = _mm_cvtsi128_si32(c2);
	winnerE = _mm_cvtsi128_si32(e);
	if (MULT32_32(*bestE, winnerC2) > MULT32_32(winnerE, *bestC2)) {
		*bestC2 = winnerC2;
		*bestE = winnerE;
		*m0 = i;
		*m1 = track1+5*_mm_cvtsi128_si32(index);
	}
}

static inline void searchM0M1Pulses(const word16_t correlationSignal[], word32_t Phi[L_SUBFRAME][L_SUBFRAME],
	int track0, int track1, int m2, int m3, word16_t correlationM2M3, word32_t energyM2M3,
	word32_t *bestC2, word32_t *bestE, int *m0, int *m1)
{
	word32_t correlationJ[8], energyJ[8];
	word32_t c2Lanes[8], eLanes[8];
	int b, i;

	/* the terms depending on j only */
	for (b=0; b<8; b++) {
		const int j = track1+5*b;
		correlationJ[b] = correlationSignal[j];
		energyJ[b] = (word32_t)((uword32_t)Phi[j][j] + (uword32_t)Phi[j][m2] + (uword32_t)Phi[j][m3]);
	}

#ifdef __AVX2__
	{
		const __m256i vCorrelationJ = _mm256_loadu_si256((const __m256i *)correlationJ);
		const __m256i vEnergyJ = _mm256_loadu_si256((const __m256i *)energyJ);
		const __m256i low16 = _mm256_set1_epi32(0xFFFF);
		const __m256i lanes = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
		for (i=track0; i<L_SUBFRAME; i+=5) {
			const word16_t correlationI = ADD16(correlationM2M3, correlationSignal[i]);
			const word32_t energyI = (word32_t)((uword32_t)energyM2M3 + (uword32_t)Phi[i][i] + (uword32_t)Phi[i][m2] + (uword32_t)Phi[i][m3]);
			/* Phi(j,i) for the 8 j: column i from row track1, every 5 rows (scalar loads: faster than a gather) */
			const int j = track1;
			const __m256i phiJI = _mm256_setr_epi32(Phi[j][i], Phi[j+5][i], Phi[j+10][i], Phi[j+15][i],
				Phi[j+20][i], Phi[j+25][i], Phi[j+30][i], Phi[j+35][i]);
			/* C on 16 bits in the low half of each lane, 0 in the high half: madd gives C^2 */
			const __m256i c = _mm256_and_si256(_mm256_add_epi32(_mm256_set1_epi32(correlationI), vCorrelationJ), low16);
			__m256i c2 = _mm256_madd_epi16(c, c);
			__m256i e = _mm256_add_epi32(_mm256_add_epi32(_mm256_set1_epi32(energyI), vEnergyJ), phiJI);
			__m256i index = lanes;
			if (*bestE > 0 && _mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(e, _mm256_setzero_si256()))) == 0xFF) {
				tournamentRound256(&c2, &e, &index);
				c2 = _mm256_shuffle_epi32(c2, _MM_SHUFFLE(3, 1, 2, 0));
				e = _mm256_shuffle_epi32(e, _MM_SHUFFLE(3, 1, 2, 0));
				index = _mm256_shuffle_epi32(index, _MM_SHUFFLE(3, 1, 2, 0));
				tournamentRound256(&c2, &e, &index);
				tournamentFinal(_mm256_castsi256_si128(c2), _mm256_castsi256_si128(e), _mm256_castsi256_si128(index),
					_mm256_extracti128_si256(c2, 1), _mm256_extracti128_si256(e, 1), _mm256_extracti128_si256(index, 1),
					i, track1, bestC2, bestE, m0, m1);
			} else {
				_mm256_storeu_si256((__m256i *)c2Lanes, c2);
				_mm256_storeu_si256((__m256i *)eLanes, e);
				searchM0M1Group(c2Lanes, eLanes, 8, i, track1, bestC2, bestE, m0, m1);
			}
		}
	}
#else
	{
		const __m128i low16 = _mm_set1_epi32(0xFFFF);
		const __m128i vCorrelationJLow = _mm_loadu_si128((const __m128i *)&correlationJ[0]);
		const __m128i vCorrelationJHigh = _mm_loadu_si128((const __m128i *)&correlationJ[4]);
		const __m128i vEnergyJLow = _mm_loadu_si128((const __m128i *)&energyJ[0]);
		const __m128i vEnergyJHigh = _mm_loadu_si128((const __m128i *)&energyJ[4]);
		for (i=track0; i<L_SUBFRAME; i+=5) {
			const word16_t correlationI = ADD16(correlationM2M3, correlationSignal[i]);
			const word32_t energyI = (word32_t)((uword32_t)energyM2M3 + (uword32_t)Phi[i][i] + (uword32_t)Phi[i][m2] + (uword32_t)Phi[i][m3]);
			const __m128i vCorrelationI = _mm_set1_epi32(correlationI), vEnergyI = _mm_set1_epi32(energyI);
			const int j = track1;
			const __m128i cLow = _mm_and_si128(_mm_add_epi32(vCorrelationI, vCorrelationJLow), low16);
			const __m128i cHigh = _mm_and_si128(_mm_add_epi32(vCorrelationI, vCorrelationJHigh), low16);
			__m128i c2Low = _mm_madd_epi16(cLow, cLow), c2High = _mm_madd_epi16(cHigh, cHigh);
			__m128i eLow = _mm_add_epi32(_mm_add_epi32(vEnergyI, vEnergyJLow),
				_mm_setr_epi32(Phi[j][i], Phi[j+5][i], Phi[j+10][i], Phi[j+15][i]));
			__m128i eHigh = _mm_add_epi32(_mm_add_epi32(vEnergyI, vEnergyJHigh),
				_mm_setr_epi32(Phi[j+20][i], Phi[j+25][i], Phi[j+30][i], Phi[j+35][i]));
			__m128i indexLow = _mm_setr_epi32(0, 1, 2, 3), indexHigh = _mm_setr_epi32(4, 5, 6, 7);
			const __m128i zero = _mm_setzero_si128();
			if (*bestE > 0 && _mm_movemask_ps(_mm_castsi128_ps(_mm_and_si128(_mm_cmpgt_epi32(eLow, zero), _mm_cmpgt_epi32(eHigh, zero)))) == 0xF) {
				tournamentRound(&c2Low, &eLow, &indexLow);
				tournamentRound(&c2High, &eHigh, &indexHigh);
				c2Low = PAIR_WINNERS(c2Low); eLow = PAIR_WINNERS(eLow); indexLow = PAIR_WINNERS(indexLow);
				c2High = PAIR_WINNERS(c2High); eHigh = PAIR_WINNERS(eHigh); indexHigh = PAIR_WINNERS(indexHigh);
				tournamentRound(&c2Low, &eLow, &indexLow);
				tournamentRound(&c2High, &eHigh, &indexHigh);
				tournamentFinal(c2Low, eLow, indexLow, c2High, eHigh, indexHigh, i, track1, bestC2, bestE, m0, m1);
			} else {
				_mm_storeu_si128((__m128i *)&c2Lanes[0], c2Low);
				_mm_storeu_si128((__m128i *)&c2Lanes[4], c2High);
				_mm_storeu_si128((__m128i *)&eLanes[0], eLow);
				_mm_storeu_si128((__m128i *)&eLanes[4], eHigh);
				searchM0M1Group(c2Lanes, eLanes, 8, i, track1, bestC2, bestE, m0, m1);
			}
		}
	}
#endif
}

#endif /* __SSE4_2__ */
#endif /* FIXEDCODEBOOKSEARCHSIMD_H */
