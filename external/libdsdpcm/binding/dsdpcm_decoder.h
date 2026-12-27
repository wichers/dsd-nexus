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
#include <functional>

/* Calls task(0) to task(count - 1), in any order or at the same time, and returns when all are done */
using parallel_for_t = std::function<void(size_t count, const std::function<void(size_t)>& task)>;

enum class conv_type_e {
	UNKNOWN = -1,
	MULTISTAGE = 0,
	DIRECT = 1,
	USER = 2
};

class dsdpcm_decoder_t final {
	class ctx_t;
	ctx_t* ctx;
public:
	dsdpcm_decoder_t();
	~dsdpcm_decoder_t();
	double get_delay();
	int init(size_t channels, size_t framerate, size_t dsd_samplerate, size_t pcm_samplerate, conv_type_e conv_type, bool conv_fp64, double* fir_data = nullptr, size_t fir_size = 0, size_t fir_decimation = 0);
	void free();
	/* Converts whole frames. sample_t is float or double. */
	template<typename sample_t>
	size_t convert(const unsigned char* dsd_data, const size_t dsd_size, sample_t* pcm_data, const parallel_for_t& for_each_channel);
};
