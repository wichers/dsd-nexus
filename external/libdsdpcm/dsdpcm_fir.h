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

#include "dsdpcm_constants.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

/* Decimating filter from DSD to PCM, a table lookup for every 8 taps */
template<typename real_t>
class dsdpcm_fir_t {
protected:
	using ctable_t = std::array<real_t, 256>;
	size_t               decimation;	/* in bytes */
	ctable_t*            fir_ctables;
	size_t               fir_order;
	size_t               fir_length;	/* in bytes */
	std::vector<uint8_t> fir_buffer;	/* the last fir_length bytes of earlier calls, then the input */
public:
	dsdpcm_fir_t() {
		decimation = 1;
		fir_ctables = nullptr;
		fir_order = 0;
		fir_length = 0;
	}
	void init(ctable_t* p_fir_ctables, size_t p_fir_length, size_t p_decimation) {
		decimation = p_decimation / 8;
		fir_ctables = p_fir_ctables;
		fir_order = p_fir_length - 1;
		fir_length = CTABLES(p_fir_length);
		fir_buffer.assign(fir_length, DSD_SILENCE_BYTE);
	}
	double get_downsample_ratio() {
		return double(decimation) * 8;
	}
	double get_delay() {
		return double(fir_order) / 2;
	}
	/* p_dsd_samples is a multiple of the decimation, in bytes */
	size_t run(uint8_t* p_dsd_data, real_t* p_pcm_data, size_t p_dsd_samples) {
		auto pcm_samples = p_dsd_samples / decimation;
		fir_buffer.resize(fir_length + p_dsd_samples);
		std::copy_n(p_dsd_data, p_dsd_samples, fir_buffer.begin() + fir_length);
		const uint8_t* window = fir_buffer.data();
		for (size_t sample = 0; sample < pcm_samples; sample++) {
			window += decimation;
			p_pcm_data[sample] = lookup(window);
		}
		std::copy_n(fir_buffer.begin() + p_dsd_samples, fir_length, fir_buffer.begin());
		return pcm_samples;
	}
private:
	real_t lookup(const uint8_t* window) const {
		/* Independent sums, as in dot_product() */
		real_t sum0{ 0 }, sum1{ 0 }, sum2{ 0 }, sum3{ 0 };
		size_t i = 0;
		for (; i + 4 <= fir_length; i += 4) {
			sum0 += fir_ctables[i][window[i]];
			sum1 += fir_ctables[i + 1][window[i + 1]];
			sum2 += fir_ctables[i + 2][window[i + 2]];
			sum3 += fir_ctables[i + 3][window[i + 3]];
		}
		for (; i < fir_length; i++) {
			sum0 += fir_ctables[i][window[i]];
		}
		return (sum0 + sum1) + (sum2 + sum3);
	}
};
