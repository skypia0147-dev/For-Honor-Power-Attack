#include "PCH.h"

#include "ForHonorPowerAttack.h"

#include <spdlog/sinks/basic_file_sink.h>

namespace
{
	void SetupLog()
	{
		auto logsFolder = SKSE::log::log_directory();
		if (!logsFolder) {
			return;
		}
		auto path = *logsFolder / "ForHonorPowerAttack.log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
		auto logger = std::make_shared<spdlog::logger>("log", std::move(sink));
		spdlog::set_default_logger(std::move(logger));
		spdlog::set_level(spdlog::level::info);
		spdlog::flush_on(spdlog::level::info);
	}

	// The forced special's tap->hold promotion runs on the frame delta (never
	// a std::thread -- a real-time timer keeps counting through
	// the ESC menu and fires into the wrong save after a load).
	// PlayerCharacter::Update hands us that delta directly.
	struct PlayerUpdateHook
	{
		static void thunk(RE::PlayerCharacter* a_player, float a_delta)
		{
			func(a_player, a_delta);
			FHPA::InputHandler::GetSingleton()->Tick(a_delta);
		}
		static inline REL::Relocation<decltype(thunk)> func;

		static void Install()
		{
			// VTABLE_* is Address Library backed, so no hardcoded offsets and
			// SE 1.5.x / AE 1.6.x resolve automatically.
			REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_PlayerCharacter[0] };
			func = vtbl.write_vfunc(0xAD, thunk);  // Actor::Update
			SKSE::log::info("player update hook installed");
		}
	};

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			FHPA::OnDataLoaded();
			PlayerUpdateHook::Install();
			break;

		// Both recreate the session: a promotion left armed by the previous one
		// would otherwise fire into the new game.
		case SKSE::MessagingInterface::kPostLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			FHPA::InputHandler::GetSingleton()->Reset();
			break;

		default:
			break;
		}
	}
}

SKSEPluginInfo(
	.Version = { FHPA_VERSION_MAJOR, FHPA_VERSION_MINOR, FHPA_VERSION_PATCH, 0 },
	.Name = "ForHonorPowerAttack",
	.Author = "Smooth",
	.RuntimeCompatibility = SKSE::VersionIndependence::AddressLibrary)

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SetupLog();
	SKSE::Init(a_skse);
	SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
	SKSE::log::info("For Honor Power Attack loaded");
	return true;
}
