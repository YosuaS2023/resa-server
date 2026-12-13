/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#include "resa_assets_component.hpp"

void ResaAssetsComponent::provideConfiguration(ILogger& logger, IEarlyConfig& config, bool defaults)
{
	if (defaults)
	{
		config.setBool("resa_assets.enable", enabled_);
		config.setInt("resa_assets.port", port_);
		config.setString("resa_assets.bind", bindAddress_);
		config.setString("resa_assets.cdn_url", cdnUrl_);
		config.setInt("resa_assets.http_threads", httpThreads_);
		config.setString("resa_assets.cache_dir", cacheDir_);
		config.setString("resa_assets.compression", compression_);
		config.setInt("resa_assets.compression_level", compressionLevel_);
		config.setInt("resa_assets.min_compress_size", minCompressSize_);
	}
	else
	{
		if (config.getType("resa_assets.enable") == ConfigOptionType_None)
		{
			config.setBool("resa_assets.enable", enabled_);
		}
		if (config.getType("resa_assets.port") == ConfigOptionType_None)
		{
			config.setInt("resa_assets.port", port_);
		}
		if (config.getType("resa_assets.bind") == ConfigOptionType_None)
		{
			config.setString("resa_assets.bind", bindAddress_);
		}
		if (config.getType("resa_assets.cdn_url") == ConfigOptionType_None)
		{
			config.setString("resa_assets.cdn_url", cdnUrl_);
		}
		if (config.getType("resa_assets.http_threads") == ConfigOptionType_None)
		{
			config.setInt("resa_assets.http_threads", httpThreads_);
		}
		if (config.getType("resa_assets.cache_dir") == ConfigOptionType_None)
		{
			config.setString("resa_assets.cache_dir", cacheDir_);
		}
		if (config.getType("resa_assets.compression") == ConfigOptionType_None)
		{
			config.setString("resa_assets.compression", compression_);
		}
		if (config.getType("resa_assets.compression_level") == ConfigOptionType_None)
		{
			config.setInt("resa_assets.compression_level", compressionLevel_);
		}
		if (config.getType("resa_assets.min_compress_size") == ConfigOptionType_None)
		{
			config.setInt("resa_assets.min_compress_size", minCompressSize_);
		}
	}
}

void ResaAssetsComponent::onLoad(ICore* core)
{
	core_ = core;
	players_ = &core->getPlayers();
	players_->getPlayerConnectDispatcher().addEventHandler(this);

	enabled_ = *core_->getConfig().getBool("resa_assets.enable");
	port_ = static_cast<uint16_t>(*core_->getConfig().getInt("resa_assets.port"));
	bindAddress_ = String(core_->getConfig().getString("resa_assets.bind"));
	cdnUrl_ = String(core_->getConfig().getString("resa_assets.cdn_url"));
	httpThreads_ = *core_->getConfig().getInt("resa_assets.http_threads");
	cacheDir_ = String(core_->getConfig().getString("resa_assets.cache_dir"));
	compression_ = String(core_->getConfig().getString("resa_assets.compression"));
	compressionLevel_ = *core_->getConfig().getInt("resa_assets.compression_level");
	minCompressSize_ = *core_->getConfig().getInt("resa_assets.min_compress_size");

	NetCode::RPC::AssetsProgress::addEventHandler(*core_, &progressHandler_);
	NetCode::RPC::AssetsReady::addEventHandler(*core_, &readyHandler_);

	if (enabled_)
	{
		registry_.configure(
			core_,
			cacheDir_,
			parseCompressionMethod(compression_),
			compressionLevel_,
			static_cast<size_t>(std::max(0, minCompressSize_)),
			{ ".dff", ".txd", ".lua", ".rtd", ".rmesh", ".rpack" },
			{ ".rpack" });

		core_->logLn(LogLevel::Message, "[resa_assets] Component loaded (port=%u, compression=%.*s, level=%d, cache=%.*s)",
			port_, PRINT_VIEW(compression_), compressionLevel_, PRINT_VIEW(cacheDir_));
	}
}

void ResaAssetsComponent::onInit(IComponentList* components)
{
}

void ResaAssetsComponent::onFree(IComponent* component)
{
}

void ResaAssetsComponent::free()
{
	if (core_)
	{
		NetCode::RPC::AssetsProgress::removeEventHandler(*core_, &progressHandler_);
		NetCode::RPC::AssetsReady::removeEventHandler(*core_, &readyHandler_);
	}
	if (players_)
	{
		players_->getPlayerConnectDispatcher().removeEventHandler(this);
	}
	delete this;
}

void ResaAssetsComponent::reset()
{
}

void ResaAssetsComponent::onPlayerConnect(IPlayer& player)
{
}

void ResaAssetsComponent::onPlayerDisconnect(IPlayer& player, PeerDisconnectReason reason)
{
}

void ResaAssetsComponent::onAssetsProgress(IPlayer& player, uint32_t downloadedFiles, uint64_t downloadedBytes)
{
	eventDispatcher_.dispatch(&ResaAssetsEventHandler::onPlayerAssetsProgress, player, downloadedFiles, 0u, downloadedBytes, 0ull);
}

void ResaAssetsComponent::onAssetsReady(IPlayer& player, StringView manifestHash)
{
	eventDispatcher_.dispatch(&ResaAssetsEventHandler::onPlayerAssetsReady, player, manifestHash);
}

bool ResaAssetsComponent::registerResourceAssets(
	StringView resourceName,
	StringView basePath,
	Span<const StringView> patterns,
	CompressionMethod algo,
	int level)
{
	if (!enabled_)
	{
		return false;
	}

	ResourceDelta delta;
	if (!registry_.registerResource(resourceName, basePath, patterns, algo, level, &delta))
	{
		return false;
	}

	manifestHash_ = registry_.getManifestHash();
	if (core_)
	{
		core_->logLn(LogLevel::Message, "[resa_assets] Indexed resource '%.*s' (total_files=%u, packed_bytes=%llu, manifest=%s)",
			PRINT_VIEW(resourceName),
			registry_.getTotalFiles(),
			static_cast<unsigned long long>(registry_.getTotalPackedBytes()),
			manifestHash_.c_str());
	}
	return true;
}

void ResaAssetsComponent::unregisterResourceAssets(StringView resourceName)
{
	if (!enabled_)
	{
		return;
	}

	ResourceDelta delta;
	if (registry_.unregisterResource(resourceName, &delta))
	{
		manifestHash_ = registry_.getManifestHash();
	}
}

bool ResaAssetsComponent::pushAssetToPlayer(IPlayer& player, StringView virtualPath)
{
	return false;
}

StringView ResaAssetsComponent::getManifestHash() const
{
	return manifestHash_;
}

IEventDispatcher<ResaAssetsEventHandler>& ResaAssetsComponent::getEventDispatcher()
{
	return eventDispatcher_;
}

COMPONENT_ENTRY_POINT()
{
	return new ResaAssetsComponent();
}
