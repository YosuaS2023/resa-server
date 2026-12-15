/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#pragma once

#include <sdk.hpp>

enum class CompressionMethod : uint8_t
{
	None = 0,
	LZ4 = 1,
	Zstd = 2,
	Gzip = 3
};

enum class ResaModelType : uint8_t
{
	Skin = 0,
	Object = 1,
	Vehicle = 2
};

struct ResaModelDef
{
	int32_t id = 0;
	int32_t baseId = 0;
	ResaModelType type = ResaModelType::Skin;
	StringView meshPath;
	StringView txdPath;
};

struct ResaAnimationDef
{
	StringView lib;
	StringView filePath;
};

struct ResaAssetsEventHandler
{
	virtual void onPlayerAssetsProgress(IPlayer& player, uint32_t downloadedFiles, uint32_t totalFiles, uint64_t downloadedBytes, uint64_t totalBytes) { }
	virtual void onPlayerAssetsReady(IPlayer& player, StringView manifestHash) { }
};

static const UID ResaAssetsComponent_UID = UID(0x5245534141535354ULL); // "RESAASST"

struct IResaAssetsComponent : public IComponent
{
	PROVIDE_UID(0x5245534141535354ULL);

	virtual bool registerResourceAssets(
		StringView resourceName,
		StringView basePath,
		Span<const StringView> patterns,
		CompressionMethod algo,
		int level)
		= 0;

	virtual void unregisterResourceAssets(StringView resourceName) = 0;
	virtual bool registerModel(StringView resourceName, const ResaModelDef& model) = 0;
	virtual void unregisterResourceModels(StringView resourceName) = 0;
	virtual bool pushAssetToPlayer(IPlayer& player, StringView virtualPath) = 0;
	virtual StringView getManifestHash() const = 0;
	virtual IEventDispatcher<ResaAssetsEventHandler>& getEventDispatcher() = 0;
	virtual bool registerAnimation(StringView resourceName, const ResaAnimationDef& anim) = 0;
	virtual void unregisterResourceAnimations(StringView resourceName) = 0;
};
