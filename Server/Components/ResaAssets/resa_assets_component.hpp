/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#pragma once

#include "asset_registry.hpp"
#include "http_server.hpp"
#include <Server/Components/ResaAssets/resa_assets.hpp>
#include <Impl/events_impl.hpp>
#include <memory>
#include <netcode.hpp>
#include <sdk.hpp>

class ResaAssetsComponent final
	: public IResaAssetsComponent
	, public PlayerConnectEventHandler
{
private:
	ICore* core_ = nullptr;
	IPlayerPool* players_ = nullptr;

	DefaultEventDispatcher<ResaAssetsEventHandler> eventDispatcher_;

	bool enabled_ = true;
	uint16_t port_ = 7778;
	String bindAddress_ = "0.0.0.0";
	String cdnUrl_;
	int httpThreads_ = 4;
	String cacheDir_ = "cache/assets";
	String compression_ = "zstd";
	int compressionLevel_ = 3;
	int minCompressSize_ = 1024;
	String manifestHash_;
	AssetRegistry registry_;
	std::unique_ptr<HttpAssetServer> httpServer_;

	String getEffectiveBaseUrl() const;
	void broadcastDelta(StringView resourceName, const ResourceDelta& delta);

	struct AssetsProgressHandler : public SingleNetworkInEventHandler
	{
		ResaAssetsComponent& self;

		explicit AssetsProgressHandler(ResaAssetsComponent& self)
			: self(self)
		{
		}

		bool onReceive(IPlayer& peer, NetworkBitStream& bs) override
		{
			NetCode::RPC::AssetsProgress pkt;
			if (!pkt.read(bs))
			{
				return false;
			}
			self.onAssetsProgress(peer, pkt.downloadedFiles, pkt.downloadedBytes);
			return true;
		}
	} progressHandler_ { *this };

	struct AssetsReadyHandler : public SingleNetworkInEventHandler
	{
		ResaAssetsComponent& self;

		explicit AssetsReadyHandler(ResaAssetsComponent& self)
			: self(self)
		{
		}

		bool onReceive(IPlayer& peer, NetworkBitStream& bs) override
		{
			NetCode::RPC::AssetsReady pkt;
			if (!pkt.read(bs))
			{
				return false;
			}
			self.onAssetsReady(peer, pkt.manifestHash);
			return true;
		}
	} readyHandler_ { *this };

	void onAssetsProgress(IPlayer& player, uint32_t downloadedFiles, uint64_t downloadedBytes);
	void onAssetsReady(IPlayer& player, StringView manifestHash);

public:
	StringView componentName() const override
	{
		return "ResaAssets";
	}

	SemanticVersion componentVersion() const override
	{
		return SemanticVersion(1, 0, 0, 0);
	}

	void provideConfiguration(ILogger& logger, IEarlyConfig& config, bool defaults) override;
	void onLoad(ICore* core) override;
	void onInit(IComponentList* components) override;
	void onFree(IComponent* component) override;
	void free() override;
	void reset() override;

	void onPlayerConnect(IPlayer& player) override;
	void onPlayerDisconnect(IPlayer& player, PeerDisconnectReason reason) override;

	bool registerResourceAssets(
		StringView resourceName,
		StringView basePath,
		Span<const StringView> patterns,
		CompressionMethod algo,
		int level) override;

	void unregisterResourceAssets(StringView resourceName) override;
	bool registerModel(StringView resourceName, const ResaModelDef& model) override;
	void unregisterResourceModels(StringView resourceName) override;
	bool registerAnimation(StringView resourceName, const ResaAnimationDef& anim) override;
	void unregisterResourceAnimations(StringView resourceName) override;
	bool pushAssetToPlayer(IPlayer& player, StringView virtualPath) override;
	StringView getManifestHash() const override;
	IEventDispatcher<ResaAssetsEventHandler>& getEventDispatcher() override;
};
