/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#include "license_verifier.hpp"

#include <array>
#include <ctime>
#include <fstream>
#include <nlohmann/json.hpp>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <sstream>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#endif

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

bool ValidateIpBinding(const std::string& allowedIp, const std::string& configuredBindIp, std::string& outError)
{
	if (allowedIp == "0.0.0.0")
	{
		// Development / internal wildcard mode.
		return true;
	}

	if (!configuredBindIp.empty() && configuredBindIp != "0.0.0.0")
	{
		if (configuredBindIp != allowedIp)
		{
			outError = "Configured network.bind ('" + configuredBindIp + "') does not match license allowed_ip ('" + allowedIp + "').";
			return false;
		}
		return true;
	}

	if (!HasLocalInterfaceIp(allowedIp))
	{
		outError = "Server host does not have local interface IP matching license allowed_ip ('" + allowedIp + "'), and network.bind is not set to it.";
		return false;
	}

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
	for (unsigned char c : input)
	{
		if (c == '=')
		{
			break;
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

	std::ifstream file(filePath, std::ios::binary);
	if (!file.is_open())
	{
		result.error = "License file '" + filePath + "' not found.";
		return result;
	}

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

	if (data.partnerId.empty() || data.serverName.empty() || data.allowedIp.empty())
	{
		result.error = "License fields partner_id, server_name, and allowed_ip must not be empty.";
		return result;
	}

	std::vector<uint8_t> signatureBytes;
	if (!Base64Decode(data.signatureB64, signatureBytes) || signatureBytes.size() != 64)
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
	if (nowUnix > data.expiresAt)
	{
		result.error = "Partner license has expired (expires_at=" + std::to_string(data.expiresAt) + ").";
		return result;
	}

	std::string ipError;
	if (!ValidateIpBinding(data.allowedIp, configuredBindIp, ipError))
	{
		result.error = ipError;
		return result;
	}

	// Store compact license JSON (with signature) in memory for client handshake.
	nlohmann::json wireDoc = canonical;
	wireDoc["signature"] = data.signatureB64;
	data.rawJson = wireDoc.dump();

	result.valid = true;
	result.data = std::move(data);
	return result;
}

} // namespace ResaLicense
