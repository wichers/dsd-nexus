/*
* SACD Decoder plugin
* Copyright (c) 2011-2023 Maxim V.Anisiutkin <maxim.anisiutkin@gmail.com>
*
* This program is free software; you can redistribute it and/or
* modify it under the terms of the GNU Lesser General Public
* License as published by the Free Software Foundation; either
* version 2.1 of the License, or (at your option) any later version.
*
* This program is distributed in the hope that it will be useful,
* but WITHOUT ANY WARRANTY; without even the implied warranty of
* MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
* Lesser General Public License for more details.
*
* You should have received a copy of the GNU Lesser General Public
* License along with FFmpeg; if not, write to the Free Software
* Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
*/

#pragma once

#include <cstddef>

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#define DSDPCM_SSE2
#include <emmintrin.h>
#elif defined(__ARM_NEON) || defined(_M_ARM64)
#define DSDPCM_NEON
#include <arm_neon.h>
#endif

/* Vector of real_t. The general version is for processors without SIMD in this precision. */
template<typename real_t>
struct simd_t {
	static constexpr size_t SIZE = 2;
	real_t v[SIZE];

	static simd_t zero() {
		return { { real_t(0), real_t(0) } };
	}
	static simd_t load(const real_t* p) {
		return { { p[0], p[1] } };
	}
	simd_t add(simd_t a) const {
		return { { v[0] + a.v[0], v[1] + a.v[1] } };
	}
	simd_t add_product(simd_t a, simd_t b) const {
		return { { v[0] + a.v[0] * b.v[0], v[1] + a.v[1] * b.v[1] } };
	}
	real_t sum() const {
		return v[0] + v[1];
	}
};

#if defined(DSDPCM_SSE2)

template<>
struct simd_t<float> {
	static constexpr size_t SIZE = 4;
	__m128 v;

	static simd_t zero() {
		return { _mm_setzero_ps() };
	}
	static simd_t load(const float* p) {
		return { _mm_loadu_ps(p) };
	}
	simd_t add(simd_t a) const {
		return { _mm_add_ps(v, a.v) };
	}
	simd_t add_product(simd_t a, simd_t b) const {
		return { _mm_add_ps(v, _mm_mul_ps(a.v, b.v)) };
	}
	float sum() const {
		auto pairs = _mm_add_ps(v, _mm_movehl_ps(v, v));
		return _mm_cvtss_f32(_mm_add_ss(pairs, _mm_shuffle_ps(pairs, pairs, 1)));
	}
};

template<>
struct simd_t<double> {
	static constexpr size_t SIZE = 2;
	__m128d v;

	static simd_t zero() {
		return { _mm_setzero_pd() };
	}
	static simd_t load(const double* p) {
		return { _mm_loadu_pd(p) };
	}
	simd_t add(simd_t a) const {
		return { _mm_add_pd(v, a.v) };
	}
	simd_t add_product(simd_t a, simd_t b) const {
		return { _mm_add_pd(v, _mm_mul_pd(a.v, b.v)) };
	}
	double sum() const {
		return _mm_cvtsd_f64(_mm_add_sd(v, _mm_unpackhi_pd(v, v)));
	}
};

#elif defined(DSDPCM_NEON)

template<>
struct simd_t<float> {
	static constexpr size_t SIZE = 4;
	float32x4_t v;

	static simd_t zero() {
		return { vdupq_n_f32(0.0f) };
	}
	static simd_t load(const float* p) {
		return { vld1q_f32(p) };
	}
	simd_t add(simd_t a) const {
		return { vaddq_f32(v, a.v) };
	}
	simd_t add_product(simd_t a, simd_t b) const {
		return { vmlaq_f32(v, a.v, b.v) };
	}
	float sum() const {
		auto pairs = vadd_f32(vget_low_f32(v), vget_high_f32(v));
		return vget_lane_f32(vpadd_f32(pairs, pairs), 0);
	}
};

#if defined(__aarch64__) || defined(_M_ARM64)
template<>
struct simd_t<double> {
	static constexpr size_t SIZE = 2;
	float64x2_t v;

	static simd_t zero() {
		return { vdupq_n_f64(0.0) };
	}
	static simd_t load(const double* p) {
		return { vld1q_f64(p) };
	}
	simd_t add(simd_t a) const {
		return { vaddq_f64(v, a.v) };
	}
	simd_t add_product(simd_t a, simd_t b) const {
		return { vfmaq_f64(v, a.v, b.v) };
	}
	double sum() const {
		return vaddvq_f64(v);
	}
};
#endif

#endif

/* Sum of a[i] * b[i]. The length is a multiple of simd_t<real_t>::SIZE. */
template<typename real_t>
inline real_t dot_product(const real_t* a, const real_t* b, size_t length) {
	using simd = simd_t<real_t>;
	constexpr auto SIZE = simd::SIZE;
	/* Additions take several cycles: independent sums keep the processor busy meanwhile */
	auto sum0 = simd::zero(), sum1 = sum0, sum2 = sum0, sum3 = sum0;
	size_t i = 0;
	for (; i + 4 * SIZE <= length; i += 4 * SIZE) {
		sum0 = sum0.add_product(simd::load(a + i), simd::load(b + i));
		sum1 = sum1.add_product(simd::load(a + i + SIZE), simd::load(b + i + SIZE));
		sum2 = sum2.add_product(simd::load(a + i + 2 * SIZE), simd::load(b + i + 2 * SIZE));
		sum3 = sum3.add_product(simd::load(a + i + 3 * SIZE), simd::load(b + i + 3 * SIZE));
	}
	for (; i < length; i += SIZE) {
		sum0 = sum0.add_product(simd::load(a + i), simd::load(b + i));
	}
	return sum0.add(sum1).add(sum2.add(sum3)).sum();
}
