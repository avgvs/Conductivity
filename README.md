# Conductivity

SKSE64 plugin: when a **shock spell hits water**, the spell discharges into **every actor standing in that water** within a radius of the impact point.

No ESP, no scripts, no dependencies beyond SKSE and Address Library. Does not use Splashes of Skyrim.

## How it works

### Detecting the water hit (no Havok)

Water hits are never detected through collision. Projectiles do not reliably collide with water in the engine, and the collision layers are inconsistent, so the plugin uses pure geometry:

1. The `UpdateImpl` virtual of `MissileProjectile`, `BeamProjectile`, `ConeProjectile` and `FlameProjectile` is hooked (vtable write, no trampoline). After the engine moves the projectile for the frame, the plugin looks at it.
2. Every water surface under a point is collected from data the engine already maintains: the reference's `relevantWaterHeight` (what the engine uses for wading and swimming), the cell's own water level (which is not sea level; a cell with a mountain pond stores the pond's height), and the axis-aligned bounds that `TESWaterSystem` keeps for placed water objects (interior pools, elevated ponds, modded water planes). A point can be under more than one surface, for example a placed pond high up in a cell whose water level is a lake far below, so all candidates are kept. Dangerous water types such as lava are skipped by default.
3. **Missiles and cones** are points: the previous position is reconstructed from the linear velocity, the highest surface the projectile was still above last frame is taken (the first one it can pierce), and if the projectile is at or below it now the crossing point is interpolated. A partial-submersion check catches slow or oddly integrated projectiles.
4. **Beams and flames** are segments from the projectile origin to the impact point (or the `BeamEnd` node while a beam has no impact yet). The highest surface below the origin is taken, and if the segment ends below it the intersection with that plane is the hit point.
5. Each projectile discharges once. Concentration spells (Sparks) are allowed once per `fConcentrationInterval` per projectile and per caster + spell, which mirrors their per-second magnitude.

This is the same family of approach Splashes of Skyrim uses for its splashes, reimplemented here without depending on it.

### Applying the shock

Only spells that are actually shock spells qualify: any effect whose magic effect has the `MagicDamageShock` keyword or whose resist value is Resist Shock. The spell can be a spell or a staff enchantment.

For each qualifying spell the plugin builds, once, a runtime clone with the delivery changed to **Contact**. On a water hit, the caster's instant magic caster applies that clone directly to every target with `CastSpellImmediate`. This is the same path the engine uses for weapon enchantments and "apply spell on hit" perks:

- no new projectile is spawned, so there is no risk of chain reactions when a discharge target is also in water;
- the caster's perks (Augmented Shock and so on) apply, the caster is blamed for crime and aggression, and the hit effect shaders play on each actor;
- magnitude falls off linearly with distance from the impact point (configurable), and dual-cast projectiles get the game's dual-cast multiplier.

Targets are the player plus every high-process actor that is alive, within `fRadius` (horizontal distance) of the hit point, and standing in the body of water that was hit. "In the body of water that was hit" means one of the water surfaces at the actor's position is above their feet and is the same body as the impact surface:

- same water object: yes;
- different water objects: only if their heights match within `fSameWaterTolerance` and their bounds touch (a lake spanning several cells is several water objects that share edges; two separate ponds at the same height do not touch);
- a surface with no known water object (plain cell water level): height comparison only.

Fish and other critters (salmon, Cyrodilic spadetails, mod critters) are not actors but activators run by the vanilla `Critter` script, so a spell can't be applied to them. Each critter in the same water within the radius is instead sent the `OnMagicEffectApply` event the engine sends on a magic hit, which the script answers by dying and dropping its ingredient. Any script that is `Critter` or extends it qualifies. Turn it off with `bAffectCritters = 0`.

A pond on a cliff therefore does not conduct into the lake below it, two ponds at the same level inside the radius do not conduct into each other, and actors on dry ground or on a bridge inside the radius are not touched. The caster and the caster's allies are configurable.

As a cue, a harmless copy of the spell's own explosion (damage, force, spawned projectile and enchantment stripped) is placed at the impact point. It is cosmetic only and can be turned off with `bSpawnExplosionVFX = 0`; the shock hit shaders on each actor come from the spell application and stay either way. Spells whose shock effect has no explosion get no cue unless `sExplosionOverride` is set.

## Configuration

`Data/SKSE/Plugins/Conductivity.ini`. Every key is documented in the file. Log file: `Documents\My Games\Skyrim Special Edition\SKSE\Conductivity.log`.

## Building

Requirements:

- Visual Studio 2022 with "Desktop development with C++" (MSVC 14.3x; CommonLibSSE-NG is C++23 and does not build with VS 2019).
- CMake 3.24+.
- vcpkg, with `VCPKG_ROOT` set. Your vcpkg checkout must contain the baseline commit named in `vcpkg.json`; `git pull` it if configure complains about the baseline.
- Git. CommonLibSSE-NG is a submodule: clone with `--recurse-submodules`, or run `git submodule update --init`.

```powershell
cmake --preset vs2022
cmake --build --preset vs2022-release
```

Or with Ninja from a "x64 Native Tools Command Prompt for VS 2022":

```powershell
cmake --preset ninja-release
cmake --build --preset ninja-release
```

The first configure installs the vcpkg dependencies; the first build compiles CommonLibSSE-NG itself, which takes a while. Later builds are fast.

Output: `build/<preset>/dist/` is a ready-to-install mod folder (`SKSE/Plugins/Conductivity.dll`, `.pdb` and `.ini`). Set the `SKYRIM_MODS_FOLDER` environment variable to your MO2 `mods` directory to have it copied there after every build.

The plugin uses [CharmedBaryon's CommonLibSSE-NG](https://github.com/CharmedBaryon/CommonLibSSE-NG) (MIT), pinned in `extern/CommonLibSSE-NG`. If that folder is missing, CMake fetches the same commit. Either way, CMake applies `patches/commonlibsse-ng-skyrim-1.7.patch` to it: that library predates Skyrim 1.7.99, and the patch adds the new address library format and the SKSE flag that SKSE 2.3+ requires to load a plugin on 1.7. The alandtse fork is GPL-3.0 from v15 on, so building against it would make the plugin GPL. To build for a single runtime, pass `-DENABLE_SKYRIM_SE=OFF` and so on; by default one DLL supports SE, AE and VR.

## Runtime notes and limitations

- Shock-flavored effects are detected by keyword or resist value, so mod-added shock spells work as long as their magic effects are set up like the vanilla ones.
- The discharge applies the whole spell (all of its effects) to each actor in the water, not just the shock-flavored effects.
- A timed effect (duration > 0) from a modded shock spell that is still running when the game is saved refers to the runtime clone, which does not exist on a fresh game launch; the engine drops such effects on load. Vanilla shock damage is instant and unaffected.
- Spells fired by traps have no actor caster; targets apply the effect to themselves and nobody is blamed.
- Arrows with shock enchantments are not projectile spells and are ignored.

## Credits

- A.V.G.V.S: idea, testing, and author
- Claude (Anthropic): code, written with A.V.G.V.S
- [CommonLibSSE NG](https://github.com/CharmedBaryon/CommonLibSSE-NG) (MIT), with [spdlog](https://github.com/gabime/spdlog) (MIT) and [fmt](https://github.com/fmtlib/fmt) (MIT)

## License

MIT, see [LICENSE](LICENSE).
