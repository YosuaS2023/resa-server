/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#include "compressor.hpp"

using namespace Impl;

#include <algorithm>
#include <cctype>
#include <cstring>
#include <lz4.h>
#include <lz4hc.h>
#include <zlib.h>
#include <zstd.h>

namespace
{
class NoneCompressor final : public ICompressor
{
public:
	CompressionMethod method() const override
	{
		return CompressionMethod::None;
	}

	bool compress(const uint8_t* input, size_t inputSize, int /*level*/, std::vector<uint8_t>& output) const override
	{
		output.assign(input, input + inputSize);
		return true;
	}

	bool decompress(const uint8_t* input, size_t inputSize, size_t /*expectedRawSize*/, std::vector<uint8_t>& output) const override
	{
		output.assign(input, input + inputSize);
		return true;
	}
};

class Lz4Compressor final : public ICompressor
{
public:
	CompressionMethod method() const override
	{
		return CompressionMethod::LZ4;
	}

	bool compress(const uint8_t* input, size_t inputSize, int level, std::vector<uint8_t>& output) const override
	{
		if (inputSize == 0)
		{
			output.clear();
			return true;
		}
		if (inputSize > static_cast<size_t>(LZ4_MAX_INPUT_SIZE))
		{
			return false;
		}

		const int maxDstSize = LZ4_compressBound(static_cast<int>(inputSize));
		if (maxDstSize <= 0)
		{
			return false;
		}

		output.resize(static_cast<size_t>(maxDstSize));
		const int clampedLevel = std::clamp(level, 1, 12);

		int compressedSize = 0;
		if (clampedLevel >= 3)
		{
			compressedSize = LZ4_compress_HC(
				reinterpret_cast<const char*>(input),
				reinterpret_cast<char*>(output.data()),
				static_cast<int>(inputSize),
				maxDstSize,
				clampedLevel);
		}
		else
		{
			compressedSize = LZ4_compress_default(
				reinterpret_cast<const char*>(input),
				reinterpret_cast<char*>(output.data()),
				static_cast<int>(inputSize),
				maxDstSize);
		}

		if (compressedSize <= 0)
		{
			output.clear();
			return false;
		}

		output.resize(static_cast<size_t>(compressedSize));
		return true;
	}

	bool decompress(const uint8_t* input, size_t inputSize, size_t expectedRawSize, std::vector<uint8_t>& output) const override
	{
		if (expectedRawSize == 0)
		{
			output.clear();
			return inputSize == 0;
		}
		if (inputSize > static_cast<size_t>(LZ4_MAX_INPUT_SIZE) || expectedRawSize > static_cast<size_t>(LZ4_MAX_INPUT_SIZE))
		{
			return false;
		}

		output.resize(expectedRawSize);
		const int decodedSize = LZ4_decompress_safe(
			reinterpret_cast<const char*>(input),
			reinterpret_cast<char*>(output.data()),
			static_cast<int>(inputSize),
			static_cast<int>(expectedRawSize));

		if (decodedSize < 0 || static_cast<size_t>(decodedSize) != expectedRawSize)
		{
			output.clear();
			return false;
		}
		return true;
	}
};

class ZstdCompressor final : public ICompressor
{
public:
	CompressionMethod method() const override
	{
		return CompressionMethod::Zstd;
	}

	bool compress(const uint8_t* input, size_t inputSize, int level, std::vector<uint8_t>& output) const override
	{
		if (inputSize == 0)
		{
			output.clear();
			return true;
		}

		const size_t bound = ZSTD_compressBound(inputSize);
		output.resize(bound);

		const int clampedLevel = std::clamp(level, 1, 19);
		const size_t compressedSize = ZSTD_compress(output.data(), bound, input, inputSize, clampedLevel);
		if (ZSTD_isError(compressedSize))
		{
			output.clear();
			return false;
		}

		output.resize(compressedSize);
		return true;
	}

	bool decompress(const uint8_t* input, size_t inputSize, size_t expectedRawSize, std::vector<uint8_t>& output) const override
	{
		if (expectedRawSize == 0)
		{
			output.clear();
			return inputSize == 0;
		}

		output.resize(expectedRawSize);
		const size_t decodedSize = ZSTD_decompress(output.data(), expectedRawSize, input, inputSize);
		if (ZSTD_isError(decodedSize) || decodedSize != expectedRawSize)
		{
			output.clear();
			return false;
		}
		return true;
	}
};

class GzipCompressor final : public ICompressor
{
public:
	CompressionMethod method() const override
	{
		return CompressionMethod::Gzip;
	}

	bool compress(const uint8_t* input, size_t inputSize, int level, std::vector<uint8_t>& output) const override
	{
		if (inputSize == 0)
		{
			output.clear();
			return true;
		}

		z_stream stream {};
		const int clampedLevel = std::clamp(level, 1, 9);
		if (deflateInit2(&stream, clampedLevel, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK)
		{
			return false;
		}

		stream.next_in = const_cast<Bytef*>(input);
		stream.avail_in = static_cast<uInt>(inputSize);

		const uLong bound = deflateBound(&stream, static_cast<uLong>(inputSize));
		output.resize(static_cast<size_t>(bound));

		stream.next_out = output.data();
		stream.avail_out = static_cast<uInt>(output.size());

		const int ret = deflate(&stream, Z_FINISH);
		const size_t totalOut = stream.total_out;
		deflateEnd(&stream);

		if (ret != Z_STREAM_END)
		{
			output.clear();
			return false;
		}

		output.resize(totalOut);
		return true;
	}

	bool decompress(const uint8_t* input, size_t inputSize, size_t expectedRawSize, std::vector<uint8_t>& output) const override
	{
		if (expectedRawSize == 0)
		{
			output.clear();
			return inputSize == 0;
		}

		z_stream stream {};
		if (inflateInit2(&stream, 15 + 16) != Z_OK)
		{
			return false;
		}

		output.resize(expectedRawSize);
		stream.next_in = const_cast<Bytef*>(input);
		stream.avail_in = static_cast<uInt>(inputSize);
		stream.next_out = output.data();
		stream.avail_out = static_cast<uInt>(output.size());

		const int ret = inflate(&stream, Z_FINISH);
		const size_t totalOut = stream.total_out;
		inflateEnd(&stream);

		if (ret != Z_STREAM_END || totalOut != expectedRawSize)
		{
			output.clear();
			return false;
		}
		return true;
	}
};
} // namespace

std::unique_ptr<ICompressor> createCompressor(CompressionMethod method)
{
	switch (method)
	{
	case CompressionMethod::LZ4:
		return std::make_unique<Lz4Compressor>();
	case CompressionMethod::Zstd:
		return std::make_unique<ZstdCompressor>();
	case CompressionMethod::Gzip:
		return std::make_unique<GzipCompressor>();
	case CompressionMethod::None:
	default:
		return std::make_unique<NoneCompressor>();
	}
}

CompressionMethod parseCompressionMethod(StringView name)
{
	std::string lower(name.data(), name.size());
	std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c)
		{
			return static_cast<char>(std::tolower(c));
		});

	if (lower == "lz4")
	{
		return CompressionMethod::LZ4;
	}
	if (lower == "zstd")
	{
		return CompressionMethod::Zstd;
	}
	if (lower == "gzip")
	{
		return CompressionMethod::Gzip;
	}
	return CompressionMethod::None;
}

StringView compressionMethodName(CompressionMethod method)
{
	switch (method)
	{
	case CompressionMethod::LZ4:
		return "lz4";
	case CompressionMethod::Zstd:
		return "zstd";
	case CompressionMethod::Gzip:
		return "gzip";
	case CompressionMethod::None:
	default:
		return "none";
	}
}
