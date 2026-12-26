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

#include "dsdpcm_simd.h"
#include <algorithm>
#include <cstddef>
#include <vector>

/* Resampling filter: interpolates and decimates by whole factors */
template<typename real_t>
class pcmpcm_fir_t {
protected:
	size_t              decimation;
	size_t              interpolation;
	size_t              fir_order;
	size_t              history;		/* input samples that an output sample depends on */
	std::vector<real_t> fir_buffer;	/* the last samples of earlier calls, the input, padding */
	std::vector<real_t> phase_coefs;	/* a row for each position between two input samples */
	size_t              row_length;		/* history, padded with zeros to whole vectors */
	size_t              phase;
public:
	pcmpcm_fir_t(real_t* p_fir_coefs, size_t p_fir_length, size_t p_decimation, size_t p_interpolation = 1) {
		constexpr auto SIZE = simd_t<real_t>::SIZE;
		decimation = p_decimation;
		interpolation = p_interpolation;
		fir_order = p_fir_length - 1;
		phase = 0;
		history = (p_fir_length + interpolation - 1) / interpolation;
		row_length = (history + SIZE - 1) / SIZE * SIZE;
		fir_buffer.assign(history, real_t(0));
		phase_coefs.assign(interpolation * row_length, real_t(0));
		/* p_fir_coefs is in reverse order. A row starts with the coefficient of the oldest sample. */
		for (size_t i = 0; i < p_fir_length; i++) {
			phase_coefs[(i % interpolation) * row_length + history - 1 - i / interpolation] = p_fir_coefs[fir_order - i];
		}
	}
	double get_downsample_ratio() {
		return (double)decimation / interpolation;
	}
	double get_delay() {
		return (double)fir_order / 2 / interpolation;
	}
	/* p_pcm_samples * interpolation is a multiple of the decimation */
	size_t run(real_t* p_pcm_data, real_t* p_out_data, size_t p_pcm_samples) {
		auto out_samples = p_pcm_samples * interpolation / decimation;
		auto whole_step = decimation / interpolation;
		auto phase_step = decimation % interpolation;
		fir_buffer.resize(p_pcm_samples + row_length, real_t(0));
		std::copy_n(p_pcm_data, p_pcm_samples, fir_buffer.begin() + history);
		const real_t* window = fir_buffer.data();
		for (size_t sample = 0; sample < out_samples; sample++) {
			window += whole_step;
			phase += phase_step;
			if (phase >= interpolation) {
				phase -= interpolation;
				window++;
			}
			p_out_data[sample] = dot_product(phase_coefs.data() + phase * row_length, window, row_length);
		}
		std::copy_n(fir_buffer.begin() + p_pcm_samples, history, fir_buffer.begin());
		return out_samples;
	}
};
