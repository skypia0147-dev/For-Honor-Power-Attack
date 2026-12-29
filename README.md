# For Honor Power Attack

Right-click is the power attack. Install and play — no configuration.

## Controls

| Input | Action |
|---|---|
| `LMB` | Normal attack (unchanged) |
| `RMB` | **Power attack** |
| `Run` + `RMB` | Block / off-hand cast (or block with one key of your own, see Settings) |
| `LMB` + `RMB` | Special attack (BFCO: tap and hold differ) |
| `Sprint` + `RMB` | Sprinting power attack (MCO: weapons need the perk by default, as in vanilla. Without it, a normal power attack) |
| `Jump` + `RMB` | Jump power attack (BFCO only) |
| `Run` + `RMB` held, then `LMB` | Bash / power bash |

`Run` is Left Shift by default — **not Sprint**, which is a separate control on
Left Alt. Rebind Run in the game settings and the block modifier follows it.

Bows, crossbows, and right-hand spells or staves are left as vanilla. So is `RMB`
while mounted or transformed (werewolf, vampire lord), where it is the left-side
attack.

**Mouse and keyboard only.** A gamepad is left untouched — Skyrim gives `Run` no
gamepad binding and no way to add one, so there is no modifier to block with.
A pad already has attack and block on separate triggers anyway.

## Requirements

- SKSE64
- Address Library for SKSE Plugins
- **BFCO** or **ADXP\|MCO** — detected automatically
- With NBTP - MCO: NBTP - MCO 1.0.3 or later

Works on SE 1.5.x and AE 1.6.x.

## Install

Install with a mod manager. That is all.

## Settings

`SKSE/Plugins/ForHonorPowerAttack.ini` — optional. Delete it and nothing changes.

| Setting | Default | |
|---|---|---|
| `bEnabled` | `true` | Turn the remap off without uninstalling |
| `bFirstPerson` | `true` | `false`: right click is vanilla in first person (block or left hand) |
| `bDirectionalPowerAttack` | `false` | `true`: WASD + RMB gives directional power attacks |
| `bSprintPowerAttackNeedsPerk` | `true` | `false`: no perk needed for the sprinting power attack (unarmed and BFCO never need it) |
| `iBlockKey` | *(empty)* | One key that blocks by itself, whatever the left hand holds |
| `iBlockModifier` | *(empty)* | Use your own key as the block modifier instead of `Run` |
| `bDebugLog` | `false` | Diagnostics only |

With SKSE Menu Framework (optional), `bFirstPerson`, `bSprintPowerAttackNeedsPerk` and the block key can also be
changed in game, under For Honor Power Attack > Settings. They apply at once and are saved to the INI.

### A block key of its own

Put a key code in `iBlockKey` (codes below), or use Set key on the SKSE Menu
Framework page. That key alone then blocks, also with a spell, a staff or a
weapon in the left hand. With the key held, `LMB` bashes and `RMB` lowers the
guard for a power attack, and the guard comes back when the attack ends.

`Run` + `RMB` still casts the left-hand spell, and does nothing else while a
block key is set. With bows and right-hand magic the key does what the game's own
left-hand button does. What the key did in the game before no longer happens. The
left and right attack buttons cannot be used.

### Changing the block modifier

By default the modifier is the `Run` control — Left Shift unless you rebind it,
and it follows the rebind. If you would rather use a key of your own, put its
code in `iBlockModifier`.

**Pick a key the game does not use.** The modifier is not swallowed (that is why
"block = walk" works with `Run`), so whatever the key normally does still
happens every time you block. The log tells you which key you picked and whether
it is already taken.

A key you set is fixed — unlike `Run`, it does not follow a rebind.

Keyboard is the DirectX scancode; mouse is `256 + button index`.

| | | | |
|---|---|---|---|
| `29` Left Ctrl | `42` Left Shift | `56` Left Alt | `57` Space |
| `47` V | `48` B | `46` C | `45` X |
| `58` Caps Lock | `15` Tab | `41` ` ` ` | `18` E |
| `259` Mouse 4 | `260` Mouse 5 | `258` Mouse 3 | |

Full scancode list: search for "DirectX scan codes".

## Compatibility

**Do not run another power attack trigger mod alongside this one.** They bind the
same button and both fire, so you get double attacks, stuck inputs, or nothing at
all. Pick one:

- One Click Power Attack (OCPA / OCPA NG)
- Elden Power Attack
- Separate Power Attack
- Comfortable Power Attack, and anything else that remaps the power attack

Also:

- **Minimum stamina**: when a mod puts a stamina condition on the game's power attack records, this mod keeps to it. Below that stamina no power attack is sent.
- **BFCO MCM**: turn `Enable BlockKey to PowerAttack` off — same button, same problem. The `Enable JumpingAttack` toggle is respected.
- Torch bash and the dual-wield left-hand attack are dropped by design.

### Dual Wield Parrying SKSE

It works alongside this mod. Do not give both the same block key (its default is
`V`).

## License and Source

- License: GPL-3.0
- Source code: https://github.com/skypia0147-dev/For-Honor-Power-Attack

## Credits

Author: Smooth
