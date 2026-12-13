/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#pragma once

#include "compressor.hpp"
#include <Server/Components/ResaAssets/resa_assets.hpp>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <shared_mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct AssetEntry
{
	String virtualPath;
	String resourceName;
	String extension;
	String sourcePath;
	String cachePath;
	String rawHash;
	String packedHash;
	uint64_t rawSize = 0;
	uint64_t packedSize = 0;
	CompressionMethod compression = CompressionMethod::None;
};

struct ResourceDelta
{
	std::vector<String> addedOrModified;
	std::vector<String> removed;
};

class AssetRegistry final
{
public:
	static String computeSha256Hex(const uint8_t* data, size_t size);
	static bool readFileBytes(const String& path, std::vector<uint8_t>& out);
	static bool writeFileAtomic(const String& path, const uint8_t* data, size_t size);

	void configure(
		ILogger* logger,
		String cacheDir,
		CompressionMethod defaultCompression,
		int defaultLevel,
		size_t minCompressSize,
		std::vector<String> allowedExtensions,
		std::vector<String> skipExtensions);

	bool registerResource(
		StringView resourceName,
		StringView basePath,
		Span<const StringView> patterns,
		CompressionMethod algo,
		int level,
		ResourceDelta* outDelta = nullptr);

	bool unregisterResource(StringView resourceName, ResourceDelta* outDelta = nullptr);

	bool findByRawHash(StringView rawHash, AssetEntry& out) const;
	bool findByVirtualPath(StringView virtualPath, AssetEntry& out) const;

	String getManifestHash() const;
	String getManifestJson() const;
	uint32_t getTotalFiles() const;
	uint64_t getTotalPackedBytes() const;

private:
	bool isAllowedExtension(StringView ext) const;
	bool isSkipExtension(StringView ext) const;
	bool processFile(
		const String& resourceName,
		const String& relativePath,
		const String& canonicalSource,
		CompressionMethod algo,
		int level,
		AssetEntry& outEntry);
	void rebuildManifestLocked();

	ILogger* logger_ = nullptr;
	String cacheDir_ = "cache/assets";
	CompressionMethod defaultCompression_ = CompressionMethod::Zstd;
	int defaultLevel_ = 3;
	size_t minCompressSize_ = 1024;
	std::unordered_set<String> allowedExtensions_;
	std::unordered_set<String> skipExtensions_;

	mutable std::shared_mutex mutex_;
	std::unordered_map<String, std::vector<AssetEntry>> resources_;
	std::unordered_map<String, AssetEntry> byRawHash_;
	std::unordered_map<String, AssetEntry> byVirtualPath_;
	String manifestHash_;
	String manifestJson_ = R"({"manifest_hash":"","total_files":0,"total_packed_bytes":0,"assets":[]})";
	uint32_t totalFiles_ = 0;
	uint64_t totalPackedBytes_ = 0;
};
