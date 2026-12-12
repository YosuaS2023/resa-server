/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#include "license_verifier.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#endif

#include <httplib.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <ctime>
#include <fstream>
#include <nlohmann/json.hpp>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <sstream>

namespace ResaLicense
{
namespace
{

// XOR-obfuscated 32-byte Ed25519 Master Public Key (matches gta-resa/master_public.key).
// Mask per byte i: (i * 0x5A + 0xA7) & 0xFF
constexpr std::array<uint8_t, 32> OBFUSCATED_MASTER_PUBLIC_KEY = {
	0xAE, 0x61, 0x1A, 0xDF, 0xA8, 0x4A, 0xCD, 0x53,
	0x58, 0x54, 0x15, 0x5F, 0x0B, 0x46, 0x80, 0x83,
	0x90, 0x33, 0x62, 0xBF, 0x6A, 0x26, 0xBF, 0x48,
	0x59, 0xD7, 0xD3, 0x9F, 0x03, 0x0C, 0x13, 0x02
};

void UnmaskPublicKey(std::array<uint8_t, 32>& outKey)
{
	for (size_t i = 0; i < outKey.size(); ++i)
	{
		const uint8_t mask = static_cast<uint8_t>((i * 0x5A + 0xA7) & 0xFF);
		outKey[i] = OBFUSCATED_MASTER_PUBLIC_KEY[i] ^ mask;
	}
}

bool VerifyEd25519Signature(const std::string& message, const std::vector<uint8_t>& signature)
{
	if (signature.size() != 64)
	{
		return false;
	}

	std::array<uint8_t, 32> pubKey {};
	UnmaskPublicKey(pubKey);

	EVP_PKEY* pkey = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, pubKey.data(), pubKey.size());
	OPENSSL_cleanse(pubKey.data(), pubKey.size());

	if (!pkey)
	{
		return false;
	}

	EVP_MD_CTX* mdCtx = EVP_MD_CTX_new();
	bool ok = false;

	if (mdCtx && EVP_DigestVerifyInit(mdCtx, nullptr, nullptr, nullptr, pkey) == 1)
	{
		const int rc = EVP_DigestVerify(
			mdCtx,
			signature.data(),
			signature.size(),
			reinterpret_cast<const unsigned char*>(message.data()),
			message.size());
		ok = (rc == 1);
	}

	if (mdCtx)
	{
		EVP_MD_CTX_free(mdCtx);
	}
	EVP_PKEY_free(pkey);
	return ok;
}

bool HasLocalInterfaceIp(const std::string& targetIp)
{
#ifdef _WIN32
	ULONG bufLen = 15000;
	std::vector<uint8_t> buffer(bufLen);
	PIP_ADAPTER_ADDRESSES addresses = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());

	DWORD ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, addresses, &bufLen);
	if (ret == ERROR_BUFFER_OVERFLOW)
	{
		buffer.resize(bufLen);
		addresses = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());
		ret = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, addresses, &bufLen);
	}

	if (ret != NO_ERROR)
	{
		return false;
	}

	for (PIP_ADAPTER_ADDRESSES adapter = addresses; adapter != nullptr; adapter = adapter->Next)
	{
		for (PIP_ADAPTER_UNICAST_ADDRESS unicast = adapter->FirstUnicastAddress; unicast != nullptr; unicast = unicast->Next)
		{
			if (unicast->Address.lpSockaddr && unicast->Address.lpSockaddr->sa_family == AF_INET)
			{
				char ipStr[INET_ADDRSTRLEN] = {};
				const auto* sin = reinterpret_cast<const sockaddr_in*>(unicast->Address.lpSockaddr);
				if (inet_ntop(AF_INET, &sin->sin_addr, ipStr, sizeof(ipStr)) && targetIp == ipStr)
				{
					return true;
				}
			}
		}
	}
	return false;
#else
	struct ifaddrs* ifaddr = nullptr;
	if (getifaddrs(&ifaddr) != 0)
	{
		return false;
	}

	bool found = false;
	for (struct ifaddrs* ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next)
	{
		if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET)
		{
			continue;
		}
		char ipStr[INET_ADDRSTRLEN] = {};
		const auto* sin = reinterpret_cast<const sockaddr_in*>(ifa->ifa_addr);
		if (inet_ntop(AF_INET, &sin->sin_addr, ipStr, sizeof(ipStr)) && targetIp == ipStr)
		{
			found = true;
			break;
		}
	}

	freeifaddrs(ifaddr);
	return found;
#endif
}

constexpr size_t MAX_LICENSE_FILE_SIZE = 65536;
constexpr size_t MAX_PARTNER_ID_LEN = 64;
constexpr size_t MAX_SERVER_NAME_LEN = 128;
constexpr int64_t MIN_VALID_UNIX_TIME = 1700000000; // 2023-11-14 UTC (anti-clock-rollback)
constexpr int64_t MAX_FUTURE_CLOCK_SKEW_SEC = 300;
constexpr int64_t MAX_LICENSE_DURATION_SEC = 3660LL * 86400LL; // ~10 years

const std::vector<std::string>& GetRevokedPartners()
{
	static const std::vector<std::string> kRevoked = {};
	return kRevoked;
}

std::string TrimWhitespace(const std::string& input)
{
	const size_t first = input.find_first_not_of(" \t\r\n");
	if (first == std::string::npos)
	{
		return {};
	}
	const size_t last = input.find_last_not_of(" \t\r\n");
	return input.substr(first, last - first + 1);
}

bool IsValidIPv4(const std::string& ip, uint32_t* outHostOrder = nullptr)
{
	if (ip.empty() || ip.size() > 15 || ip.find_first_not_of("0123456789.") != std::string::npos)
	{
		return false;
	}

	struct in_addr addr {};
	if (inet_pton(AF_INET, ip.c_str(), &addr) != 1)
	{
		return false;
	}

	if (outHostOrder)
	{
		*outHostOrder = ntohl(addr.s_addr);
	}
	return true;
}

bool IsPrivateOrNatIPv4(uint32_t ipHostOrder)
{
	// 10.0.0.0/8
	if ((ipHostOrder & 0xFF000000u) == 0x0A000000u)
	{
		return true;
	}
	// 172.16.0.0/12
	if ((ipHostOrder & 0xFFF00000u) == 0xAC100000u)
	{
		return true;
	}
	// 192.168.0.0/16
	if ((ipHostOrder & 0xFFFF0000u) == 0xC0A80000u)
	{
		return true;
	}
	// 100.64.0.0/10 (CGNAT)
	if ((ipHostOrder & 0xFFC00000u) == 0x64400000u)
	{
		return true;
	}
	return false;
}

bool IsDisallowedLicenseIPv4(uint32_t ipHostOrder)
{
	// Link-local 169.254.0.0/16
	if ((ipHostOrder & 0xFFFF0000u) == 0xA9FE0000u)
	{
		return true;
	}
	// Multicast (224.0.0.0/4) and reserved/broadcast (240.0.0.0/4)
	if ((ipHostOrder & 0xE0000000u) == 0xE0000000u)
	{
		return true;
	}
	return false;
}

bool IsValidPartnerId(const std::string& id)
{
	if (id.empty() || id.size() > MAX_PARTNER_ID_LEN)
	{
		return false;
	}
	return std::all_of(id.begin(), id.end(), [](unsigned char c) {
		return std::isalnum(c) || c == '-' || c == '_';
	});
}

bool IsValidServerName(const std::string& name)
{
	if (name.empty() || name.size() > MAX_SERVER_NAME_LEN)
	{
		return false;
	}
	if (TrimWhitespace(name).empty())
	{
		return false;
	}
	return std::none_of(name.begin(), name.end(), [](unsigned char c) {
		return c < 0x20 || c == 0x7F;
	});
}

bool QueryPublicEgressIp(std::string& outPublicIp, std::string& outError)
{
	struct Endpoint
	{
		const char* host;
		const char* path;
	};

	static constexpr std::array<Endpoint, 4> kEndpoints = { {
		{ "api.ipify.org", "/" },
		{ "checkip.amazonaws.com", "/" },
		{ "icanhazip.com", "/" },
		{ "ifconfig.me", "/ip" }
	} };

	std::vector<std::string> observedIps;
	std::vector<std::string> failures;

	for (const auto& ep : kEndpoints)
	{
		httplib::Client cli(ep.host, 80);
		cli.set_connection_timeout(3, 0);
		cli.set_read_timeout(3, 0);
		cli.set_write_timeout(3, 0);
		cli.set_follow_location(false);

		httplib::Headers headers = {
			{ "User-Agent", "resa-server-partner-license/1.0" },
			{ "Accept", "text/plain" }
		};

		auto res = cli.Get(ep.path, headers);
		if (!res)
		{
			failures.push_back(std::string(ep.host) + ": connection/timeout error");
			continue;
		}
		if (res->status != 200)
		{
			failures.push_back(std::string(ep.host) + ": HTTP " + std::to_string(res->status));
			continue;
		}

		const std::string candidate = TrimWhitespace(res->body);
		uint32_t ipHostOrder = 0;
		if (!IsValidIPv4(candidate, &ipHostOrder) || candidate == "0.0.0.0" || IsPrivateOrNatIPv4(ipHostOrder))
		{
			failures.push_back(std::string(ep.host) + ": invalid IPv4 response");
			continue;
		}

		observedIps.push_back(candidate);
		if (observedIps.size() >= 2)
		{
			break;
		}
	}

	if (observedIps.empty())
	{
		std::ostringstream oss;
		oss << "Unable to determine server public egress IP (";
		for (size_t i = 0; i < failures.size(); ++i)
		{
			if (i > 0)
			{
				oss << "; ";
			}
			oss << failures[i];
		}
		oss << ").";
		outError = oss.str();
		return false;
	}

	if (observedIps.size() >= 2 && observedIps[0] != observedIps[1])
	{
		outError = "Public egress IP check returned inconsistent results ('" + observedIps[0] + "' vs '" + observedIps[1] + "').";
		return false;
	}

	outPublicIp = observedIps[0];
	return true;
}

bool ValidateIpBinding(const std::string& allowedIp, const std::string& configuredBindIp, std::string& outMode, std::string& outError)
{
	if (allowedIp == "0.0.0.0")
	{
		// Development / internal wildcard mode.
		outMode = "wildcard";
		return true;
	}

	if (!configuredBindIp.empty() && configuredBindIp != "0.0.0.0")
	{
		uint32_t bindHostOrder = 0;
		if (!IsValidIPv4(configuredBindIp, &bindHostOrder))
		{
			outError = "Configured network.bind ('" + configuredBindIp + "') is not a valid IPv4 address.";
			return false;
		}

		if (configuredBindIp == allowedIp)
		{
			outMode = "network.bind";
			return true;
		}

		if (!IsPrivateOrNatIPv4(bindHostOrder))
		{
			outError = "Configured network.bind ('" + configuredBindIp + "') does not match license allowed_ip ('" + allowedIp + "').";
			return false;
		}
		// If network.bind is a private/NAT container IP (e.g. Docker/Pterodactyl), fall through to local/egress checks.
	}

	if (HasLocalInterfaceIp(allowedIp))
	{
		outMode = "local-interface";
		return true;
	}

	std::string publicIp;
	std::string lookupError;
	if (!QueryPublicEgressIp(publicIp, lookupError))
	{
		outError = "Server host does not have local interface IP matching license allowed_ip ('" + allowedIp
			+ "'), and NAT public IP verification failed: " + lookupError;
		return false;
	}

	if (publicIp != allowedIp)
	{
		outError = "Server public egress IP ('" + publicIp + "') does not match license allowed_ip ('" + allowedIp + "').";
		return false;
	}

	outMode = "nat-public-ip";
	return true;
}

} // namespace

bool Base64Decode(const std::string& input, std::vector<uint8_t>& outBytes)
{
	static constexpr int kDecodeTable[256] = {
		-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
		-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
		-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
		52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
		-1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
		15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
		-1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
		41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
		-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
		-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
		-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
		-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
		-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
		-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
		-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
		-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
	};

	outBytes.clear();
	if (input.empty() || (input.size() % 4) != 0)
	{
		return false;
	}

	uint32_t val = 0;
	int valb = -8;
	bool seenPadding = false;
	size_t paddingCount = 0;
	for (unsigned char c : input)
	{
		if (c == '=')
		{
			seenPadding = true;
			++paddingCount;
			if (paddingCount > 2)
			{
				outBytes.clear();
				return false;
			}
			continue;
		}
		if (seenPadding)
		{
			outBytes.clear();
			return false;
		}
		const int d = kDecodeTable[c];
		if (d == -1)
		{
			outBytes.clear();
			return false;
		}
		val = (val << 6) + static_cast<uint32_t>(d);
		valb += 6;
		if (valb >= 0)
		{
			outBytes.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
			valb -= 8;
		}
	}
	return true;
}

VerificationResult VerifyPartnerLicenseFile(const std::string& filePath, const std::string& configuredBindIp)
{
	VerificationResult result;

	std::ifstream file(filePath, std::ios::binary | std::ios::ate);
	if (!file.is_open())
	{
		result.error = "License file '" + filePath + "' not found.";
		return result;
	}

	const std::ifstream::pos_type fileSize = file.tellg();
	if (fileSize <= 0)
	{
		result.error = "License file '" + filePath + "' is empty.";
		return result;
	}
	if (static_cast<size_t>(fileSize) > MAX_LICENSE_FILE_SIZE)
	{
		result.error = "License file '" + filePath + "' exceeds maximum allowed size (64 KB).";
		return result;
	}
	file.seekg(0, std::ios::beg);

	std::ostringstream buffer;
	buffer << file.rdbuf();
	const std::string rawContent = buffer.str();
	if (rawContent.empty())
	{
		result.error = "License file '" + filePath + "' is empty.";
		return result;
	}

	nlohmann::json doc;
	try
	{
		doc = nlohmann::json::parse(rawContent);
	}
	catch (const std::exception& e)
	{
		result.error = std::string("Failed to parse license JSON: ") + e.what();
		return result;
	}

	if (!doc.is_object()
		|| !doc.contains("partner_id") || !doc["partner_id"].is_string()
		|| !doc.contains("server_name") || !doc["server_name"].is_string()
		|| !doc.contains("allowed_ip") || !doc["allowed_ip"].is_string()
		|| !doc.contains("issued_at") || !doc["issued_at"].is_number_integer()
		|| !doc.contains("expires_at") || !doc["expires_at"].is_number_integer()
		|| !doc.contains("signature") || !doc["signature"].is_string())
	{
		result.error = "License JSON is missing required fields or has invalid types.";
		return result;
	}

	PartnerLicenseData data;
	data.partnerId = doc["partner_id"].get<std::string>();
	data.serverName = doc["server_name"].get<std::string>();
	data.allowedIp = doc["allowed_ip"].get<std::string>();
	data.issuedAt = doc["issued_at"].get<int64_t>();
	data.expiresAt = doc["expires_at"].get<int64_t>();
	data.signatureB64 = doc["signature"].get<std::string>();

	if (!IsValidPartnerId(data.partnerId))
	{
		result.error = "License field 'partner_id' is invalid (must be 1-64 chars of [a-zA-Z0-9_-]).";
		return result;
	}
	if (!IsValidServerName(data.serverName))
	{
		result.error = "License field 'server_name' is invalid (must be 1-128 printable chars).";
		return result;
	}

	uint32_t allowedIpHostOrder = 0;
	if (!IsValidIPv4(data.allowedIp, &allowedIpHostOrder))
	{
		result.error = "License field 'allowed_ip' ('" + data.allowedIp + "') is not a valid IPv4 address.";
		return result;
	}
	if (data.allowedIp != "0.0.0.0" && IsDisallowedLicenseIPv4(allowedIpHostOrder))
	{
		result.error = "License field 'allowed_ip' ('" + data.allowedIp + "') uses a disallowed link-local/multicast/broadcast range.";
		return result;
	}

	const auto& revoked = GetRevokedPartners();
	if (std::find(revoked.begin(), revoked.end(), data.partnerId) != revoked.end())
	{
		result.error = "Partner license for '" + data.partnerId + "' has been revoked.";
		return result;
	}

	if (data.issuedAt <= 0 || data.expiresAt <= data.issuedAt)
	{
		result.error = "License timestamps are invalid (expires_at must be greater than issued_at).";
		return result;
	}
	if ((data.expiresAt - data.issuedAt) > MAX_LICENSE_DURATION_SEC)
	{
		result.error = "License validity duration exceeds maximum allowed limit.";
		return result;
	}

	std::vector<uint8_t> signatureBytes;
	if (data.signatureB64.size() != 88 || !Base64Decode(data.signatureB64, signatureBytes) || signatureBytes.size() != 64)
	{
		result.error = "License signature is not valid 64-byte Base64.";
		return result;
	}

	// Canonical payload must match keygen.py: compact JSON, alphabetically sorted keys.
	nlohmann::json canonical;
	canonical["allowed_ip"] = data.allowedIp;
	canonical["expires_at"] = data.expiresAt;
	canonical["issued_at"] = data.issuedAt;
	canonical["partner_id"] = data.partnerId;
	canonical["server_name"] = data.serverName;
	const std::string canonicalPayload = canonical.dump();

	if (!VerifyEd25519Signature(canonicalPayload, signatureBytes))
	{
		result.error = "Invalid Ed25519 signature: license is forged or tampered.";
		return result;
	}

	const int64_t nowUnix = static_cast<int64_t>(std::time(nullptr));
	if (nowUnix < MIN_VALID_UNIX_TIME)
	{
		result.error = "Server system clock is invalid (too far in the past); cannot verify license expiration.";
		return result;
	}
	if (nowUnix + MAX_FUTURE_CLOCK_SKEW_SEC < data.issuedAt)
	{
		result.error = "Partner license issued_at is in the future relative to server clock.";
		return result;
	}
	if (nowUnix > data.expiresAt)
	{
		result.error = "Partner license has expired (expires_at=" + std::to_string(data.expiresAt) + ").";
		return result;
	}

	std::string ipMode;
	std::string ipError;
	if (!ValidateIpBinding(data.allowedIp, configuredBindIp, ipMode, ipError))
	{
		result.error = ipError;
		return result;
	}

	// Store compact license JSON (with signature) in memory for client handshake.
	nlohmann::json wireDoc = canonical;
	wireDoc["signature"] = data.signatureB64;
	data.rawJson = wireDoc.dump();
	if (data.rawJson.size() > 65535)
	{
		result.error = "Serialized license payload exceeds 64 KB wire limit.";
		return result;
	}

	result.valid = true;
	result.ipVerificationMode = std::move(ipMode);
	result.data = std::move(data);
	return result;
}

} // namespace ResaLicense
