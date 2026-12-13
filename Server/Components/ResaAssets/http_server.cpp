/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#include "http_server.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <ghc/filesystem.hpp>
#include <httplib.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

using namespace Impl;
namespace fs = ghc::filesystem;

namespace
{
bool isValidSha256Hex(const String& s)
{
	if (s.size() != 64)
	{
		return false;
	}
	for (unsigned char c : s)
	{
		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
		{
			return false;
		}
	}
	return true;
}

bool parseByteRange(const String& rangeHeader, uint64_t fileSize, uint64_t& outStart, uint64_t& outEnd)
{
	if (fileSize == 0)
	{
		return false;
	}
	const String prefix = "bytes=";
	if (rangeHeader.rfind(prefix, 0) != 0)
	{
		return false;
	}

	const String spec = rangeHeader.substr(prefix.size());
	const size_t commaPos = spec.find(',');
	const String firstRange = (commaPos == String::npos) ? spec : spec.substr(0, commaPos);
	const size_t dashPos = firstRange.find('-');
	if (dashPos == String::npos)
	{
		return false;
	}

	const String startStr = firstRange.substr(0, dashPos);
	const String endStr = firstRange.substr(dashPos + 1);

	try
	{
		if (startStr.empty())
		{
			if (endStr.empty())
			{
				return false;
			}
			const uint64_t suffixLen = std::stoull(endStr);
			if (suffixLen == 0)
			{
				return false;
			}
			outStart = (suffixLen >= fileSize) ? 0 : (fileSize - suffixLen);
			outEnd = fileSize - 1;
			return true;
		}

		outStart = std::stoull(startStr);
		if (outStart >= fileSize)
		{
			return false;
		}

		if (endStr.empty())
		{
			outEnd = fileSize - 1;
		}
		else
		{
			outEnd = std::stoull(endStr);
			if (outEnd < outStart)
			{
				return false;
			}
			if (outEnd >= fileSize)
			{
				outEnd = fileSize - 1;
			}
		}
		return true;
	}
	catch (...)
	{
		return false;
	}
}
} // namespace

HttpAssetServer::HttpAssetServer(
	ILogger* logger,
	const AssetRegistry& registry,
	String bindAddress,
	uint16_t port,
	String publicAddress,
	int threadsCount)
	: logger_(logger)
	, registry_(registry)
	, bindAddress_(bindAddress.empty() ? "0.0.0.0" : std::move(bindAddress))
	, port_(port)
	, threadsCount_(std::max(1, threadsCount))
{
	if (RAND_bytes(secretKey_, sizeof(secretKey_)) != 1)
	{
		for (size_t i = 0; i < sizeof(secretKey_); ++i)
		{
			secretKey_[i] = static_cast<uint8_t>((i * 73 + 41) & 0xFF);
		}
	}

	const String hostForUrl = !publicAddress.empty()
		? publicAddress
		: (bindAddress_ == "0.0.0.0" ? "127.0.0.1" : bindAddress_);
	baseUrl_ = "http://" + hostForUrl + ":" + std::to_string(port_) + "/";
}

HttpAssetServer::~HttpAssetServer()
{
	stop();
}

String HttpAssetServer::computeHmacSha256Hex(const String& message) const
{
	uint8_t digest[EVP_MAX_MD_SIZE] {};
	unsigned int digestLen = 0;

	if (!HMAC(
			EVP_sha256(),
			secretKey_,
			static_cast<int>(sizeof(secretKey_)),
			reinterpret_cast<const unsigned char*>(message.data()),
			message.size(),
			digest,
			&digestLen))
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

String HttpAssetServer::issueSessionToken(int playerId)
{
	const uint64_t nonce = ++nonceCounter_;
	const String payload = std::to_string(playerId) + ":" + std::to_string(nonce);
	String token = computeHmacSha256Hex(payload);

	std::unique_lock lock(sessionMutex_);
	if (auto oldIt = playerToToken_.find(playerId); oldIt != playerToToken_.end())
	{
		tokenToPlayer_.erase(oldIt->second);
		playerToToken_.erase(oldIt);
	}
	playerToToken_[playerId] = token;
	tokenToPlayer_[token] = playerId;
	return token;
}

void HttpAssetServer::revokePlayer(int playerId)
{
	std::unique_lock lock(sessionMutex_);
	if (auto it = playerToToken_.find(playerId); it != playerToToken_.end())
	{
		tokenToPlayer_.erase(it->second);
		playerToToken_.erase(it);
	}
}

bool HttpAssetServer::validateBearerToken(const String& authHeader) const
{
	const String prefix = "Bearer ";
	if (authHeader.rfind(prefix, 0) != 0)
	{
		return false;
	}
	const String token = authHeader.substr(prefix.size());
	if (token.size() != 64)
	{
		return false;
	}
	std::shared_lock lock(sessionMutex_);
	return tokenToPlayer_.find(token) != tokenToPlayer_.end();
}

bool HttpAssetServer::start()
{
	if (running_.load())
	{
		return true;
	}

	svr_ = std::make_unique<httplib::Server>();
	const int threads = threadsCount_;
	svr_->new_task_queue = [threads]
	{
		return new httplib::ThreadPool(static_cast<size_t>(threads));
	};

	svr_->Get("/manifest", [this](const httplib::Request& req, httplib::Response& res)
		{
			if (!req.has_header("Authorization") || !validateBearerToken(req.get_header_value("Authorization")))
			{
				res.status = 401;
				res.set_content(R"({"error":"unauthorized"})", "application/json");
				return;
			}

			res.status = 200;
			res.set_content(registry_.getManifestJson(), "application/json");
		});

	svr_->Get(R"(/asset/([a-f0-9]{64}))", [this](const httplib::Request& req, httplib::Response& res)
		{
			if (!req.has_header("Authorization") || !validateBearerToken(req.get_header_value("Authorization")))
			{
				res.status = 401;
				res.set_content(R"({"error":"unauthorized"})", "application/json");
				return;
			}

			if (req.matches.size() < 2)
			{
				res.status = 400;
				return;
			}

			const String hash = req.matches[1].str();
			if (!isValidSha256Hex(hash))
			{
				res.status = 400;
				return;
			}

			AssetEntry entry;
			if (!registry_.findByRawHash(hash, entry))
			{
				res.status = 404;
				return;
			}

			std::error_code ec;
			if (!fs::exists(entry.cachePath, ec))
			{
				res.status = 404;
				return;
			}

			const uint64_t totalSize = fs::file_size(entry.cachePath, ec);
			if (ec)
			{
				res.status = 500;
				return;
			}

			res.set_header("X-Resa-Compression", std::to_string(static_cast<uint8_t>(entry.compression)));
			res.set_header("X-Resa-Packed-Hash", entry.packedHash);
			res.set_header("X-Resa-Raw-Size", std::to_string(entry.rawSize));
			res.set_header("Accept-Ranges", "bytes");

			uint64_t rangeStart = 0;
			uint64_t rangeEnd = (totalSize > 0) ? (totalSize - 1) : 0;
			bool isPartial = false;

			if (req.has_header("Range"))
			{
				const String rangeVal = req.get_header_value("Range");
				if (!parseByteRange(rangeVal, totalSize, rangeStart, rangeEnd))
				{
					res.status = 416;
					res.set_header("Content-Range", "bytes */" + std::to_string(totalSize));
					return;
				}
				isPartial = true;
			}

			const uint64_t contentLen = (totalSize == 0) ? 0 : (rangeEnd - rangeStart + 1);
			auto filePtr = std::make_shared<std::ifstream>(entry.cachePath, std::ios::binary);
			if (!filePtr->is_open())
			{
				res.status = 500;
				return;
			}

			if (isPartial)
			{
				res.status = 206;
				res.set_header("Content-Range",
					"bytes " + std::to_string(rangeStart) + "-" + std::to_string(rangeEnd) + "/" + std::to_string(totalSize));
			}
			else
			{
				res.status = 200;
			}

			if (contentLen == 0)
			{
				res.set_content("", "application/octet-stream");
				return;
			}

			res.set_content_provider(
				static_cast<size_t>(contentLen),
				"application/octet-stream",
				[filePtr, rangeStart](size_t offset, size_t length, httplib::DataSink& sink)
				{
					constexpr size_t kChunkSize = 65536;
					char buffer[kChunkSize];
					const size_t toRead = std::min(length, kChunkSize);
					filePtr->seekg(static_cast<std::streamoff>(rangeStart + offset), std::ios::beg);
					filePtr->read(buffer, static_cast<std::streamsize>(toRead));
					const std::streamsize actualRead = filePtr->gcount();
					if (actualRead <= 0)
					{
						return false;
					}
					return sink.write(buffer, static_cast<size_t>(actualRead));
				});
		});

	if (!svr_->bind_to_port(bindAddress_, port_))
	{
		if (logger_)
		{
			logger_->logLn(LogLevel::Error, "[resa_assets] Failed to bind HTTP server on %s:%u",
				bindAddress_.c_str(), port_);
		}
		svr_.reset();
		return false;
	}

	running_.store(true);
	thread_ = std::thread([this]()
		{
			svr_->listen_after_bind();
			running_.store(false);
		});

	if (logger_)
	{
		logger_->logLn(LogLevel::Message, "[resa_assets] HTTP server listening on %s (bind %s:%u, threads=%d)",
			baseUrl_.c_str(), bindAddress_.c_str(), port_, threadsCount_);
	}
	return true;
}

void HttpAssetServer::stop()
{
	if (svr_)
	{
		svr_->stop();
	}
	if (thread_.joinable())
	{
		thread_.join();
	}
	svr_.reset();
	running_.store(false);
}
