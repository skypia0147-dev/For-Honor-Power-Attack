#include "PCH.h"

#include "ForHonorPowerAttack.h"
#include "Menu.h"

#include <SimpleIni.h>

#include <filesystem>
#include <fstream>

namespace FHPA
{
	namespace
	{
		Config g_config;

		constexpr auto kIniPath = R"(Data\SKSE\Plugins\ForHonorPowerAttack.ini)";

		// controlmap.txt (verified): Right Attack/Block = mouse 0x0 = LMB = the
		// RIGHT hand, Left Attack/Block = mouse 0x1 = RMB = the LEFT hand.
		// Skyrim has no "attack key"/"block key" -- only hands -- which is why
		// taking RMB away removes shield/spell/dual-wield/torch all at once.
		// We only ever READ these now; nothing is injected.
		const RE::BSFixedString kRightAttack{ "Right Attack/Block" };  // LMB
		const RE::BSFixedString kLeftAttack{ "Left Attack/Block" };    // RMB

		// The block modifier, identified the same way: by what the control MEANS,
		// not by which key currently produces it.
		//
		// controlmap.txt puts it plainly -- "1st field: User event name. DO NOT
		// ALTER! This field is used to ID events in the code". The name is fixed;
		// the scancode next to it is the part the player can rebind, and reading
		// that was reading exactly the wrong field. Anyone who moved Run off Left
		// Shift lost the block. Matching the name follows the rebind for free,
		// even onto a mouse button (Run is flagged remappable to both).
		//
		// Run also means walk-while-held, so "block = walk" still comes for free.
		const RE::BSFixedString kRun{ "Run" };

		// What is held during THIS batch of input, read from the batch itself.
		//
		// The engine puts a button into every batch for as long as it is down,
		// so "is it in here, pressed" is the whole question and nothing has to
		// be remembered between batches.
		//
		// Remembering was the bug. Alt+Tab with a key down and the game never
		// sends the release, so a flag set on press stayed set: RMB turned into
		// a block (or a special, for LMB) until that key was pressed again.
		// Asking the device is no better -- measured after an Alt+Tab, the
		// button's heldDownSecs stays above zero on both devices, and the
		// mouse's own state array stays down as well. The batch was the only
		// one of the four that was right every time.
		struct HeldInputs
		{
			bool lmb{ false };
			bool modifier{ false };
			bool blockKey{ false };
		};

		// A key of the player's own may be bound to nothing, so it is matched by
		// device and code. 256+ is the mouse, by the same numbering MCM Helper
		// uses.
		[[nodiscard]] RE::INPUT_DEVICE DeviceOf(std::uint32_t a_key)
		{
			return a_key >= 256 ? RE::INPUT_DEVICE::kMouse : RE::INPUT_DEVICE::kKeyboard;
		}
		[[nodiscard]] std::uint32_t CodeOf(std::uint32_t a_key)
		{
			return a_key >= 256 ? a_key - 256 : a_key;
		}
		[[nodiscard]] bool IsKey(const RE::ButtonEvent* a_btn, std::uint32_t a_key)
		{
			return a_key != kNoKey && a_btn->GetDevice() == DeviceOf(a_key) &&
			       a_btn->GetIDCode() == CodeOf(a_key);
		}

		// The modifier is the Run control, or the player's own key when one is
		// set.
		[[nodiscard]] bool IsModifier(const RE::ButtonEvent* a_btn)
		{
			const auto key = g_config.blockModifierKey;
			return key == kNoKey ? a_btn->QUserEvent() == kRun : IsKey(a_btn, key);
		}

		// Are the gameplay bindings the ones in force? Only there does RMB have
		// its name either: in any other context (dialogue, a menu that does not
		// pause) a key means what that context says.
		[[nodiscard]] bool InGameplayContext()
		{
			const auto* map = RE::ControlMap::GetSingleton();
			if (!map) {
				return false;
			}
			const auto& contexts = map->GetRuntimeData().contextPriorityStack;
			return !contexts.empty() &&
			       contexts.back() == RE::UserEvents::INPUT_CONTEXT_ID::kGameplay;
		}

		// The whole batch is read before any of it is acted on: when two buttons
		// land in the same frame their order in the chain is arbitrary, and
		// reading LMB while walking past RMB-first missed the special about half
		// the time (measured).
		[[nodiscard]] HeldInputs ReadHeld(RE::InputEvent* a_chain)
		{
			HeldInputs held;
			for (auto* e = a_chain; e; e = e->next) {
				const auto* btn = e->AsButtonEvent();
				if (!btn || !btn->IsPressed()) {
					continue;
				}
				held.lmb = held.lmb || btn->QUserEvent() == kRightAttack;
				held.modifier = held.modifier || IsModifier(btn);
				held.blockKey = held.blockKey || IsKey(btn, g_config.blockKey);
			}
			return held;
		}

		// How long both buttons must stay down for BFCO's tap special to become
		// its power special. BFCO splits those across two clips and the game
		// makes that same split itself when it owns the input; driving the clips
		// directly means making it here. MCO never uses this -- it has one
		// special and nothing to promote to.
		constexpr float kSpecialHoldSecs = 0.25F;

		[[nodiscard]] RE::TESObjectWEAP* AsWeapon(RE::TESForm* a_form)
		{
			return a_form ? a_form->As<RE::TESObjectWEAP>() : nullptr;
		}

		[[nodiscard]] float Stamina(RE::Actor* a_actor)
		{
			return a_actor->AsActorValueOwner()->GetActorValue(
				RE::ActorValue::kStamina);
		}

		// The stamina a mod asks for before a power attack. Mods put it where the
		// game chooses the attack: a stamina condition on the idle record that
		// sends the event, or on that record's parents (Combat Stamina
		// Requirements does). We send the event ourselves and so walked past it.
		//
		// Only those conditions are read, not the whole record: the rest of them
		// say which button, which direction and which weapon the game would take
		// it with, and answering those differently is what this mod is for.
		[[nodiscard]] bool IsStaminaCheck(const RE::TESConditionItem& a_item)
		{
			using Function = RE::FUNCTION_DATA::FunctionID;
			switch (a_item.data.functionData.function.get()) {
			case Function::kGetActorValue:
			case Function::kGetActorValuePercent:
			case Function::kGetBaseActorValue:
			case Function::kGetPermanentActorValue:
				break;
			default:
				return false;
			}
			// The value's number, kept in the pointer-sized parameter.
			return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(
					   a_item.data.functionData.params[0])) ==
			       static_cast<std::uint32_t>(RE::ActorValue::kStamina);
		}

		// Conditions joined by OR stand or fall together, so a group counts as one
		// check as soon as one of its members reads stamina.
		[[nodiscard]] bool StaminaChecksHold(const RE::TESIdleForm* a_record, RE::Actor* a_actor)
		{
			RE::ConditionCheckParams params(a_actor, nullptr);
			for (; a_record; a_record = a_record->parentIdle) {
				bool asks = false;
				bool holds = false;
				for (const auto* item = a_record->conditions.head; item; item = item->next) {
					asks = asks || IsStaminaCheck(*item);
					holds = holds || item->IsTrue(params);
					if (item->data.flags.isOR && item->next) {
						continue;
					}
					if (asks && !holds) {
						return false;
					}
					asks = holds = false;
				}
			}
			return true;
		}

		// The game's own records for the event we are about to send. A mod may
		// have several of them for one event (BFCO): any one that would let the
		// attack through is enough. No record at all asks for nothing.
		[[nodiscard]] bool GameAllowsStamina(RE::Actor* a_actor, const char* a_event, bool a_fists)
		{
			constexpr RE::FormID kFistPower = 0x000E3F3D;  // H2HRightHandPowerAttack
			// PowerAttack, DualPowerAttackRoot, DualAttackRoot: the event is on a child.
			constexpr std::array<RE::FormID, 3> kParents{ 0x000E8456, 0x0002E2F8, 0x00050CA5 };
			// The sprinting ones: one-handed, battleaxe and warhammer, greatsword.
			constexpr std::array<RE::FormID, 3> kSprint{ 0x000EC3CC, 0x000EC3CE, 0x000EC3CF };

			bool found = false;
			const auto passes = [&](const RE::TESIdleForm* a_record) {
				found = true;
				return StaminaChecksHold(a_record, a_actor);
			};
			for (const auto id : kSprint) {
				const auto* record = RE::TESForm::LookupByID<RE::TESIdleForm>(id);
				if (record && record->animEventName == a_event && passes(record)) {
					return true;
				}
			}
			for (const auto id : kParents) {
				const auto* parent = RE::TESForm::LookupByID<RE::TESIdleForm>(id);
				if (!parent || !parent->childIdles) {
					continue;
				}
				// PowerAttack is for a weapon. Fists have a record of their own.
				if (a_fists && id == kParents[0]) {
					continue;
				}
				for (const auto* form : *parent->childIdles) {
					const auto* child = form ? form->As<RE::TESIdleForm>() : nullptr;
					if (child && child->animEventName == a_event && passes(child)) {
						return true;
					}
				}
			}
			if (a_fists && !found) {
				if (const auto* record = RE::TESForm::LookupByID<RE::TESIdleForm>(kFistPower)) {
					return passes(record);
				}
			}
			return !found;
		}

		// Can the player afford a power attack right now? Gate on having any
		// stamina at all, not on the full cost.
		//
		// The exact cost is weapon weight x a game setting x perks x difficulty --
		// the same formula we deliberately do NOT reimplement (getting it wrong
		// would drain the wrong amount, and the engine already charges correctly
		// on its own). Requiring stamina > 0 needs none of it, and it is what
		// stops the reported bug: at a true zero the power attack no longer fires.
		// The engine still bills the real cost once it does; this only decides
		// whether it is allowed to start.
		[[nodiscard]] bool CanPowerAttack(RE::Actor* a_actor)
		{
			return Stamina(a_actor) > 0.0F;
		}

		// Point the actor's current attack data at a POWER attack, so the engine
		// charges stamina the way it does for a vanilla power attack.
		//
		// This is not deducting stamina ourselves -- measured: the engine charges
		// exactly when currentProcess->high->attackData carries the kPowerAttack
		// flag (WATCH log: power=true -> stamina drops; power=false -> nothing).
		// Firing a graph event plays the animation but never sets that data, so
		// the engine has no power attack to bill for. Handing it the data the
		// game itself would have selected lets it bill with its own formula --
		// weapon weight, perks, difficulty and all.
		//
		// The data is looked up from the race's own attack-data map, the same
		// table the game reads, keyed by the attack event name. If the exact
		// event is not a key (sprint/jump variants may not be), fall back to the
		// plain in-place power attack: the stamina multiplier is what matters and
		// it is shared across a weapon's power attacks.
		void SetPowerAttackData(RE::Actor* a_actor, const char* a_event)
		{
			auto* proc = a_actor->GetActorRuntimeData().currentProcess;
			auto* high = proc ? proc->high : nullptr;
			if (!high) {
				return;
			}
			auto* race = a_actor->GetRace();
			auto* map = race ? race->attackDataMap.get() : nullptr;
			if (!map) {
				return;
			}

			auto pick = [&](const char* key) -> RE::BGSAttackData* {
				auto it = map->attackDataMap.find(RE::BSFixedString(key));
				return it != map->attackDataMap.end() ? it->second.get() : nullptr;
			};

			RE::BGSAttackData* data = pick(a_event);
			if (!data || !data->data.flags.any(
					RE::AttackData::AttackFlag::kPowerAttack)) {
				data = pick("attackPowerStartInPlace");
			}
			if (data && data->data.flags.any(
					RE::AttackData::AttackFlag::kPowerAttack)) {
				high->attackData = RE::NiPointer<RE::BGSAttackData>(data);
			}
		}

		[[nodiscard]] bool HasAttackData(RE::Actor* a_actor)
		{
			const auto* proc = a_actor->GetActorRuntimeData().currentProcess;
			const auto* high = proc ? proc->high : nullptr;
			return high && high->attackData;
		}

		Framework g_framework = Framework::kMCO;
		bool      g_frameworkKnown = false;

		// BFCO's own "jump attack" toggle. We bypass BFCO's input handling
		// entirely -- it never sees the right-click -- so the toggle it enforces
		// there does not reach us, and a user who turned jump attacks off still
		// got them. Read the setting ourselves.
		bool g_bfcoJumpAttack = true;

		// Read it from MCM Helper's own file rather than from BFCO.
		//
		// BFCO pushes the value into a GlobalVariable that its DLL reads, which
		// would be the direct route -- but it is also BFCO's private plumbing,
		// with nothing naming which of Global00..Global07 holds what, and free to
		// change in any update. This file is the setting itself, the same one
		// BFCO reads with GetModSettingBool, so it stays true whatever BFCO does
		// internally.
		void ReadBFCOJumpSetting()
		{
			CSimpleIniA ini;
			ini.SetUnicode();  // MCM Helper writes UTF-8 with a BOM

			// What the user chose. Only exists once they have opened the MCM.
			if (ini.LoadFile(R"(Data\MCM\Settings\SCSI-ACTbfco-Main.ini)") >= 0) {
				g_bfcoJumpAttack =
					ini.GetBoolValue("Controls", "bJumpingAttack", true);
				return;
			}
			// Never opened it: BFCO's shipped default is what is in force.
			if (ini.LoadFile(
					R"(Data\MCM\Config\SCSI-ACTbfco-Main\settings.ini)") >= 0) {
				g_bfcoJumpAttack =
					ini.GetBoolValue("Controls", "bJumpingAttack", true);
				return;
			}
			g_bfcoJumpAttack = true;  // no BFCO at all; the flag goes unused
		}

		// Does the loaded graph declare this variable? The name alone does not
		// say which type it is, and each getter only answers for its own, so ask
		// all three -- any hit means the graph knows the name.
		[[nodiscard]] bool HasGraphVariable(RE::Actor* a_actor,
			const RE::BSFixedString& a_name)
		{
			float f{};
			if (a_actor->GetGraphVariableFloat(a_name, f)) {
				return true;
			}
			std::int32_t i{};
			if (a_actor->GetGraphVariableInt(a_name, i)) {
				return true;
			}
			bool b{};
			return a_actor->GetGraphVariableBool(a_name, b);
		}

		// Ask the GRAPH which framework is driving it, not the plugin list.
		//
		// The graph is what we actually fire events at, so it is the only thing
		// whose answer cannot be wrong: it reflects whoever won the behaviour
		// conflict, and it does not care what the plugin is called. Plugin names
		// fail on both counts -- MCO has forks under several names, and with
		// both frameworks installed the load order says nothing about which one
		// actually patched the graph.
		void EnsureFramework(RE::Actor* a_player)
		{
			if (g_frameworkKnown || !a_player || !a_player->Is3DLoaded()) {
				return;
			}
			// Static: no string building on hot paths, and these
			// hash once and are reused.
			static const RE::BSFixedString kProbe{ "Speed" };  // vanilla, 0_master
			static const RE::BSFixedString kBFCOVar{ "BFCO_IsJumping" };

			// A graph that is not answering yet returns false for everything,
			// which is indistinguishable from "BFCO is not installed" -- and we
			// would cache that wrong answer for the entire session. So make the
			// graph prove it is listening before believing a negative.
			if (!HasGraphVariable(a_player, kProbe)) {
				return;
			}

			// BFCO_IsJumping lives in 0_master, the root graph, so it answers the
			// same whatever the player is holding. A 1hm_behavior variable would
			// read as absent while unarmed and mis-detect on the spot -- and MCO
			// only patches 1hm_behavior, which is exactly why MCO cannot be the
			// one we test for.
			g_framework = HasGraphVariable(a_player, kBFCOVar) ? Framework::kBFCO
			                                                   : Framework::kMCO;
			g_frameworkKnown = true;
			SKSE::log::info("framework = {} (from graph variables)",
				g_framework == Framework::kBFCO ? "BFCO" : "MCO");
		}

		// Below this, movement input counts as standing still. Keyboard drives
		// moveInputVec to a clean 0 or +/-1, so the deadzone exists for the
		// stick's resting drift and for the frames where a released key is still
		// decaying toward zero.
		constexpr float kMoveDeadzone = 0.1F;

		// Which power attack the player's feet are asking for. Vanilla makes this
		// same choice itself when it owns the button; driving the graph directly
		// means making it here instead.
		[[nodiscard]] const char* DirectionalPowerEvent()
		{
			auto* controls = RE::PlayerControls::GetSingleton();
			if (!controls) {
				return "attackPowerStartInPlace";
			}
			// moveInputVec is the movement request the game itself acts on, not a
			// key state: it is already keybind- and gamepad-agnostic, so reading
			// WASD scancodes would only reproduce it worse.
			// +y = forward, +x = right (the convention MCO reads for its own
			// directional attacks).
			const auto& vec = controls->data.moveInputVec;
			const float ax = std::fabs(vec.x);
			const float ay = std::fabs(vec.y);
			if (ax < kMoveDeadzone && ay < kMoveDeadzone) {
				return "attackPowerStartInPlace";
			}
			// Diagonals resolve to whichever axis is asking louder; an exact tie
			// goes forward, which is what vanilla favours.
			if (ay >= ax) {
				return vec.y > 0.0F ? "attackPowerStartForward"
				                    : "attackPowerStartBackward";
			}
			return vec.x > 0.0F ? "attackPowerStartRight" : "attackPowerStartLeft";
		}

		[[nodiscard]] bool InFirstPerson()
		{
			const auto* camera = RE::PlayerCamera::GetSingleton();
			return camera && camera->IsInFirstPerson();
		}

		// The sprinting power attack the game itself would start now, or nullptr
		// when it would start none (no Critical Charge / Great Critical Charge).
		//
		// The game keeps that choice in its idle records: one per weapon group,
		// each with its own event and its own perk condition (measured with the
		// game's own power attack action: _Sprint one-handed, _2HMSprint for the
		// greatsword, _2HWSprint for the battleaxe and warhammer, and an ordinary
		// power attack without the perk). So the records are asked rather than
		// the perks: whatever a perk overhaul changed or added there is followed,
		// with no form of ours to keep up to date.
		//
		// BFCO is the exception. Its own records send _Sprint for every weapon
		// and ask for no perk, and _2HMSprint is its jump attack.
		//
		// Fists always get theirs: the game has no record for them, and so no perk
		// that could ever give it to them.
		//
		// bSprintPowerAttackNeedsPerk=false leaves the records out: the weapon
		// alone picks the event.
		[[nodiscard]] const char* SprintPowerEvent(RE::Actor* a_player)
		{
			if (g_framework == Framework::kBFCO || GetStance(a_player) == Stance::kUnarmed) {
				return "attackPowerStart_Sprint";
			}
			if (!g_config.sprintNeedsPerk) {
				const auto* weapon = AsWeapon(a_player->GetEquippedObject(false));
				switch (weapon ? weapon->GetWeaponType() : RE::WEAPON_TYPE::kOneHandSword) {
				case RE::WEAPON_TYPE::kTwoHandSword:
					return "attackPowerStart_2HMSprint";
				case RE::WEAPON_TYPE::kTwoHandAxe:
					return "attackPowerStart_2HWSprint";
				default:
					return "attackPowerStart_Sprint";
				}
			}
			// AttackRightPowerForwardSprinting (Skyrim.esm). The other weapon
			// groups' records are its siblings.
			constexpr RE::FormID kOneHandedSprintPower = 0x000EC3CC;
			auto* record = RE::TESForm::LookupByID<RE::TESIdleForm>(kOneHandedSprintPower);
			auto* siblings = record && record->parentIdle ? record->parentIdle->childIdles : nullptr;
			if (!siblings) {
				SKSE::log::warn("the game's sprinting power attack records were not found");
				return nullptr;
			}
			for (auto* form : *siblings) {
				auto* idle = form ? form->As<RE::TESIdleForm>() : nullptr;
				if (idle && std::strstr(idle->animEventName.c_str(), "Sprint") &&
				    idle->CheckConditions(a_player, nullptr, false)) {
					return idle->animEventName.c_str();
				}
			}
			return nullptr;
		}
	}

	// ---------------------------------------------------------------- stance --
	Stance GetStance(RE::Actor* a_player)
	{
		if (!a_player) {
			return Stance::kPassthrough;
		}

		auto* right = a_player->GetEquippedObject(false);
		auto* left = a_player->GetEquippedObject(true);

		// Right hand decides everything. A spell/staff/bow in the right hand is
		// not our business -- leave those controls exactly as vanilla.
		if (right) {
			auto* weap = AsWeapon(right);
			if (!weap) {
				return Stance::kPassthrough;  // spell, scroll, anything non-weapon
			}
			switch (weap->GetWeaponType()) {
			case RE::WEAPON_TYPE::kBow:
			case RE::WEAPON_TYPE::kCrossbow:
			case RE::WEAPON_TYPE::kStaff:
				return Stance::kPassthrough;
			case RE::WEAPON_TYPE::kTwoHandSword:
			case RE::WEAPON_TYPE::kTwoHandAxe:
				return Stance::kTwoHanded;
			default:
				break;  // one-handed melee
			}

			auto* leftWeap = AsWeapon(left);
			if (leftWeap && leftWeap->IsMelee() &&
			    leftWeap->GetWeaponType() != RE::WEAPON_TYPE::kStaff) {
				return Stance::kDualWield;
			}
			return Stance::kOneHanded;
		}

		// Empty right hand: fists, unless the left hand is casting.
		if (left && !AsWeapon(left) && !left->As<RE::TESObjectARMO>()) {
			return Stance::kPassthrough;  // left-hand spell only -> vanilla
		}
		return Stance::kUnarmed;
	}

	OffHand GetOffHand(RE::Actor* a_player)
	{
		if (!a_player) {
			return OffHand::kEmpty;
		}
		auto* left = a_player->GetEquippedObject(true);
		if (!left) {
			return OffHand::kEmpty;
		}
		if (left->As<RE::TESObjectARMO>()) {
			return OffHand::kShield;
		}
		if (left->As<RE::TESObjectLIGH>()) {
			return OffHand::kTorch;
		}
		if (auto* weap = AsWeapon(left)) {
			return weap->GetWeaponType() == RE::WEAPON_TYPE::kStaff ? OffHand::kMagic
			                                                        : OffHand::kWeapon;
		}
		// SpellItem / ScrollItem
		return OffHand::kMagic;
	}

	bool LeftHandAttacks(RE::Actor* a_player)
	{
		if (!a_player) {
			return false;
		}
		if (a_player->IsOnMount()) {
			return true;
		}
		// The transformation itself sets this one (werewolf, vampire lord).
		if (auto* mc = RE::MenuControls::GetSingleton(); mc && mc->InBeastForm()) {
			return true;
		}
		// A modded form that only swaps the race never touches that flag.
		// "Unplayable" alone would also match every vanilla vampire, and those
		// keep the player's own face -- a creature race has none.
		auto* race = a_player->GetRace();
		return race && !race->GetPlayable() &&
		       !race->data.flags.any(RE::RACE_DATA::Flag::kFaceGenHead);
	}

	// Would the game's left-hand control do something else than block? Then the
	// block key has to raise the guard itself.
	bool NeedsOwnGuard(RE::Actor* a_player)
	{
		const auto stance = GetStance(a_player);
		if (stance == Stance::kPassthrough || stance == Stance::kTwoHanded ||
		    LeftHandAttacks(a_player)) {
			return false;
		}
		const auto off = GetOffHand(a_player);
		return off == OffHand::kMagic || off == OffHand::kWeapon;
	}

	// ---------------------------------------------------------------- config --
	Config Config::Load()
	{
		Config cfg;
		CSimpleIniA ini;
		ini.SetUnicode();
		if (ini.LoadFile(kIniPath) < 0) {
			return cfg;  // no file -> shipping defaults, which is the point
		}
		cfg.enabled = ini.GetBoolValue("General", "bEnabled", cfg.enabled);
		cfg.directionalPowerAttack = ini.GetBoolValue(
			"Controls", "bDirectionalPowerAttack", cfg.directionalPowerAttack);
		for (const auto& sw : { kFirstPerson, kSprintNeedsPerk }) {
			cfg.*sw.value = ini.GetBoolValue(sw.section, sw.key, cfg.*sw.value);
		}
		// Empty (or absent) means "no key of my own", which is what the mod has
		// always done -- so an untouched INI changes nothing. -1 is the sentinel
		// for that because 0 is a real scancode.
		const auto readKey = [&](const char* a_name) {
			const long key = ini.GetLongValue("Controls", a_name, -1);
			if (key >= 0 && key <= 265) {
				return static_cast<std::uint32_t>(key);
			}
			if (key != -1) {
				// Out of range: say so and leave it out, rather than silently
				// binding a key that cannot exist.
				SKSE::log::warn("{}={} is out of range (0-255 keyboard, 256-265 mouse): ignored",
					a_name, key);
			}
			return kNoKey;
		};
		cfg.blockModifierKey = readKey("iBlockModifier");
		cfg.blockKey = readKey("iBlockKey");
		if (!CanBeBlockKey(cfg.blockKey)) {
			SKSE::log::warn("iBlockKey={} is an attack button: ignored", cfg.blockKey);
			cfg.blockKey = kNoKey;
		}
		cfg.debugLog = ini.GetBoolValue("General", "bDebugLog", cfg.debugLog);
		return cfg;
	}

	// Only this key is written. The file's comments and its other lines stay as
	// the player left them.
	static void Save(const char* a_section, const char* a_key, const std::string& a_value)
	{
		CSimpleIniA ini;
		ini.SetUnicode();
		std::error_code error;
		if (std::filesystem::exists(kIniPath, error) && ini.LoadFile(kIniPath) < 0) {
			SKSE::log::error("ForHonorPowerAttack.ini could not be read: not saved");
			return;
		}
		ini.SetValue(a_section, a_key, a_value.c_str());
		std::string text;
		if (ini.Save(text) < 0) {
			SKSE::log::error("ForHonorPowerAttack.ini could not be written: not saved");
			return;
		}
		std::ofstream file(kIniPath, std::ios::binary | std::ios::trunc);
		file << text;
		file.close();
		if (file) {
			SKSE::log::info("{}={} saved to ForHonorPowerAttack.ini", a_key, a_value);
		} else {
			SKSE::log::error("ForHonorPowerAttack.ini could not be written");
		}
	}

	bool Get(const Switch& a_switch) { return g_config.*a_switch.value; }

	void Set(const Switch& a_switch, bool a_on)
	{
		g_config.*a_switch.value = a_on;
		Save(a_switch.section, a_switch.key, a_on ? "true" : "false");
	}

	std::uint32_t BlockKey() { return g_config.blockKey; }

	void SetBlockKey(std::uint32_t a_key)
	{
		if (!CanBeBlockKey(a_key)) {
			return;
		}
		g_config.blockKey = a_key;
		Save("Controls", "iBlockKey", a_key == kNoKey ? "" : std::to_string(a_key));
	}

	std::string_view BoundControl(std::uint32_t a_key)
	{
		const auto* map = RE::ControlMap::GetSingleton();
		return map && a_key != kNoKey ? map->GetUserEventName(CodeOf(a_key), DeviceOf(a_key))
		                              : std::string_view{};
	}

	bool CanBeBlockKey(std::uint32_t a_key)
	{
		const auto bound = BoundControl(a_key);
		return bound != kRightAttack.c_str() && bound != kLeftAttack.c_str();
	}

	std::string KeyName(std::uint32_t a_key)
	{
		RE::BSFixedString name;
		const auto*       devices = RE::BSInputDeviceManager::GetSingleton();
		if (devices && devices->GetButtonNameFromID(DeviceOf(a_key),
						   static_cast<std::int32_t>(CodeOf(a_key)), name) &&
			!name.empty()) {
			return name.c_str();
		}
		return "key " + std::to_string(a_key);
	}

	// --------------------------------------------------------------- actions --
	bool FirePowerAttack(RE::Actor* a_player)
	{
		// Just ask the behaviour for a power attack and let it work out the
		// rest.
		//
		// Faking the button press was the wrong tool. It has to reproduce, by
		// hand, every rule the game already knows -- open vs promote, how long a
		// hold is, which frame the promotion window opens on, when a Down turns
		// into a queued combo -- all on the same button the player is physically
		// holding, so the two fight. Six builds went into that fight.
		//
		// The graph event has none of those problems: no button, nothing to
		// conflict with, no timing to reproduce. Stamina and perks still resolve
		// correctly through it (measured, both here and on the forced special).
		//
		// Each variant is its own event and means exactly what it says: the
		// in-place one will not become the sprint attack, and none of them will
		// become a directional swing on their own. The undirected
		// "attackPowerStart" looked like the tidier choice and did nothing at
		// all. Every name here was taken from the behaviour's own event table
		// (verified present in 0_master.hkx) rather than guessed from the
		// pattern -- attackPowerStart_Sprint breaks it anyway, underscored where
		// every sibling is camelCase.
		//
		// a_player is the caller's, already checked for 3D.

		// Out of stamina: no power attack, same as vanilla. The RMB press is
		// still swallowed by the caller, so nothing happens -- the player can
		// still light-attack with LMB.
		if (!CanPowerAttack(a_player)) {
			return false;
		}

		// Airborne first, then sprinting: both are commitments that outrank any
		// direction, and you can be sprinting and airborne at once -- a jump
		// attack is what that should be.
		//
		// The jump power attack is BFCO's own move, and its entry event is a
		// vanilla name BFCO repurposed rather than anything it could be guessed
		// from: attackPowerStart_2HMSprint -> Bfco_JumpAttackPower_State (read
		// out of bfco/1hm_behavior/#4786). Vanilla and MCO have no jump attack,
		// so there it is simply rejected and nothing happens, which is right --
		// no framework check needed.
		const bool midair = a_player->IsInMidair();
		// Sprinting without the perk is an ordinary power attack, as in vanilla
		// (bSprintPowerAttackNeedsPerk).
		const char* const sprint =
			!midair && a_player->AsActorState()->IsSprinting() ? SprintPowerEvent(a_player)
			                                                   : nullptr;
		// First person is the vanilla graph: MCO patches the third-person one
		// only (BFCO brings its own for both). There the in-place event asks for
		// a weapon in the right hand, and fists have one of their own, sprinting
		// or not.
		const bool vanillaGraph = g_framework != Framework::kBFCO && InFirstPerson();
		const bool vanillaFists =
			vanillaGraph && !midair && GetStance(a_player) == Stance::kUnarmed;
		const char* const ev = midair                            ? "attackPowerStart_2HMSprint"
		                       : vanillaFists                    ? "attackPowerStartForwardH2HRightHand"
		                       : sprint                          ? sprint
		                       : g_config.directionalPowerAttack ? DirectionalPowerEvent()
		                                                         : "attackPowerStartInPlace";

		if (!GameAllowsStamina(a_player, ev, GetStance(a_player) == Stance::kUnarmed)) {
			SKSE::log::debug("power attack -> none ({}: below the stamina the game's record asks for)", ev);
			return false;
		}

		if (midair) {
			// The jump attack is BFCO's, and so is the switch that turns it off.
			// Nothing else in the graph would stop us here: we drive the clips
			// straight, past the input handling where BFCO enforces this.
			if (g_framework == Framework::kBFCO && !g_bfcoJumpAttack) {
				SKSE::log::debug("power attack -> none (BFCO jump attack is off)");
				return false;
			}

			// BFCO cuts the jump short to attack out of it, and the attack event
			// is refused until that happens. Watching the graph during a working
			// jump power attack (vanilla input) against three ordinary jumps
			// makes the difference unmistakable:
			//
			//   ordinary jump  JumpDirectionalStart -> JumpFallDirectional
			//                                       -> JumpLandDirectional   (~0.7s)
			//   jump attack    JumpDirectionalStart -> BfcoJumpStop
			//                                       -> attackPowerStart_2HMSprint
			//
			// No fall, no land, and it ends at 0.21s -- BfcoJumpStop is not the
			// jump ending on its own, it is BFCO ending it. (It reads as a landing
			// if you only ever see the one sample; the ordinary jumps are what
			// rule that out.)
			//
			// BFCO runs this off the real attack button, which it never sees from
			// us -- RMB is swallowed long before. So the sequence gets reproduced,
			// not triggered.
			a_player->NotifyAnimationGraph("BfcoJumpStop");
		}
		// "accepted" only means a transition was wired for the event from the
		// current state -- the graph will happily accept an event and then play
		// something else. But a REJECTION is conclusive: no transition, so
		// nothing happened at all.
		//
		// Which is exactly what makes one retry safe here, and only here. Firing
		// a second event at an ACCEPTED one means fighting the animation it
		// already started -- that is what broke the MCO special. After a
		// rejection there is nothing to fight.
		// The vanilla graph promotes a sprinting power attack from the sprinting
		// attack and from nothing else (MCO adds the direct way in). Sent alone it
		// even comes back accepted, and nothing plays (measured), so the attack is
		// opened first rather than on a rejection.
		if (vanillaGraph && sprint && ev == sprint) {
			const bool opened = a_player->NotifyAnimationGraph("attackStartSprint");
			SKSE::log::debug("first person: attackStartSprint (accepted={})", opened);
		}
		// Hand the engine a power attackData BEFORE the event, so its own stamina
		// charge has something to bill against when the animation plays.
		SetPowerAttackData(a_player, ev);
		bool ok = a_player->NotifyAnimationGraph(ev);
		SKSE::log::debug("power attack -> {} (accepted={})", ev, ok);

		// A rejection has two very different causes and the return value cannot
		// tell them apart:
		//
		//   idle          -- the graph PROMOTES an attack into a power attack
		//                    rather than starting one, so with nothing in flight
		//                    there is nothing to promote and the event is
		//                    dropped. Opening an attack first fixes it.
		//   already busy  -- mid-swing, the window for another power attack is
		//                    simply shut.
		//
		// Only the first one wants attackStart. Firing it while busy queues a
		// NORMAL attack instead -- measured on BFCO: every mid-swing retry landed
		// attackStart(accepted=true) then the power event rejected again, i.e. a
		// plain attack where the player asked for a power one. That is the old
		// "an extra normal attack follows the power attack" bug, walked straight
		// back in.
		//
		// Do NOT be tempted to drop the condition and just always open an attack
		// first, however canonical that shape looks -- the ESP-era right-click
		// power attack mods all did it that way, and it was tried here behind a
		// switch. It fails outright: normal attacks come out alternating with the
		// power attacks, because attackStart opens a swing the power event does
		// not always promote. attackStart is only safe once the power event has
		// PROVEN it has nowhere to go.
		//
		// So ask the actor, not the graph. kNone is the only state that means
		// idle; everything else is some phase of an attack already underway.
		//
		// Midair counts as idle here. Excluding it was a guess, and the log said
		// so plainly: a jump press logged "busy (attackState=0)" -- kNone, the
		// state that MEANS idle -- because the exclusion had already ruled it
		// out. A jump with no attack in flight has nothing to promote either, so
		// it wants the same open-then-promote as standing does.
		const bool idle =
			a_player->AsActorState()->GetAttackState() == RE::ATTACK_STATE_ENUM::kNone;
		if (!ok && idle) {
			const bool opened = a_player->NotifyAnimationGraph("attackStart");
			if (opened) {
				ok = a_player->NotifyAnimationGraph(ev);
			}
			SKSE::log::debug("  rejected+idle -> attackStart(accepted={}) then {} "
			                 "(accepted={})",
				opened, ev, ok);
		} else if (!ok) {
			SKSE::log::debug("  rejected, but busy (attackState={}) -- dropped",
				static_cast<int>(a_player->AsActorState()->GetAttackState()));
		}
		return ok;
	}

	bool ForceSpecialAttack(RE::Actor* a_player, Stance a_stance, bool a_power)
	{
		// Neither framework's "special" is a new state: both hijack a vanilla
		// dual-wield clip and swap the animation. That is why forcing one works
		// at all -- vanilla simply never fires that clip with a shield in the
		// off-hand, but nothing about the clip is gated on the off-hand, so
		// firing its entry event straight at the graph reaches it anyway.
		//
		// What they do NOT share is WHICH clip, and that is the whole problem:
		//   BFCO  hijacks two, splitting tap and hold between them.
		//   MCO   hijacks one (the weapon art) and chooses its entry event by
		//         weapon type instead -- one-handed enters on
		//         attackPowerStartDualWield, two-handed on attackStartDualWield
		//         (Attack_DXP.esp). There is no tap/hold split because MCO has
		//         no second special to split into.
		//
		// Send the wrong one and the graph does not complain: it accepts the
		// event and starts something else, which then blocks the right event
		// from landing. That is exactly how this broke on MCO -- the BFCO tap
		// event fired first and the correct one arrived to find an attack
		// already underway.
		//
		// a_player is the caller's, already checked for 3D.

		// Same stamina rule as the ordinary power attack: none, no special.
		if (!CanPowerAttack(a_player)) {
			return false;
		}

		// Deliberately no default: a new framework then fails to compile here
		// rather than silently firing BFCO's events at it.
		const char* ev = nullptr;
		switch (g_framework) {
		case Framework::kMCO:
			ev = (a_stance == Stance::kTwoHanded) ? "attackStartDualWield"
			                                      : "attackPowerStartDualWield";
			break;
		case Framework::kBFCO:
			ev = a_power ? "attackPowerStartDualWield" : "attackStartDualWield";
			break;
		}
		if (!ev) {
			return false;
		}
		if (!GameAllowsStamina(a_player, ev, false)) {
			SKSE::log::debug("forced special -> none ({}: below the stamina the game's record asks for)", ev);
			return false;
		}

		// Hand the engine a power attackData so it bills stamina, the same way
		// the ordinary power attack does -- otherwise the special charges only
		// when the graph happens to have set power data itself (measured: the
		// hold special charged, the tap special did not).
		SetPowerAttackData(a_player, ev);
		const bool ok = a_player->NotifyAnimationGraph(ev);
		SKSE::log::debug("forced special -> {} (accepted={})", ev, ok);
		return ok;
	}


	// ---------------------------------------------------------- input handler --
	InputHandler* InputHandler::GetSingleton()
	{
		static InputHandler singleton;
		return &singleton;
	}

	void InputHandler::Register()
	{
		// NOT an AddEventSink: MenuControls and PlayerControls are themselves
		// BSTEventSink<InputEvent*> registered at game init, so a sink added at
		// kDataLoaded always runs AFTER the game already consumed the chain --
		// blanking userEvent there changes nothing (measured: sink registered,
		// zero effect). Hooking MenuControls::ProcessEvent puts us in front of
		// the game's own handlers, which is the only place suppression works.
		REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_MenuControls[0] };
		MenuControlsHook::func =
			vtbl.write_vfunc(0x1, MenuControlsHook::thunk);  // ProcessEvent
		SKSE::log::info("MenuControls::ProcessEvent hook installed");
	}

	RE::BSEventNotifyControl MenuControlsHook::thunk(
		RE::MenuControls* a_this, RE::InputEvent* const* a_event,
		RE::BSTEventSource<RE::InputEvent*>* a_source)
	{
		// Rewrite the chain first, then let the game read the edited version.
		InputHandler::GetSingleton()->ProcessEvent(a_event, a_source);
		return func(a_this, a_event, a_source);
	}

	void InputHandler::Reset()
	{
		// Must clear every member declared in the header's state block.
		_rmbPassedThrough = false;
		_specialArmed = false;
		_specialHeld = 0.0F;
		LowerGuard();  // clears _guardRaised
		_sinceRaise = 0.0F;
		_keyOwner = KeyOwner::kNobody;
		_blockKey = BlockKeyState::kThrough;
		_powerWaits = false;
		_attackSeen = false;
		_waited = 0.0F;
		// Nothing to release: we no longer inject button presses at all, so no
		// synthetic press can survive a load (satisfied
		// by construction now, not by cleanup).
	}

	void InputHandler::Tick(float a_delta)
	{
		_sinceRaise += a_delta;
		if (_blockKey == BlockKeyState::kAway || _powerWaits) {
			GuardTick(a_delta);
		}

		// BFCO's forced-special promotion (shield/torch/spell off-hand only).
		// The tap variant already fired on the press; holding both buttons past
		// the window upgrades it to the power variant, mirroring how the game
		// promotes a normal swing rather than starting a power attack outright.
		// Never armed on MCO -- see ProcessEvent.
		if (!_specialArmed) {
			return;
		}
		_specialHeld += a_delta;
		if (_specialHeld < kSpecialHoldSecs) {
			return;
		}
		_specialArmed = false;

		// The validity check now lives here: ForceSpecialAttack trusts its
		// caller, and this is the one caller that does not already hold a
		// checked player.
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->Is3DLoaded()) {
			return;
		}
		ForceSpecialAttack(player, GetStance(player), true);
	}

	RE::BSEventNotifyControl InputHandler::ProcessEvent(
		RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*)
	{
		if (!a_event || !g_config.enabled) {
			return RE::BSEventNotifyControl::kContinue;
		}

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->Is3DLoaded()) {
			return RE::BSEventNotifyControl::kContinue;
		}

		// A menu is open. This hook keeps running regardless, and firing a graph
		// event from under a menu got the power attack queued and played the
		// instant the menu closed (measured).
		//
		// GameIsPaused, NOT ControlMap::IsFightingControlsEnabled. The latter
		// reads like the better question -- "can the player attack right now" --
		// and it is wrong: it comes back FALSE in ordinary play (measured, and it
		// took the whole mod down with it, RMB falling through to block). The
		// pause count is a menu fact and nothing else gets to lie about it.
		auto* ui = RE::UI::GetSingleton();
		const bool paused = !ui || ui->GameIsPaused();
		// Transitions only: this runs on every input event and the answer is
		// almost always the same one.
		static bool s_lastPaused = false;
		if (paused != s_lastPaused) {
			SKSE::log::debug("game paused -> {}", paused);
			s_lastPaused = paused;
		}
		if (paused) {
			// Drop what was in flight too. A promotion still armed would go off
			// the moment the menu closes -- the same bug wearing a different hat.
			Reset();
			return RE::BSEventNotifyControl::kContinue;
		}

		// Resolve the framework here rather than at kDataLoaded: graph variables
		// only exist once the player's behaviour graph is live. Costs three
		// lookups exactly once per session.
		EnsureFramework(player);

		const auto stance = GetStance(player);
		if (stance == Stance::kPassthrough) {
			HandleBlockKey(*a_event, player);
			return RE::BSEventNotifyControl::kContinue;  // bows / spells: vanilla
		}
		const auto off = GetOffHand(player);
		const auto held = ReadHeld(*a_event);

		for (auto* e = *a_event; e; e = e->next) {
			auto* btn = e->AsButtonEvent();
			if (!btn) {
				continue;
			}
			const auto& user = btn->QUserEvent();

			if (IsKey(btn, g_config.blockKey)) {
				continue;  // HandleBlockKey's, whatever it is bound to
			}

			if (user == kLeftAttack) {  // RMB: the only button we act on
				// Never a gamepad. The whole scheme hangs off Run as the block
				// modifier, and controlmap.txt gives Run no gamepad binding at
				// all -- worse, its gamepad remap flag is 0, so the player cannot
				// add one. Remapping the pad's block trigger would take blocking
				// away with nothing to give it back.
				//
				// A pad already has attack and block on separate triggers, which
				// is the problem this mod exists to solve on mouse. There is
				// nothing here for it.
				if (btn->GetDevice() == RE::INPUT_DEVICE::kGamepad) {
					continue;
				}
				// With a block key the modifier has one use left: that key does not
				// cast, so modifier + RMB still does.
				const bool modifier = held.modifier &&
				                      (g_config.blockKey == kNoKey ||
				                       (off == OffHand::kMagic && !held.blockKey));
				HandleRMB(btn, player, stance, off, held.lmb, modifier, held.blockKey);
				continue;
			}

			if (user == kRightAttack && btn->IsUp()) {  // LMB
				// The pair is broken, so stop watching for the promotion. Nothing
				// to swallow:
				// the power attack no longer drives the player's own attack
				// button, so their input cannot collide with ours. LMB is theirs,
				// start to finish.
				_specialArmed = false;
			}
		}
		// After the buttons: a power attack thrown in this very batch has to hold
		// the key back from it.
		HandleBlockKey(*a_event, player);
		return RE::BSEventNotifyControl::kContinue;
	}

	void InputHandler::HandleBlockKey(RE::InputEvent* a_chain, RE::Actor* a_player)
	{
		if (g_config.blockKey == kNoKey || !InGameplayContext()) {
			LowerGuard();
			return;
		}
		bool pressed = false;
		for (auto* e = a_chain; e; e = e->next) {
			auto* btn = e->AsButtonEvent();
			if (!btn || !IsKey(btn, g_config.blockKey)) {
				continue;
			}
			if (btn->IsDown() || btn->IsUp()) {
				_blockKey = BlockKeyState::kThrough;
				SKSE::log::debug("block key {}", btn->IsDown() ? "down" : "up");
			}
			if (btn->IsDown() || (btn->IsPressed() && _keyOwner == KeyOwner::kNobody)) {
				_keyOwner = NeedsOwnGuard(a_player) ? KeyOwner::kUs : KeyOwner::kGame;
			}
			if (_keyOwner == KeyOwner::kUs) {
				pressed = btn->IsPressed();
				if (btn->IsDown() && !a_player->AsActorState()->IsWeaponDrawn()) {
					a_player->DrawWeaponMagicHands(true);  // as the game's own control does
				}
				btn->SetUserEvent("");
				continue;
			}
			if (btn->IsUp()) {
				_keyOwner = KeyOwner::kNobody;
			}
			switch (_blockKey) {
			case BlockKeyState::kThrough:
				break;
			case BlockKeyState::kLetGo:
				btn->GetRuntimeData().value = 0.0F;
				_blockKey = BlockKeyState::kAway;
				break;
			case BlockKeyState::kAway:
				btn->SetUserEvent("");
				continue;
			case BlockKeyState::kPressAgain:
				btn->GetRuntimeData().heldDownSecs = 0.0F;
				_blockKey = BlockKeyState::kThrough;
				break;
			}
			btn->SetUserEvent(kLeftAttack);
		}

		if (_keyOwner != KeyOwner::kUs) {
			return;
		}
		// Not in this batch means not down (see HeldInputs), so a release that
		// never came cannot leave the guard up.
		if (!pressed) {
			LowerGuard();
			_keyOwner = KeyOwner::kNobody;
			return;
		}
		if (_blockKey == BlockKeyState::kPressAgain) {
			_blockKey = BlockKeyState::kThrough;
		}
		if (_blockKey == BlockKeyState::kThrough) {
			RaiseGuard(a_player);
		} else {
			LowerGuard();
			_blockKey = BlockKeyState::kAway;
		}
	}

	// Called for as long as the key is down, so the guard also comes back after
	// whatever ended it (a stagger, an attack), as it does in the game.
	void InputHandler::RaiseGuard(RE::Actor* a_player)
	{
		// The graph needs a moment to answer, and may refuse for a while.
		constexpr float kAskAgainSecs = 0.1F;
		static const RE::BSFixedString kBlockStart{ "blockStart" };

		auto* state = a_player->AsActorState();
		if (state->GetWeaponState() != RE::WEAPON_STATE::kDrawn) {
			LowerGuard();
			return;
		}
		if (_guardRaised && (a_player->IsBlocking() || _sinceRaise < kAskAgainSecs)) {
			return;
		}
		// The left hand finishes its spell first.
		const auto* caster = a_player->GetMagicCaster(RE::MagicSystem::CastingSource::kLeftHand);
		if (caster && caster->state.get() != RE::MagicCaster::State::kNone) {
			return;
		}
		state->actorState2.wantBlocking = 1;
		const bool ok = a_player->NotifyAnimationGraph(kBlockStart);
		if (!_guardRaised) {
			SKSE::log::debug("guard up (accepted={})", ok);
		}
		_guardRaised = true;
		_sinceRaise = 0.0F;
	}

	void InputHandler::LowerGuard()
	{
		if (!_guardRaised) {
			return;
		}
		_guardRaised = false;
		static const RE::BSFixedString kBlockStop{ "blockStop" };
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->Is3DLoaded()) {
			return;
		}
		player->AsActorState()->actorState2.wantBlocking = 0;
		const bool ok = player->NotifyAnimationGraph(kBlockStop);
		SKSE::log::debug("guard down (accepted={})", ok);
	}

	void InputHandler::GuardTick(float a_delta)
	{
		// Neither wait may last for ever: a guard some other mod keeps up, and an
		// attack that was accepted but never played.
		constexpr float kGuardLimitSecs = 0.6F;
		constexpr float kAttackLimitSecs = 2.0F;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->Is3DLoaded()) {
			return;
		}
		const auto* state = player->AsActorState();
		_waited += a_delta;
		if (_powerWaits) {
			// Down in the graph too, about 0.2s after the release: MCO, BFCO and
			// the vanilla first person play the attack from there, and drop one
			// that comes while the guard is still going down (measured in first
			// person).
			if (!player->IsBlocking()) {
				_powerWaits = false;
				StartPowerAttack(player);
			} else if (_waited > kGuardLimitSecs) {
				_powerWaits = false;
				_blockKey = BlockKeyState::kPressAgain;
				SKSE::log::debug("the guard did not go down: no power attack");
			}
			return;
		}
		// The attack data is there from the event on and the game clears it when
		// the attack ends. The attack state alone starts too late: with NBTP it
		// stays kNone through the wind-up (measured).
		const bool swinging = state->GetAttackState() != RE::ATTACK_STATE_ENUM::kNone;
		_attackSeen = _attackSeen || swinging;
		if (!swinging && (!HasAttackData(player) || (!_attackSeen && _waited > kAttackLimitSecs))) {
			SKSE::log::debug("block key back after {:.2f}s (attackSeen={})", _waited, _attackSeen);
			_blockKey = BlockKeyState::kPressAgain;
		}
	}

	void InputHandler::StartPowerAttack(RE::Actor* a_player)
	{
		const bool started = FirePowerAttack(a_player);
		if (_blockKey == BlockKeyState::kThrough) {
			return;  // no guard to give back
		}
		// Another power attack before the guard is back moves the wait to that one.
		_blockKey = started ? BlockKeyState::kAway : BlockKeyState::kPressAgain;
		_attackSeen = false;
		_waited = 0.0F;
	}

	void InputHandler::HandleRMB(RE::ButtonEvent* a_btn, RE::Actor* a_player,
		Stance a_stance, OffHand a_off, bool a_lmbHeld, bool a_modHeld, bool a_blockKeyHeld)
	{
		// Which states the framework will special in on its own. BFCO documents
		// its special as "[key M1+M2]" for dw & 2hm & h2h & 1hmOnly, and MCO's
		// weapon art lands in the same places -- an off-hand shield/torch/spell
		// has no special at all (BFCO's 1hm-Shd ships only ShdBash/ShdPowerBash).
		// Forwarding RMB in those states buys nothing and costs everything: the
		// game just starts blocking, which is what this mod exists to remove. So
		// only the states a framework can actually special in ever see a real RMB;
		// the rest go through ForceSpecialAttack.
		const bool canSpecial =
			(a_off == OffHand::kEmpty || a_off == OffHand::kWeapon);

		if (a_btn->IsDown()) {
			// Decide ONCE per press whether this one is ours or the game's; the
			// rest of the press follows that decision so a forwarded press always
			// keeps its release.
			const bool leftAttacks = LeftHandAttacks(a_player);
			const bool viewOff = !g_config.firstPerson && InFirstPerson();
			_rmbPassedThrough = leftAttacks ||             // mounted / beast form
			                    viewOff ||                 // bFirstPerson=false
			                    a_modHeld ||               // mod+RMB: block/cast
			                    (canSpecial && a_lmbHeld);  // LMB down: special

			if (!_rmbPassedThrough && a_lmbHeld) {
				// LMB+RMB in a state the game refuses to special in (shield/
				// torch/spell off-hand). Forwarding RMB here would only start a
				// block, so drive the clip directly.
				//
				// Fire the TAP variant right now and let a sustained hold promote
				// it, exactly like the game promotes a normal swing into a power
				// attack. Waiting first to find out whether it was a tap does not
				// work: by the time the window elapses the LMB swing is already
				// underway and the graph rejects the dual-wield event outright
				// (measured -- delaying broke BOTH variants that previously fired
				// instantly).
				ForceSpecialAttack(a_player, a_stance, false);
				// BFCO fires its tap special now and promotes to the power one if
				// the buttons stay down. MCO has a single special, already fired
				// above, and nothing to promote to -- arming the timer there would
				// send a second, wrong event straight into the animation it just
				// started, which is what killed the weapon art.
				_specialArmed = (g_framework == Framework::kBFCO);
				_specialHeld = 0.0F;
				a_btn->SetUserEvent("");  // ours: swallow
				return;
			}

			if (!_rmbPassedThrough) {
				// RMB alone: power attack, fired immediately. No buffer is needed
				// because the special is decided by "was LMB already down", not by
				// waiting to see if it arrives -- so the power attack costs zero
				// latency. The trade is that LMB must land first (or same frame)
				// for a special; an RMB that lands first is a power attack.
				if (a_blockKeyHeld && a_player->IsBlocking() && CanPowerAttack(a_player)) {
					// Guard up, by our own key: down first (GuardTick).
					_blockKey = BlockKeyState::kLetGo;
					_powerWaits = true;
					_waited = 0.0F;
				} else {
					StartPowerAttack(a_player);
				}
			}

			// Diagnostics: which branch each RMB press took, and WHY. mod and
			// lmbHeld are the two inputs to that decision -- without them a
			// "passthrough" line does not say whether the modifier was held or
			// the special fired, which is the whole question when RMB blocks.
			// stance 0=unarmed 1=1h 2=2h 3=dual 4=passthrough
			// dev    0=keyboard 1=mouse 2=gamepad
			SKSE::log::debug(
				"RMB: dev={} stance={} off={} canSpecial={} mod={} lmbHeld={} "
				"leftAttacks={} viewOff={} -> {}",
				static_cast<int>(a_btn->GetDevice()), static_cast<int>(a_stance),
				static_cast<int>(a_off), canSpecial, a_modHeld, a_lmbHeld,
				leftAttacks, viewOff,
				_rmbPassedThrough ? "passthrough"
				                  : (a_lmbHeld ? "forcedSpecial" : "powerAttack"));
		}

		if (a_btn->IsUp()) {
			// Let go before the window: it stays a tap, so just stop watching.
			// The special attack already fired on the press.
			_specialArmed = false;
		}

		if (_rmbPassedThrough) {
			// Forward the whole press verbatim, release included. The framework's
			// special reads the REAL buttons ("[key M1+M2]"), so injection is
			// invisible to it -- the only thing that works is getting out of the
			// way.
			if (a_btn->IsUp()) {
				_rmbPassedThrough = false;
			}
			return;
		}
		// Ours: swallow so the left hand never blocks/casts on its own.
		a_btn->SetUserEvent("");
	}

	// --------------------------------------------------------- config report --
	// Say, once at startup, what blocks -- and whether the player has picked a
	// key the game is already using.
	//
	// We do not refuse such a key. A modifier does not swallow its event either
	// (nor does the shipping Run, which is why "block = walk" works), and the
	// player may well want a key that does something. But a modifier that
	// silently sheathes your weapon every time you block is the kind of thing
	// that gets reported as "the mod is broken", so it goes in the log where the
	// answer is.
	void ReportBlockControl()
	{
		const bool alone = g_config.blockKey != kNoKey;
		const auto key = alone ? g_config.blockKey : g_config.blockModifierKey;
		if (key == kNoKey) {
			SKSE::log::info("block: Run control + RMB (default)");
			return;
		}
		const char* const name = alone ? "iBlockKey" : "iBlockModifier";
		const auto        bound = BoundControl(key);
		if (bound.empty()) {
			SKSE::log::info("block: {}={} ({}), unused by the game", name, key, KeyName(key));
		} else {
			SKSE::log::warn("block: {}={} ({}) is already bound to \"{}\" -- that action {}",
				name, key, KeyName(key), bound,
				alone ? "no longer fires from this key" : "will still fire while you block");
		}
	}

	// ------------------------------------------------------------ mcm watch --
	// MCM Helper writes the settings file when the config menu closes, so that
	// is the moment ours goes stale. Re-reading then is what makes the toggle
	// take effect in the same session rather than after a reload.
	class MCMWatch : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
	public:
		static MCMWatch* GetSingleton()
		{
			static MCMWatch singleton;
			return &singleton;
		}

		RE::BSEventNotifyControl ProcessEvent(
			const RE::MenuOpenCloseEvent*             a_event,
			RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			// MCM lives inside the Journal Menu; closing it is close enough, and
			// it costs one small file read.
			if (a_event && !a_event->opening &&
			    a_event->menuName == RE::JournalMenu::MENU_NAME) {
				ReadBFCOJumpSetting();
				SKSE::log::debug("MCM closed: BFCO jump attack = {}",
					g_bfcoJumpAttack);
			}
			return RE::BSEventNotifyControl::kContinue;
		}

	private:
		MCMWatch() = default;
	};

	// ----------------------------------------------------------------- entry --
	void OnDataLoaded()
	{
		g_config = Config::Load();
		if (g_config.debugLog) {
			// Per-input diagnostics are logged at debug and are invisible until
			// this raises the level. Flush them too: the reason to switch this on
			// is a problem, and a problem that ends in a CTD takes the unflushed
			// tail of the log with it -- which is the part that mattered.
			spdlog::set_level(spdlog::level::debug);
			spdlog::flush_on(spdlog::level::debug);
		}
		InputHandler::Register();
		ReadBFCOJumpSetting();
		if (auto* ui = RE::UI::GetSingleton()) {
			ui->AddEventSink<RE::MenuOpenCloseEvent>(MCMWatch::GetSingleton());
		}
		ReportBlockControl();

		// The framework is resolved later, off the live graph -- see
		// EnsureFramework. Nothing here can see it yet.
		SKSE::log::info(
			"firstPerson={} directional={} sprintNeedsPerk={} debugLog={} bfcoJumpAttack={}",
			g_config.firstPerson, g_config.directionalPowerAttack, g_config.sprintNeedsPerk,
			g_config.debugLog, g_bfcoJumpAttack);
		Menu::Register();
	}
}
