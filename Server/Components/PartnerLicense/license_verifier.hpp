/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ResaLicense
{

struct PartnerLicenseData
{
	std::string partnerId;
	std::string serverName;
	std::string allowedIp;
	int64_t issuedAt = 0;
	int64_t expiresAt = 0;
	std::string signatureB64;
	std::string rawJson;
};

struct VerificationResult
{
	bool valid = false;
	std::string error;
	std::string ipVerificationMode;
	PartnerLicenseData data;
};

/// Loads, parses, and cryptographically verifies partner.lic against the
/// embedded Master Ed25519 Public Key, expiration timestamp, and bound IP.
VerificationResult VerifyPartnerLicenseFile(const std::string& filePath, const std::string& configuredBindIp);

/// Decodes a standard Base64 string into raw bytes. Returns false on invalid input.
bool Base64Decode(const std::string& input, std::vector<uint8_t>& outBytes);

} // namespace ResaLicense
