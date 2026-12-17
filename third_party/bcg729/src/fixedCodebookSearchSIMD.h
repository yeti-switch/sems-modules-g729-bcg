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
	const __m128i shift = _mm_cvtsi32_si128(PhiScaling & 31); /* as the scalar SHR on x86 when PhiScaling wrapped below 0 */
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
#endif /* FIXEDCODEBOOKSEARCHSIMD_H */
