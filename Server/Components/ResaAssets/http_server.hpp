/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#pragma once

#include "asset_registry.hpp"
#include <atomic>
#include <cstdint>
#include <memory>
#include <shared_mutex>
#include <thread>
#include <unordered_map>

namespace httplib
{
class Server;
}

class HttpAssetServer final
{
public:
	HttpAssetServer(
		ILogger* logger,
		const AssetRegistry& registry,
		Impl::String bindAddress,
		uint16_t port,
		Impl::String publicAddress,
		int threadsCount);
	~HttpAssetServer();

	bool start();
	void stop();
	bool isRunning() const { return running_.load(); }
	const Impl::String& getBaseUrl() const { return baseUrl_; }

	Impl::String issueSessionToken(int playerId);
	void revokePlayer(int playerId);
	bool validateBearerToken(const Impl::String& authHeader) const;

private:
	Impl::String computeHmacSha256Hex(const Impl::String& message) const;

	ILogger* logger_ = nullptr;
	const AssetRegistry& registry_;
	Impl::String bindAddress_;
	uint16_t port_ = 7778;
	Impl::String baseUrl_;
	int threadsCount_ = 4;

	std::unique_ptr<httplib::Server> svr_;
	std::thread thread_;
	std::atomic<bool> running_ { false };

	uint8_t secretKey_[32] {};
	std::atomic<uint64_t> nonceCounter_ { 0 };
	mutable std::shared_mutex sessionMutex_;
	std::unordered_map<Impl::String, int> tokenToPlayer_;
	std::unordered_map<int, Impl::String> playerToToken_;
};
