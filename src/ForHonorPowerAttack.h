#pragma once

// For Honor Power Attack — install-and-play combat remap. Installing it is the
// whole setup; the INI exists only for the one choice that is a matter of taste.
//
//   LMB            normal attack            (unchanged)
//   RMB (tap)      POWER ATTACK             (was: hold LMB)
//   Run + RMB      block / off-hand cast    (Run = Left Shift by default; the
//                                            mod follows whatever you rebind it
//                                            to, because it matches the control
//                                            and not the key)
//   block key      block, whatever the left hand holds (opt-in: iBlockKey.
//                                            Run + RMB then only casts the
//                                            off-hand spell, and any other RMB
//                                            is the power attack)
//   LMB + RMB      the framework's special  (BFCO: tap and hold are different
//                                            moves; MCO has only the one)
//   Alt + RMB      sprinting power attack
//   jump + RMB     jump power attack        (BFCO only -- it is BFCO's move;
//                                            elsewhere the graph just says no)
//   WASD + RMB     directional power attack (opt-in: bDirectionalPowerAttack)
//   Run+RMB held, then LMB tap / LMB hold    ->  bash / power bash (vanilla's
//                                                own, we do not touch it)
//
// Right-hand categories decide whether the remap applies at all; bows,
// crossbows and right-hand spells/staves pass through to vanilla untouched.
// So does RMB on a mount or in a beast form, where it is the left-side attack.
//
// Mouse and keyboard only. A gamepad gets nothing remapped: the scheme is built
// on Run as the block modifier, and controlmap.txt gives Run no gamepad binding
// and forbids adding one (remap flag 0), so taking the pad's block trigger for
// power attacks would remove blocking with no way to get it back. A pad already
// has attack and block on separate triggers, which is the thing this fixes on a
// mouse -- there is nothing here for it.
//
// How it works: the remapped inputs are answered by firing the game's own
// animation-graph events (attackPowerStartInPlace, attackPowerStart_Sprint,
// attackStartDualWield...). Nothing synthesizes button presses. An earlier
// build did, and it had to hand-reproduce every rule the game already knows --
// open an attack vs promote one, how many frames make a "hold", which frame the
// promotion window opens on, when a Down turns into a queued combo -- all on the
// very button the player is physically holding, so the two fought each other.
// The graph events do the same job with none of that, and stamina/perks still
// resolve correctly through them (measured).
//
// Implementation notes:
//   * Timing runs on the frame delta, never a thread (a std::thread timer keeps
//     counting through the ESC menu and survives save/load into the wrong game).
//   * A forwarded press must keep its release. We pass the player's real RMB
//     through for blocks and specials; swallowing its IsUp() once left the game
//     blocking forever.
//   * No raw actor pointers are cached across frames.

namespace FHPA
{
	// ------------------------------------------------------------- stance --
	// What the RIGHT hand holds. Decides whether we remap at all.
	enum class Stance
	{
		kUnarmed,      // fists
		kOneHanded,    // 1H melee (off-hand irrelevant: shield/torch/spell/empty)
		kTwoHanded,    // 2H melee
		kDualWield,    // 1H melee in both hands
		kPassthrough,  // bow / crossbow / right-hand spell or staff -> vanilla
	};

	// What the LEFT hand holds. Decides what Run+RMB means.
	enum class OffHand
	{
		kEmpty,   // -> block with the weapon
		kShield,  // -> block
		kTorch,   // -> block (torch bash intentionally dropped)
		kWeapon,  // -> block (dual wield; the left weapon is never swung)
		kMagic,   // -> cast the left hand (spell / staff / scroll)
	};

	[[nodiscard]] Stance  GetStance(RE::Actor* a_player);
	[[nodiscard]] OffHand GetOffHand(RE::Actor* a_player);

	// Is RMB the left-side ATTACK right now, rather than block/off-hand?
	//
	// True on a mount (LMB swings right, RMB swings left) and in a beast form
	// (one claw per button). Neither has a power attack for us to fire: the
	// graph refuses the event, so taking RMB there leaves the player with half
	// their attacks and nothing in return (measured on horseback and as a
	// werewolf). The whole press goes to the game instead.
	[[nodiscard]] bool LeftHandAttacks(RE::Actor* a_player);
	[[nodiscard]] bool NeedsOwnGuard(RE::Actor* a_player);

	// ---------------------------------------------------------- framework --
	// Which attack framework is driving the behaviour graph. It decides how the
	// forced special is entered, and the two are NOT interchangeable: BFCO and
	// MCO hijack different vanilla clips, so the same event opens a special on
	// one and nothing on the other.
	//
	// Only BFCO can be identified positively. It declares both its own graph
	// variables and MCO's (it ships MCO compatibility), whereas MCO declares
	// only its own -- so "has BFCO variables" is exact, while "has MCO
	// variables" would answer yes for BFCO too. Hence: BFCO, or else MCO.
	enum class Framework
	{
		kBFCO,
		kMCO,
	};

	// ------------------------------------------------------------- config --
	// "no key set". Not zero: 0 is a real scancode.
	inline constexpr std::uint32_t kNoKey = 0xFFFFFFFFu;

	// Defaults are the shipping scheme: installing the plugin is enough.
	struct Config
	{
		bool enabled{ true };

		// Does the scheme hold in first person too? Off: RMB there is the game's
		// own (block / left hand), and third person keeps the remap.
		bool firstPerson{ true };

		// Should the movement keys steer the power attack (WASD+RMB -> the four
		// directional swings) or should RMB always throw the in-place one?
		// Purely a matter of taste -- both are correct -- so it is a switch
		// rather than a decision. Off by default: RMB then means one thing no
		// matter what your feet are doing, which is the point of putting the
		// power attack on its own button.
		bool directionalPowerAttack{ false };

		// Does a sprinting power attack need Critical Charge / Great Critical
		// Charge, as the game's own does? Off: any sprinting RMB is one. Fists
		// never need it, and BFCO asks for no perk of its own, so this changes
		// nothing for either.
		bool sprintNeedsPerk{ true };

		// The key that gives the left hand back, when the player wants one of
		// their own instead of Run.
		//
		// kNoKey (the default) is NOT "no modifier" -- it means "follow the Run
		// control", which is the shipping behaviour and follows a rebind for
		// free. Set a keycode and that key takes over, fixed.
		//
		// Why a keycode and not another control name: a control name can only
		// pick something the game already does, and every one of those does its
		// own thing while you hold it (Sneak toggles crouch, Ready Weapon
		// sheathes). A raw key can be one the game does not use at all, which is
		// the whole point of the request.
		//
		//   0   ~ 255   keyboard (DirectX scancode)
		//   256 ~ 265   mouse (256 + button index)
		//
		// Gamepad (266+) is deliberately absent: the pad is still turned away in
		// ProcessEvent, so a pad modifier would have nothing to modify.
		std::uint32_t blockModifierKey{ kNoKey };

		// A key that blocks by itself, in the same numbering. kNoKey (the
		// default): block with the modifier + RMB, above. Set: this key blocks,
		// and modifier + RMB is left with casting the off-hand spell.
		std::uint32_t blockKey{ kNoKey };

		// Log every input decision (which branch an RMB took, which event was
		// fired). Off by default: the log flushes on write, so this puts a disk
		// hit on the input path and buries the startup lines that actually
		// matter. Turn it on to diagnose, not to play.
		bool debugLog{ false };

		static Config Load();  // optional INI; missing file keeps every default
	};

	// ------------------------------------------------------- input handler --
	// MenuControls::ProcessEvent (vfunc 01) is where the raw chain arrives
	// before the game's own PlayerControls handlers read it. An AddEventSink
	// cannot be used here: MenuControls/PlayerControls are sinks registered at
	// game init, so anything we add at kDataLoaded runs after they have already
	// acted -- suppression from a sink is a no-op (measured).
	struct MenuControlsHook
	{
		static RE::BSEventNotifyControl thunk(
			RE::MenuControls*                    a_this,
			RE::InputEvent* const*               a_event,
			RE::BSTEventSource<RE::InputEvent*>* a_source);
		static inline REL::Relocation<decltype(thunk)> func;
	};

	class InputHandler : public RE::BSTEventSink<RE::InputEvent*>
	{
	public:
		[[nodiscard]] static InputHandler* GetSingleton();
		static void                        Register();  // installs MenuControlsHook

		RE::BSEventNotifyControl ProcessEvent(
			RE::InputEvent* const*             a_event,
			RE::BSTEventSource<RE::InputEvent*>* a_source) override;

		// Frame tick (a_delta seconds). Drives the forced-special tap/hold split.
		// MUST be called from a game update hook -- the input path alone is not
		// guaranteed to fire on idle frames.
		void Tick(float a_delta);

		// Drop all pending state. Call on kPostLoadGame / kNewGame: a pending
		// special left armed across a load would fire into the wrong session.
		void Reset();

	private:
		InputHandler() = default;

		// Everything the mod does to a right-click. Split out of ProcessEvent
		// because it is the only branch with real logic in it -- the loop around
		// it is just "find the button". Every path through this either forwards
		// the event untouched or blanks its userEvent; there is no third option,
		// and a press that returns without doing one of the two is a bug.
		void HandleRMB(RE::ButtonEvent* a_btn, RE::Actor* a_player,
			Stance a_stance, OffHand a_off, bool a_lmbHeld, bool a_modHeld,
			bool a_blockKeyHeld);

		// The block key always blocks. Where the left-hand control would block
		// (shield, torch, two-handed, empty), the key's events are given that
		// control's name and the game does the rest. With a spell, a staff or a
		// weapon in the left hand that control casts or swings instead, so there
		// the guard is raised and lowered here. What the key was bound to before
		// does not see it either way.
		void HandleBlockKey(RE::InputEvent* a_chain, RE::Actor* a_player);
		void RaiseGuard(RE::Actor* a_player);
		void LowerGuard();
		// The power attack, and what the block key does under it (below).
		void StartPowerAttack(RE::Actor* a_player);
		void GuardTick(float a_delta);

		// Everything below is live input state, and every one of it must be
		// cleared by Reset() -- a value that survives a load fires into the
		// wrong session. Keeping them here rather than at file scope is what
		// makes that list checkable: Reset() and this block have to match, and
		// both are visible at once.

		// Which buttons are down is deliberately NOT here. It is read from each
		// input batch (ReadHeld), because a remembered press outlives its
		// release whenever the game loses focus with the key down.

		// True while the CURRENT real RMB press is being forwarded to the game.
		// Once a press is let through, its release MUST be let through too:
		// swallowing the IsUp() leaves the game holding the button forever
		// (measured: block latched on, only Shift+RMB cleared it).
		bool _rmbPassedThrough{ false };

		// Forced-special promotion timer. BFCO only -- MCO has a single special
		// and nothing to promote to.
		bool  _specialArmed{ false };
		float _specialHeld{ 0.0F };

		// The block key under a power attack. RMB with the guard up is what a
		// player would do by hand: let the guard down, attack, raise it again.
		// The game is told exactly that. An attack event sent into a raised guard
		// plays, but the game never counts it as an attack: it blocks all through
		// it and charges no stamina (measured). And hiding the key's events is
		// not enough to end a guard, because the game remembers the key is down.
		//
		// A real press or release of the key puts it back to kThrough at once.
		enum class BlockKeyState
		{
			kThrough,    // the game sees the key as it is
			kLetGo,      // the key's next event becomes its release
			kAway,       // released as far as the game knows; events are hidden
			kPressAgain  // the key's next event becomes its press
		};
		BlockKeyState _blockKey{ BlockKeyState::kThrough };
		// Who acts on the key for the current press. Decided once per press, so
		// that the game gets the release of every press it was given.
		enum class KeyOwner { kNobody, kGame, kUs };
		KeyOwner      _keyOwner{ KeyOwner::kNobody };
		bool          _guardRaised{ false };  // by RaiseGuard
		float         _sinceRaise{ 0.0F };
		bool          _powerWaits{ false };  // for the guard to be down
		bool          _attackSeen{ false };
		float         _waited{ 0.0F };
	};

	// ------------------------------------------------------------ actions --
	// All of these drive the animation graph directly. Nothing injects button
	// events any more: faking a press meant reproducing every rule the game
	// already knows (open vs promote, how long a hold is, when a Down becomes a
	// queued combo) on the very button the player is holding -- the two fought,
	// and the graph events do the same job with none of it.

	// All of these take the player rather than re-fetching the singleton: the
	// caller has already got it and already proved Is3DLoaded, so fetching again
	// would only re-ask a question that was just answered. The pointer is used
	// within the call and never stored, which is what the no-cached-raw-pointers
	// rule actually forbids.

	// Picks the variant the situation calls for -- sprint, one of the four
	// directionals, or in-place -- from the player's live movement input.
	// Vanilla makes that same choice internally when it owns the button; driving
	// the graph means making it here. False: no attack came of it.
	bool FirePowerAttack(RE::Actor* a_player);

	// Forces the framework's special in a state it never fires in itself
	// (shield/torch/spell off-hand) by driving the hijacked vanilla dual-wield
	// clips directly. Returns false if the graph refused the event.
	//
	// Which event that is depends on BOTH the framework and the weapon, and
	// getting it wrong is silent -- the graph accepts the event and simply does
	// something else:
	//   BFCO  splits tap/hold across two clips, so a_power picks between them.
	//   MCO   has one special (the weapon art) and picks its entry event by
	//         weapon type instead, ignoring a_power entirely.
	bool ForceSpecialAttack(RE::Actor* a_player, Stance a_stance, bool a_power);

	// A switch the menu page shows (Menu.cpp), under its INI section and key.
	struct Switch
	{
		bool Config::*value;
		const char*   section;
		const char*   key;
	};
	inline constexpr Switch kFirstPerson{ &Config::firstPerson, "General", "bFirstPerson" };
	inline constexpr Switch kSprintNeedsPerk{ &Config::sprintNeedsPerk, "Controls",
		"bSprintPowerAttackNeedsPerk" };

	[[nodiscard]] bool Get(const Switch& a_switch);
	// Writes the INI too. Main thread.
	void Set(const Switch& a_switch, bool a_on);

	// The block key, for the same page. Keys are numbered as in the INI, and
	// kNoKey clears it.
	[[nodiscard]] std::uint32_t BlockKey();
	void                        SetBlockKey(std::uint32_t a_key);  // INI too. Main thread.
	// Not the attack buttons themselves: the scheme is built on those two.
	[[nodiscard]] bool             CanBeBlockKey(std::uint32_t a_key);
	[[nodiscard]] std::string      KeyName(std::uint32_t a_key);
	[[nodiscard]] std::string_view BoundControl(std::uint32_t a_key);  // empty: unused

	// SKSE entry point (kDataLoaded).
	void OnDataLoaded();
}
