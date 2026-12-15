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
	Impl::String virtualPath;
	Impl::String resourceName;
	Impl::String extension;
	Impl::String sourcePath;
	Impl::String cachePath;
	Impl::String rawHash;
	Impl::String packedHash;
	uint64_t rawSize = 0;
	uint64_t packedSize = 0;
	CompressionMethod compression = CompressionMethod::None;
};

struct ResourceDelta
{
	std::vector<Impl::String> addedOrModified;
	std::vector<Impl::String> removed;
};

struct RegisteredModel
{
	int32_t id = 0;
	int32_t baseId = 0;
	ResaModelType type = ResaModelType::Skin;
	Impl::String resourceName;
	Impl::String meshPath;
	Impl::String txdPath;
};

struct RegisteredAnimation
{
	Impl::String resourceName;
	Impl::String lib;
	Impl::String filePath;
};

class AssetRegistry final
{
public:
	static Impl::String computeSha256Hex(const uint8_t* data, size_t size);
	static bool readFileBytes(const Impl::String& path, std::vector<uint8_t>& out);
	static bool writeFileAtomic(const Impl::String& path, const uint8_t* data, size_t size);

	void configure(
		ILogger* logger,
		Impl::String cacheDir,
		CompressionMethod defaultCompression,
		int defaultLevel,
		size_t minCompressSize,
		std::vector<Impl::String> allowedExtensions,
		std::vector<Impl::String> skipExtensions);

	bool registerResource(
		StringView resourceName,
		StringView basePath,
		Span<const StringView> patterns,
		CompressionMethod algo,
		int level,
		ResourceDelta* outDelta = nullptr);

	bool unregisterResource(StringView resourceName, ResourceDelta* outDelta = nullptr);

	bool registerModel(StringView resourceName, const ResaModelDef& model);
	bool unregisterResourceModels(StringView resourceName);
	bool registerAnimation(StringView resourceName, const ResaAnimationDef& anim);
	bool unregisterResourceAnimations(StringView resourceName);

	bool findByRawHash(StringView rawHash, AssetEntry& out) const;
	bool findByVirtualPath(StringView virtualPath, AssetEntry& out) const;

	Impl::String getManifestHash() const;
	Impl::String getManifestJson() const;
	uint32_t getTotalFiles() const;
	uint64_t getTotalPackedBytes() const;

private:
	bool isAllowedExtension(StringView ext) const;
	bool isSkipExtension(StringView ext) const;
	bool processFile(
		const Impl::String& resourceName,
		const Impl::String& relativePath,
		const Impl::String& canonicalSource,
		CompressionMethod algo,
		int level,
		AssetEntry& outEntry);
	void rebuildManifestLocked();

	ILogger* logger_ = nullptr;
	Impl::String cacheDir_ = "cache/assets";
	CompressionMethod defaultCompression_ = CompressionMethod::Zstd;
	int defaultLevel_ = 3;
	size_t minCompressSize_ = 1024;
	std::unordered_set<Impl::String> allowedExtensions_;
	std::unordered_set<Impl::String> skipExtensions_;

	mutable std::shared_mutex mutex_;
	std::unordered_map<Impl::String, std::vector<AssetEntry>> resources_;
	std::unordered_map<Impl::String, std::vector<RegisteredModel>> resourceModels_;
	std::unordered_map<Impl::String, std::vector<RegisteredAnimation>> resourceAnimations_;
	std::unordered_map<Impl::String, AssetEntry> byRawHash_;
	std::unordered_map<Impl::String, AssetEntry> byVirtualPath_;
	Impl::String manifestHash_;
	Impl::String manifestJson_ = R"({"manifest_hash":"","total_files":0,"total_packed_bytes":0,"assets":[]})";
	uint32_t totalFiles_ = 0;
	uint64_t totalPackedBytes_ = 0;
};
