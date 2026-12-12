/*
 *  This Source Code Form is subject to the terms of the Mozilla Public License,
 *  v. 2.0. If a copy of the MPL was not distributed with this file, You can
 *  obtain one at http://mozilla.org/MPL/2.0/.
 */

#include "license_verifier.hpp"

#include <bitstream.hpp>
#include <cstdlib>
#include <iostream>
#include <sdk.hpp>

namespace
{
constexpr uint8_t ID_RESA_PARTNER_LICENSE = 250;
constexpr const char* LICENSE_FILE_NAME = "partner.lic";
} // namespace

class PartnerLicenseComponent final : public IComponent, public PlayerConnectEventHandler
{
private:
	ICore* core = nullptr;
	ResaLicense::PartnerLicenseData licenseData;
	bool licensed = false;

public:
	StringView componentName() const override
	{
		return "PartnerLicense";
	}

	SemanticVersion componentVersion() const override
	{
		return SemanticVersion(OMP_VERSION_MAJOR, OMP_VERSION_MINOR, OMP_VERSION_PATCH, BUILD_NUMBER);
	}

	UID getUID() override
	{
		return 0x7b3e9a1c4d528f01;
	}

	void onLoad(ICore* c) override
	{
		core = c;

		StringView bindView = core->getConfig().getString("network.bind");
		std::string bindIp(bindView.data(), bindView.length());

		ResaLicense::VerificationResult res = ResaLicense::VerifyPartnerLicenseFile(LICENSE_FILE_NAME, bindIp);
		if (!res.valid)
		{
			core->logLn(LogLevel::Error, "[PartnerLicense] Verification FAILED: %s", res.error.c_str());
			std::cerr << "[PartnerLicense] Verification FAILED: " << res.error << std::endl;
			std::exit(1);
		}

		licenseData = std::move(res.data);
		licensed = true;

		core->logLn(
			LogLevel::Message,
			"[PartnerLicense] Verified '%s' (partner_id=%s, allowed_ip=%s)",
			licenseData.serverName.c_str(),
			licenseData.partnerId.c_str(),
			licenseData.allowedIp.c_str());

		core->getPlayers().getPlayerConnectDispatcher().addEventHandler(this, EventPriority_Highest);
	}

	void onInit(IComponentList* components) override
	{
	}

	void onFree(IComponent* component) override
	{
	}

	void free() override
	{
		if (core)
		{
			core->getPlayers().getPlayerConnectDispatcher().removeEventHandler(this);
		}
		delete this;
	}

	void reset() override
	{
	}

	void onPlayerConnect(IPlayer& player) override
	{
		if (!licensed || player.isBot())
		{
			return;
		}

		if (licenseData.rawJson.size() > 65535)
		{
			return;
		}

		NetworkBitStream bs;
		bs.writeUINT8(ID_RESA_PARTNER_LICENSE);
		bs.writeUINT16(static_cast<uint16_t>(licenseData.rawJson.size()));
		bs.Write(licenseData.rawJson.data(), static_cast<unsigned int>(licenseData.rawJson.size()));

		player.sendPacket(Span<uint8_t>(bs.GetData(), bs.GetNumberOfBitsUsed()), OrderingChannel_Reliable, false);
	}
};

COMPONENT_ENTRY_POINT()
{
	return new PartnerLicenseComponent();
}
