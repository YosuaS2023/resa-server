/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#include "resa_assets_component.hpp"

#include <algorithm>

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
		if (!cdnUrl_.empty() && cdnUrl_.back() != '/')
		{
			cdnUrl_.push_back('/');
		}

		registry_.configure(
			core_,
			cacheDir_,
			parseCompressionMethod(compression_),
			compressionLevel_,
			static_cast<size_t>(std::max(0, minCompressSize_)),
			{ ".dff", ".txd", ".lua", ".rtd", ".rmesh", ".rpack", ".glb", ".gltf" },
			{ ".rpack" });

		const StringView publicAddrView = core_->getConfig().getString("network.public_addr");
		const String publicAddr(publicAddrView.data(), publicAddrView.size());
		httpServer_ = std::make_unique<HttpAssetServer>(
			core_,
			registry_,
			bindAddress_,
			port_,
			publicAddr,
			httpThreads_);

		if (cdnUrl_.empty())
		{
			httpServer_->start();
		}
		else
		{
			core_->logLn(LogLevel::Message, "[resa_assets] Using external CDN '%s'", cdnUrl_.c_str());
		}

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
	if (httpServer_)
	{
		httpServer_->stop();
		httpServer_.reset();
	}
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

String ResaAssetsComponent::getEffectiveBaseUrl() const
{
	if (!cdnUrl_.empty())
	{
		return cdnUrl_;
	}
	if (httpServer_)
	{
		return httpServer_->getBaseUrl();
	}
	return "";
}

void ResaAssetsComponent::broadcastDelta(StringView resourceName, const ResourceDelta& delta)
{
	if (!players_ || (delta.addedOrModified.empty() && delta.removed.empty()))
	{
		return;
	}

	NetCode::RPC::DeltaUpdate pkt;
	pkt.resourceName = String(resourceName.data(), resourceName.size());
	pkt.manifestHash = manifestHash_;
	pkt.addedOrModified = delta.addedOrModified;
	pkt.removed = delta.removed;

	for (IPlayer* player : players_->entries())
	{
		if (player)
		{
			PacketHelper::send(pkt, *player);
		}
	}
}

void ResaAssetsComponent::onPlayerConnect(IPlayer& player)
{
	if (!enabled_ || !httpServer_)
	{
		return;
	}

	NetCode::RPC::ManifestNotify notify;
	notify.baseUrl = getEffectiveBaseUrl();
	notify.sessionToken = httpServer_->issueSessionToken(player.getID());
	notify.manifestHash = manifestHash_;
	notify.totalFiles = registry_.getTotalFiles();
	notify.totalPackedBytes = registry_.getTotalPackedBytes();
	PacketHelper::send(notify, player);
}

void ResaAssetsComponent::onPlayerDisconnect(IPlayer& player, PeerDisconnectReason reason)
{
	if (httpServer_)
	{
		httpServer_->revokePlayer(player.getID());
	}
}

void ResaAssetsComponent::onAssetsProgress(IPlayer& player, uint32_t downloadedFiles, uint64_t downloadedBytes)
{
	eventDispatcher_.dispatch(
		&ResaAssetsEventHandler::onPlayerAssetsProgress,
		player,
		downloadedFiles,
		registry_.getTotalFiles(),
		downloadedBytes,
		registry_.getTotalPackedBytes());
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

	broadcastDelta(resourceName, delta);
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
		broadcastDelta(resourceName, delta);
	}
}

bool ResaAssetsComponent::registerModel(StringView resourceName, const ResaModelDef& model)
{
	if (!enabled_)
	{
		return false;
	}
	if (!registry_.registerModel(resourceName, model))
	{
		return false;
	}
	manifestHash_ = registry_.getManifestHash();
	if (!model.meshPath.empty())
	{
		ResourceDelta delta;
		delta.addedOrModified.emplace_back(model.meshPath.data(), model.meshPath.size());
		if (!model.txdPath.empty())
		{
			delta.addedOrModified.emplace_back(model.txdPath.data(), model.txdPath.size());
		}
		broadcastDelta(resourceName, delta);
	}
	return true;
}

void ResaAssetsComponent::unregisterResourceModels(StringView resourceName)
{
	if (!enabled_)
	{
		return;
	}
	if (registry_.unregisterResourceModels(resourceName))
	{
		manifestHash_ = registry_.getManifestHash();
	}
}

bool ResaAssetsComponent::registerAnimation(StringView resourceName, const ResaAnimationDef& anim)
{
	if (!enabled_)
	{
		return false;
	}
	if (!registry_.registerAnimation(resourceName, anim))
	{
		return false;
	}
	manifestHash_ = registry_.getManifestHash();
	if (!anim.filePath.empty())
	{
		ResourceDelta delta;
		delta.addedOrModified.emplace_back(anim.filePath.data(), anim.filePath.size());
		broadcastDelta(resourceName, delta);
	}
	return true;
}

void ResaAssetsComponent::unregisterResourceAnimations(StringView resourceName)
{
	if (!enabled_)
	{
		return;
	}
	if (registry_.unregisterResourceAnimations(resourceName))
	{
		manifestHash_ = registry_.getManifestHash();
	}
}

bool ResaAssetsComponent::pushAssetToPlayer(IPlayer& player, StringView virtualPath)
{
	if (!enabled_)
	{
		return false;
	}

	AssetEntry entry;
	if (!registry_.findByVirtualPath(virtualPath, entry))
	{
		return false;
	}

	NetCode::RPC::DeltaUpdate pkt;
	pkt.resourceName = entry.resourceName;
	pkt.manifestHash = manifestHash_;
	pkt.addedOrModified.push_back(entry.virtualPath);
	PacketHelper::send(pkt, player);
	return true;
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
