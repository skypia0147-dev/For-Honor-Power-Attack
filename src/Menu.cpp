#include "PCH.h"

#include "Menu.h"

#include "ForHonorPowerAttack.h"

#include <Windows.h>

namespace FHPA::Menu
{
	namespace
	{
		// The framework's exports (3.x): its own AddSectionItem, and Dear ImGui
		// under cimgui's names.
		struct Api
		{
			void (*AddSectionItem)(const char* path, void (*render)());
			bool (*Checkbox)(const char* label, bool* value);
			bool (*IsItemHovered)(int flags);
			void (*SetTooltip)(const char* format, ...);

			bool Load()
			{
				const auto module = ::GetModuleHandleW(L"SKSEMenuFramework.dll");
				if (!module) {
					return false;
				}
				const auto find = [&](auto& a_function, const char* a_name) {
					a_function = reinterpret_cast<std::remove_reference_t<decltype(a_function)>>(
						reinterpret_cast<void*>(::GetProcAddress(module, a_name)));
					if (!a_function) {
						SKSE::log::warn("SKSE Menu Framework has no {}: no settings page", a_name);
					}
					return a_function != nullptr;
				};
				return find(AddSectionItem, "AddSectionItem") && find(Checkbox, "igCheckbox") &&
				       find(IsItemHovered, "igIsItemHovered") && find(SetTooltip, "igSetTooltip");
			}
		};
		Api g_api{};

		// Drawn on the render thread: the change is applied, and the file
		// written, on the main thread, where the input is handled.
		void Toggle(const Switch& a_switch, const char* a_label, const char* a_help)
		{
			bool on = Get(a_switch);
			if (g_api.Checkbox(a_label, &on)) {
				SKSE::GetTaskInterface()->AddTask([&a_switch, on] { Set(a_switch, on); });
			}
			if (g_api.IsItemHovered(0)) {
				g_api.SetTooltip("%s", a_help);
			}
		}

		void Render()
		{
			Toggle(kFirstPerson, "Use in first person",
				"On: right click is the power attack in first person too\n"
				"Off: in first person right click is vanilla (block or left hand)");
			Toggle(kSprintNeedsPerk, "Sprinting power attack needs the perk",
				"On: as in vanilla, Critical Charge or Great Critical Charge. Without it, a normal power attack\n"
				"Off: no perk needed\n"
				"Unarmed and BFCO never need the perk");
		}
	}

	void Register()
	{
		if (!g_api.Load()) {
			return;
		}
		g_api.AddSectionItem("For Honor Power Attack/Settings", Render);
		SKSE::log::info("settings page added to SKSE Menu Framework");
	}
}
