/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#pragma once

#include <Server/Components/ResaAssets/resa_assets.hpp>
#include <cstdint>
#include <memory>
#include <vector>

class ICompressor
{
public:
	virtual ~ICompressor() = default;
	virtual CompressionMethod method() const = 0;
	virtual bool compress(const uint8_t* input, size_t inputSize, int level, std::vector<uint8_t>& output) const = 0;
	virtual bool decompress(const uint8_t* input, size_t inputSize, size_t expectedRawSize, std::vector<uint8_t>& output) const = 0;
};

std::unique_ptr<ICompressor> createCompressor(CompressionMethod method);
CompressionMethod parseCompressionMethod(Impl::StringView name);
Impl::StringView compressionMethodName(CompressionMethod method);
