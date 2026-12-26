#include "PCH.h"

#include "Menu.h"

#include "ForHonorPowerAttack.h"

#include <Windows.h>

namespace FHPA::Menu
{
	namespace
	{
		struct Vec2  // ImVec2
		{
			float x;
			float y;
		};

		// The framework's exports (3.x): its own AddSectionItem, and Dear ImGui
		// under cimgui's names.
		struct Api
		{
			void (*AddSectionItem)(const char* path, void (*render)());
			std::int64_t (*RegisterInputEvent)(bool (*callback)(RE::InputEvent*));
			bool (*Checkbox)(const char* label, bool* value);
			bool (*Button)(const char* label, Vec2 size);
			void (*SameLine)(float offset, float spacing);
			void (*Text)(const char* format, ...);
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
				return find(AddSectionItem, "AddSectionItem") &&
				       find(RegisterInputEvent, "RegisterInpoutEvent") &&  // its spelling
				       find(Checkbox, "igCheckbox") && find(Button, "igButton") &&
				       find(SameLine, "igSameLine") && find(Text, "igText") &&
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

		// "Set key" waits for the next key. The page keeps the wait alive by being
		// drawn, so one left open by closing the menu cannot take a key pressed
		// in play.
		std::atomic<std::uint64_t> g_waitingUntil{ 0 };
		constexpr std::uint64_t    kWaitMs = 300;

		// Main thread, ahead of everything that reads input. True keeps the event
		// from the rest.
		bool OnInput(RE::InputEvent* a_event)
		{
			if (::GetTickCount64() >= g_waitingUntil.load()) {
				return false;
			}
			const auto* btn = a_event ? a_event->AsButtonEvent() : nullptr;
			if (!btn || !btn->IsDown()) {
				return false;
			}
			std::uint32_t key = btn->GetIDCode();
			switch (btn->GetDevice()) {
			case RE::INPUT_DEVICE::kKeyboard:
				if (key == RE::BSWin32KeyboardDevice::Key::kEscape) {
					g_waitingUntil = 0;
					return true;
				}
				break;
			case RE::INPUT_DEVICE::kMouse:
				if (key >= RE::BSWin32MouseDevice::Key::kWheelUp) {
					return false;  // the wheel cannot be held
				}
				key += 256;
				break;
			default:
				return false;
			}
			if (!CanBeBlockKey(key)) {
				return false;  // left and right click still work the page
			}
			g_waitingUntil = 0;
			SetBlockKey(key);
			return true;
		}

		void BlockKeyRow()
		{
			const auto key = BlockKey();
			const auto now = ::GetTickCount64();
			if (now < g_waitingUntil.load()) {
				g_waitingUntil = now + kWaitMs;
				g_api.Text("Block key: press a key or a mouse button (Esc to cancel)");
				return;
			}
			// Buttons first: a long key name cannot push them off a narrow window.
			if (g_api.Button("Set key", {})) {
				g_waitingUntil = now + kWaitMs;
			}
			if (g_api.IsItemHovered(0)) {
				g_api.SetTooltip("%s",
					"One key that blocks, also with a spell or a weapon in the left hand\n"
					"Modifier + right click then only casts the left-hand spell");
			}
			g_api.SameLine(0.0F, -1.0F);
			if (key == kNoKey) {
				g_api.Text("Block key: none (modifier + right click)");
				return;
			}
			if (g_api.Button("Clear", {})) {
				SKSE::GetTaskInterface()->AddTask([] { SetBlockKey(kNoKey); });
			}
			g_api.SameLine(0.0F, -1.0F);
			g_api.Text("Block key: %s", KeyName(key).c_str());
			if (const std::string bound{ BoundControl(key) }; !bound.empty()) {
				g_api.Text("\"%s\" no longer works on this key", bound.c_str());
			}
		}

		void Render()
		{
			BlockKeyRow();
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
		g_api.RegisterInputEvent(OnInput);
		g_api.AddSectionItem("For Honor Power Attack/Settings", Render);
		SKSE::log::info("settings page added to SKSE Menu Framework");
	}
}
