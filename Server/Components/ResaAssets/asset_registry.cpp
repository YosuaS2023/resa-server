/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#include "asset_registry.hpp"

using namespace Impl;

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <ghc/filesystem.hpp>
#include <openssl/evp.h>

namespace fs = ghc::filesystem;

namespace
{
String toLowerAscii(StringView sv)
{
	String out(sv.data(), sv.size());
	std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c)
		{
			return static_cast<char>(std::tolower(c));
		});
	return out;
}

String normalizeSlashes(String s)
{
	std::replace(s.begin(), s.end(), '\\', '/');
	return s;
}

bool isSubPath(const fs::path& baseCanonical, const fs::path& targetCanonical)
{
	auto baseIt = baseCanonical.begin();
	auto targetIt = targetCanonical.begin();
	for (; baseIt != baseCanonical.end(); ++baseIt, ++targetIt)
	{
		if (targetIt == targetCanonical.end() || *baseIt != *targetIt)
		{
			return false;
		}
	}
	return true;
}

bool matchGlobImpl(const char* pattern, const char* text)
{
	while (*pattern != '\0')
	{
		if (pattern[0] == '*' && pattern[1] == '*')
		{
			pattern += 2;
			if (*pattern == '/')
			{
				++pattern;
			}
			if (*pattern == '\0')
			{
				return true;
			}
			for (const char* p = text; *p != '\0'; ++p)
			{
				if (matchGlobImpl(pattern, p))
				{
					return true;
				}
			}
			return matchGlobImpl(pattern, text + std::strlen(text));
		}
		if (*pattern == '*')
		{
			++pattern;
			while (*text != '\0' && *text != '/')
			{
				if (matchGlobImpl(pattern, text))
				{
					return true;
				}
				++text;
			}
			return matchGlobImpl(pattern, text);
		}
		if (*pattern == '?')
		{
			if (*text == '\0' || *text == '/')
			{
				return false;
			}
			++pattern;
			++text;
			continue;
		}
		if (*pattern != *text)
		{
			return false;
		}
		++pattern;
		++text;
	}
	return *text == '\0';
}

bool matchGlob(const String& pattern, const String& relativePath)
{
	const String normPat = normalizeSlashes(pattern);
	const String normPath = normalizeSlashes(relativePath);
	return matchGlobImpl(normPat.c_str(), normPath.c_str());
}
} // namespace

String AssetRegistry::computeSha256Hex(const uint8_t* data, size_t size)
{
	EVP_MD_CTX* ctx = EVP_MD_CTX_new();
	if (!ctx)
	{
		return "";
	}

	uint8_t digest[EVP_MAX_MD_SIZE] {};
	unsigned int digestLen = 0;

	const bool ok = EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1
		&& (size == 0 || EVP_DigestUpdate(ctx, data, size) == 1)
		&& EVP_DigestFinal_ex(ctx, digest, &digestLen) == 1;

	EVP_MD_CTX_free(ctx);

	if (!ok)
	{
		return "";
	}

	static constexpr char kHex[] = "0123456789abcdef";
	String hex;
	hex.reserve(digestLen * 2);
	for (unsigned int i = 0; i < digestLen; ++i)
	{
		hex.push_back(kHex[(digest[i] >> 4) & 0x0F]);
		hex.push_back(kHex[digest[i] & 0x0F]);
	}
	return hex;
}

bool AssetRegistry::readFileBytes(const String& path, std::vector<uint8_t>& out)
{
	std::ifstream file(path, std::ios::binary | std::ios::ate);
	if (!file.is_open())
	{
		return false;
	}

	const std::streamsize size = file.tellg();
	if (size < 0)
	{
		return false;
	}

	out.resize(static_cast<size_t>(size));
	file.seekg(0, std::ios::beg);
	if (size > 0 && !file.read(reinterpret_cast<char*>(out.data()), size))
	{
		out.clear();
		return false;
	}
	return true;
}

bool AssetRegistry::writeFileAtomic(const String& path, const uint8_t* data, size_t size)
{
	std::error_code ec;
	const fs::path targetPath(path);
	if (targetPath.has_parent_path())
	{
		fs::create_directories(targetPath.parent_path(), ec);
		if (ec)
		{
			return false;
		}
	}

	const fs::path tmpPath(path + ".tmp");
	{
		std::ofstream out(tmpPath.string(), std::ios::binary | std::ios::trunc);
		if (!out.is_open())
		{
			return false;
		}
		if (size > 0)
		{
			out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
		}
		out.flush();
		if (!out.good())
		{
			return false;
		}
	}

	fs::rename(tmpPath, targetPath, ec);
	if (ec)
	{
		fs::remove(tmpPath, ec);
		return false;
	}
	return true;
}

void AssetRegistry::configure(
	ILogger* logger,
	String cacheDir,
	CompressionMethod defaultCompression,
	int defaultLevel,
	size_t minCompressSize,
	std::vector<String> allowedExtensions,
	std::vector<String> skipExtensions)
{
	std::unique_lock lock(mutex_);
	logger_ = logger;
	cacheDir_ = std::move(cacheDir);
	defaultCompression_ = defaultCompression;
	defaultLevel_ = defaultLevel;
	minCompressSize_ = minCompressSize;

	allowedExtensions_.clear();
	for (const auto& ext : allowedExtensions)
	{
		allowedExtensions_.insert(toLowerAscii(ext));
	}

	skipExtensions_.clear();
	for (const auto& ext : skipExtensions)
	{
		skipExtensions_.insert(toLowerAscii(ext));
	}

	std::error_code ec;
	fs::create_directories(cacheDir_, ec);
	if (ec && logger_)
	{
		logger_->logLn(LogLevel::Error, "[resa_assets] Failed to create cache directory '%s': %s",
			cacheDir_.c_str(), ec.message().c_str());
	}
}

bool AssetRegistry::isAllowedExtension(StringView ext) const
{
	if (allowedExtensions_.empty())
	{
		return true;
	}
	return allowedExtensions_.find(toLowerAscii(ext)) != allowedExtensions_.end();
}

bool AssetRegistry::isSkipExtension(StringView ext) const
{
	return skipExtensions_.find(toLowerAscii(ext)) != skipExtensions_.end();
}

bool AssetRegistry::processFile(
	const String& resourceName,
	const String& relativePath,
	const String& canonicalSource,
	CompressionMethod algo,
	int level,
	AssetEntry& outEntry)
{
	std::vector<uint8_t> rawBytes;
	if (!readFileBytes(canonicalSource, rawBytes))
	{
		if (logger_)
		{
			logger_->logLn(LogLevel::Error, "[resa_assets] Failed to read asset '%s'", canonicalSource.c_str());
		}
		return false;
	}

	const String rawHash = computeSha256Hex(rawBytes.data(), rawBytes.size());
	if (rawHash.empty())
	{
		return false;
	}
	const uint64_t rawSize = static_cast<uint64_t>(rawBytes.size());

	const fs::path srcPath(canonicalSource);
	const String ext = toLowerAscii(srcPath.extension().string());

	CompressionMethod effectiveAlgo = algo;
	if (rawBytes.size() < minCompressSize_ || isSkipExtension(ext))
	{
		effectiveAlgo = CompressionMethod::None;
	}

	const String algoName(compressionMethodName(effectiveAlgo).data(), compressionMethodName(effectiveAlgo).size());
	const String targetCachePath = (fs::path(cacheDir_) / (rawHash + "." + algoName)).string();
	const String noneCachePath = (fs::path(cacheDir_) / (rawHash + ".none")).string();

	std::vector<uint8_t> packedBytes;
	String finalCachePath = targetCachePath;

	if (fs::exists(targetCachePath) && readFileBytes(targetCachePath, packedBytes))
	{
		// Cache hit for requested algorithm.
	}
	else if (effectiveAlgo != CompressionMethod::None)
	{
		auto compressor = createCompressor(effectiveAlgo);
		std::vector<uint8_t> compressed;
		if (compressor && compressor->compress(rawBytes.data(), rawBytes.size(), level, compressed)
			&& compressed.size() < (rawBytes.size() * 95) / 100)
		{
			packedBytes = std::move(compressed);
			writeFileAtomic(targetCachePath, packedBytes.data(), packedBytes.size());
		}
		else
		{
			// Auto-skip heuristic: compressed output >= 95% of original size (or compression failed).
			effectiveAlgo = CompressionMethod::None;
			finalCachePath = noneCachePath;
			packedBytes = std::move(rawBytes);
			if (!fs::exists(finalCachePath))
			{
				writeFileAtomic(finalCachePath, packedBytes.data(), packedBytes.size());
			}
		}
	}
	else
	{
		finalCachePath = noneCachePath;
		packedBytes = std::move(rawBytes);
		if (!fs::exists(finalCachePath))
		{
			writeFileAtomic(finalCachePath, packedBytes.data(), packedBytes.size());
		}
	}

	const String packedHash = computeSha256Hex(packedBytes.data(), packedBytes.size());
	if (packedHash.empty())
	{
		return false;
	}

	outEntry.virtualPath = resourceName + "/" + normalizeSlashes(relativePath);
	outEntry.resourceName = resourceName;
	outEntry.extension = ext;
	outEntry.sourcePath = canonicalSource;
	outEntry.cachePath = finalCachePath;
	outEntry.rawHash = rawHash;
	outEntry.packedHash = packedHash;
	outEntry.rawSize = rawSize;
	outEntry.packedSize = static_cast<uint64_t>(packedBytes.size());
	outEntry.compression = effectiveAlgo;
	return true;
}

bool AssetRegistry::registerResource(
	StringView resourceName,
	StringView basePath,
	Span<const StringView> patterns,
	CompressionMethod algo,
	int level,
	ResourceDelta* outDelta)
{
	const String resName(resourceName.data(), resourceName.size());
	const String baseStr(basePath.data(), basePath.size());

	std::error_code ec;
	const fs::path canonicalBase = fs::weakly_canonical(fs::path(baseStr), ec);
	if (ec || !fs::exists(canonicalBase) || !fs::is_directory(canonicalBase))
	{
		if (logger_)
		{
			logger_->logLn(LogLevel::Error, "[resa_assets] Invalid resource basePath '%s' for '%s'",
				baseStr.c_str(), resName.c_str());
		}
		return false;
	}

	std::vector<String> patternList;
	patternList.reserve(patterns.size());
	for (StringView p : patterns)
	{
		patternList.emplace_back(p.data(), p.size());
	}

	// Collect candidate files under basePath matching patterns, rejecting path traversal & disallowed extensions.
	std::vector<std::pair<String, String>> matchedFiles; // (relativePath, canonicalSource)
	std::unordered_set<String> seenRelPaths;

	for (fs::recursive_directory_iterator it(canonicalBase, ec), end; it != end && !ec; it.increment(ec))
	{
		if (!it->is_regular_file(ec))
		{
			continue;
		}

		const fs::path canonicalFile = fs::weakly_canonical(it->path(), ec);
		if (ec || !isSubPath(canonicalBase, canonicalFile))
		{
			if (logger_)
			{
				logger_->logLn(LogLevel::Warning, "[resa_assets] Rejected path traversal candidate '%s'",
					it->path().string().c_str());
			}
			continue;
		}

		const String ext = toLowerAscii(canonicalFile.extension().string());
		if (!isAllowedExtension(ext))
		{
			continue;
		}

		const String relPath = normalizeSlashes(fs::relative(canonicalFile, canonicalBase, ec).string());
		if (ec || relPath.empty() || relPath.rfind("..", 0) == 0)
		{
			continue;
		}

		bool matched = false;
		for (const auto& pat : patternList)
		{
			if (matchGlob(pat, relPath))
			{
				matched = true;
				break;
			}
		}

		if (matched && seenRelPaths.insert(relPath).second)
		{
			matchedFiles.emplace_back(relPath, canonicalFile.string());
		}
	}

	std::sort(matchedFiles.begin(), matchedFiles.end(), [](const auto& a, const auto& b)
		{
			return a.first < b.first;
		});

	const CompressionMethod effectiveAlgo = (algo == CompressionMethod::None && level < 0)
		? defaultCompression_
		: algo;
	const int effectiveLevel = level > 0 ? level : defaultLevel_;

	std::vector<AssetEntry> newEntries;
	newEntries.reserve(matchedFiles.size());
	for (const auto& [relPath, canonicalSrc] : matchedFiles)
	{
		AssetEntry entry;
		if (processFile(resName, relPath, canonicalSrc, effectiveAlgo, effectiveLevel, entry))
		{
			newEntries.push_back(std::move(entry));
		}
	}

	std::unique_lock lock(mutex_);

	if (outDelta)
	{
		outDelta->addedOrModified.clear();
		outDelta->removed.clear();

		std::unordered_map<String, String> oldHashes;
		if (auto oldIt = resources_.find(resName); oldIt != resources_.end())
		{
			for (const auto& oldEntry : oldIt->second)
			{
				oldHashes.emplace(oldEntry.virtualPath, oldEntry.rawHash);
			}
		}

		std::unordered_set<String> newPaths;
		for (const auto& entry : newEntries)
		{
			newPaths.insert(entry.virtualPath);
			auto oldIt = oldHashes.find(entry.virtualPath);
			if (oldIt == oldHashes.end() || oldIt->second != entry.rawHash)
			{
				outDelta->addedOrModified.push_back(entry.virtualPath);
			}
		}

		for (const auto& [oldPath, _] : oldHashes)
		{
			if (newPaths.find(oldPath) == newPaths.end())
			{
				outDelta->removed.push_back(oldPath);
			}
		}
	}

	resources_[resName] = std::move(newEntries);
	rebuildManifestLocked();
	return true;
}

bool AssetRegistry::unregisterResource(StringView resourceName, ResourceDelta* outDelta)
{
	const String resName(resourceName.data(), resourceName.size());
	std::unique_lock lock(mutex_);

	auto it = resources_.find(resName);
	if (it == resources_.end())
	{
		return false;
	}

	if (outDelta)
	{
		outDelta->addedOrModified.clear();
		outDelta->removed.clear();
		for (const auto& entry : it->second)
		{
			outDelta->removed.push_back(entry.virtualPath);
		}
	}

	resources_.erase(it);
	rebuildManifestLocked();
	return true;
}

bool AssetRegistry::registerModel(StringView resourceName, const ResaModelDef& model)
{
	if (model.id <= 0 || model.meshPath.empty())
	{
		return false;
	}

	const String resName(resourceName.data(), resourceName.size());
	RegisteredModel entry;
	entry.id = model.id;
	entry.baseId = model.baseId;
	entry.type = model.type;
	entry.resourceName = resName;
	entry.meshPath = normalizeSlashes(String(model.meshPath.data(), model.meshPath.size()));
	entry.txdPath = normalizeSlashes(String(model.txdPath.data(), model.txdPath.size()));

	std::unique_lock lock(mutex_);
	auto& list = resourceModels_[resName];
	auto existing = std::find_if(list.begin(), list.end(), [&](const RegisteredModel& m)
		{
			return m.id == entry.id;
		});
	if (existing != list.end())
	{
		*existing = std::move(entry);
	}
	else
	{
		list.push_back(std::move(entry));
	}

	rebuildManifestLocked();
	return true;
}

bool AssetRegistry::unregisterResourceModels(StringView resourceName)
{
	const String resName(resourceName.data(), resourceName.size());
	std::unique_lock lock(mutex_);
	auto it = resourceModels_.find(resName);
	if (it == resourceModels_.end())
	{
		return false;
	}
	resourceModels_.erase(it);
	rebuildManifestLocked();
	return true;
}

bool AssetRegistry::registerAnimation(StringView resourceName, const ResaAnimationDef& anim)
{
	if (anim.filePath.empty())
	{
		return false;
	}

	const String resName(resourceName.data(), resourceName.size());
	RegisteredAnimation entry;
	entry.resourceName = resName;
	entry.lib = String(anim.lib.data(), anim.lib.size());
	entry.filePath = normalizeSlashes(String(anim.filePath.data(), anim.filePath.size()));

	std::unique_lock lock(mutex_);
	auto& list = resourceAnimations_[resName];
	auto existing = std::find_if(list.begin(), list.end(), [&](const RegisteredAnimation& a)
		{
			return a.filePath == entry.filePath;
		});
	if (existing != list.end())
	{
		*existing = std::move(entry);
	}
	else
	{
		list.push_back(std::move(entry));
	}

	rebuildManifestLocked();
	return true;
}

bool AssetRegistry::unregisterResourceAnimations(StringView resourceName)
{
	const String resName(resourceName.data(), resourceName.size());
	std::unique_lock lock(mutex_);
	auto it = resourceAnimations_.find(resName);
	if (it == resourceAnimations_.end())
	{
		return false;
	}
	resourceAnimations_.erase(it);
	rebuildManifestLocked();
	return true;
}

void AssetRegistry::rebuildManifestLocked()
{
	byRawHash_.clear();
	byVirtualPath_.clear();

	std::vector<const AssetEntry*> allEntries;
	for (const auto& [_, entries] : resources_)
	{
		for (const auto& entry : entries)
		{
			allEntries.push_back(&entry);
			byRawHash_[entry.rawHash] = entry;
			byVirtualPath_[entry.virtualPath] = entry;
		}
	}

	std::sort(allEntries.begin(), allEntries.end(), [](const AssetEntry* a, const AssetEntry* b)
		{
			return a->virtualPath < b->virtualPath;
		});

	String canonicalManifestStr;
	nlohmann::json assetsJson = nlohmann::json::array();
	uint64_t totalPacked = 0;

	for (const AssetEntry* entry : allEntries)
	{
		totalPacked += entry->packedSize;
		canonicalManifestStr += entry->virtualPath;
		canonicalManifestStr.push_back('|');
		canonicalManifestStr += entry->rawHash;
		canonicalManifestStr.push_back('|');
		canonicalManifestStr += entry->packedHash;
		canonicalManifestStr.push_back('|');
		canonicalManifestStr += std::to_string(static_cast<uint8_t>(entry->compression));
		canonicalManifestStr.push_back('\n');

		assetsJson.push_back({
			{ "virtual_path", entry->virtualPath },
			{ "resource", entry->resourceName },
			{ "ext", entry->extension },
			{ "raw_hash", entry->rawHash },
			{ "packed_hash", entry->packedHash },
			{ "raw_size", entry->rawSize },
			{ "packed_size", entry->packedSize },
			{ "compression", static_cast<uint8_t>(entry->compression) },
		});
	}

	std::vector<const RegisteredModel*> allModels;
	for (const auto& [_, models] : resourceModels_)
	{
		for (const auto& m : models)
		{
			allModels.push_back(&m);
		}
	}
	std::sort(allModels.begin(), allModels.end(), [](const RegisteredModel* a, const RegisteredModel* b)
		{
			return a->id < b->id;
		});

	nlohmann::json modelsJson = nlohmann::json::array();
	for (const RegisteredModel* m : allModels)
	{
		canonicalManifestStr += "model|" + std::to_string(m->id) + "|" + std::to_string(static_cast<uint8_t>(m->type))
			+ "|" + m->meshPath + "|" + m->txdPath + "\n";
		modelsJson.push_back({
			{ "id", m->id },
			{ "base_id", m->baseId },
			{ "type", static_cast<uint8_t>(m->type) },
			{ "resource", m->resourceName },
			{ "mesh", m->meshPath },
			{ "txd", m->txdPath },
		});
	}

	std::vector<const RegisteredAnimation*> allAnims;
	for (const auto& [_, anims] : resourceAnimations_)
	{
		for (const auto& a : anims)
		{
			allAnims.push_back(&a);
		}
	}
	std::sort(allAnims.begin(), allAnims.end(), [](const RegisteredAnimation* a, const RegisteredAnimation* b)
		{
			return a->filePath < b->filePath;
		});

	nlohmann::json animationsJson = nlohmann::json::array();
	for (const RegisteredAnimation* a : allAnims)
	{
		canonicalManifestStr += "anim|" + a->lib + "|" + a->filePath + "\n";
		animationsJson.push_back({
			{ "resource", a->resourceName },
			{ "lib", a->lib },
			{ "file", a->filePath },
		});
	}

	manifestHash_ = computeSha256Hex(
		reinterpret_cast<const uint8_t*>(canonicalManifestStr.data()),
		canonicalManifestStr.size());
	totalFiles_ = static_cast<uint32_t>(allEntries.size());
	totalPackedBytes_ = totalPacked;

	nlohmann::json root = {
		{ "manifest_hash", manifestHash_ },
		{ "total_files", totalFiles_ },
		{ "total_packed_bytes", totalPackedBytes_ },
		{ "assets", std::move(assetsJson) },
		{ "models", std::move(modelsJson) },
		{ "animations", std::move(animationsJson) },
	};
	manifestJson_ = root.dump();
	if (!cacheDir_.empty())
	{
		const String manifestPath = (fs::path(cacheDir_) / "manifest").string();
		writeFileAtomic(manifestPath, reinterpret_cast<const uint8_t*>(manifestJson_.data()), manifestJson_.size());
	}
}

bool AssetRegistry::findByRawHash(StringView rawHash, AssetEntry& out) const
{
	std::shared_lock lock(mutex_);
	auto it = byRawHash_.find(String(rawHash.data(), rawHash.size()));
	if (it == byRawHash_.end())
	{
		return false;
	}
	out = it->second;
	return true;
}

bool AssetRegistry::findByVirtualPath(StringView virtualPath, AssetEntry& out) const
{
	std::shared_lock lock(mutex_);
	auto it = byVirtualPath_.find(String(virtualPath.data(), virtualPath.size()));
	if (it == byVirtualPath_.end())
	{
		return false;
	}
	out = it->second;
	return true;
}

String AssetRegistry::getManifestHash() const
{
	std::shared_lock lock(mutex_);
	return manifestHash_;
}

String AssetRegistry::getManifestJson() const
{
	std::shared_lock lock(mutex_);
	return manifestJson_;
}

uint32_t AssetRegistry::getTotalFiles() const
{
	std::shared_lock lock(mutex_);
	return totalFiles_;
}

uint64_t AssetRegistry::getTotalPackedBytes() const
{
	std::shared_lock lock(mutex_);
	return totalPackedBytes_;
}
