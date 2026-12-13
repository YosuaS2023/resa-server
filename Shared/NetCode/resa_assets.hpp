/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#pragma once

#include <bitstream.hpp>
#include <network.hpp>
#include <packet.hpp>
#include <types.hpp>
#include <vector>

namespace NetCode
{
namespace RPC
{
	/// Server -> Client: notifies client of active asset manifest, HTTP/CDN base URL, and HMAC session token.
	struct ManifestNotify : NetworkPacketBase<186, NetworkPacketType::RPC, OrderingChannel_SyncRPC>
	{
		String baseUrl;
		String sessionToken;
		String manifestHash;
		uint32_t totalFiles = 0;
		uint64_t totalPackedBytes = 0;

		void write(NetworkBitStream& bs) const
		{
			bs.writeDynStr16(baseUrl);
			bs.writeDynStr8(sessionToken);
			bs.writeDynStr8(manifestHash);
			bs.writeUINT32(totalFiles);
			bs.writeUINT64(totalPackedBytes);
		}
	};

	/// Client -> Server: reports download/decompression progress for loading screen & Lua events.
	struct AssetsProgress : NetworkPacketBase<187, NetworkPacketType::RPC, OrderingChannel_SyncRPC>
	{
		uint32_t downloadedFiles = 0;
		uint64_t downloadedBytes = 0;

		bool read(NetworkBitStream& bs)
		{
			if (!bs.readUINT32(downloadedFiles))
			{
				return false;
			}
			return bs.readUINT64(downloadedBytes);
		}
	};

	/// Client -> Server: confirms all assets matching manifestHash are verified, decompressed, and mounted.
	struct AssetsReady : NetworkPacketBase<188, NetworkPacketType::RPC, OrderingChannel_SyncRPC>
	{
		HybridString<65> manifestHash;

		bool read(NetworkBitStream& bs)
		{
			return bs.readDynStr8(manifestHash);
		}
	};

	/// Server -> Client: notifies connected clients of incremental resource asset changes (hot-reload / on-demand push).
	struct DeltaUpdate : NetworkPacketBase<189, NetworkPacketType::RPC, OrderingChannel_SyncRPC>
	{
		String resourceName;
		String manifestHash;
		std::vector<String> addedOrModified;
		std::vector<String> removed;

		void write(NetworkBitStream& bs) const
		{
			bs.writeDynStr8(resourceName);
			bs.writeDynStr8(manifestHash);

			const uint16_t addedCount = static_cast<uint16_t>(addedOrModified.size());
			bs.writeUINT16(addedCount);
			for (uint16_t i = 0; i < addedCount; ++i)
			{
				bs.writeDynStr16(addedOrModified[i]);
			}

			const uint16_t removedCount = static_cast<uint16_t>(removed.size());
			bs.writeUINT16(removedCount);
			for (uint16_t i = 0; i < removedCount; ++i)
			{
				bs.writeDynStr16(removed[i]);
			}
		}
	};
}
}
