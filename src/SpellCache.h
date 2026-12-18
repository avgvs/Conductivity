#pragma once

// A shock spell that has been prepared for discharging through water.
struct ShockSpell
{
	RE::MagicItem*    source{ nullptr };
	RE::SpellItem*    contact{ nullptr };  // runtime clone of `source` with Contact delivery: applies on a target with no projectile
	RE::BGSExplosion* vfx{ nullptr };      // runtime clone of the spell's explosion with damage/force/enchantment stripped, may be null
	RE::EffectSetting* shockEffect{ nullptr };  // first shock effect, reported to critter scripts
	bool              concentration{ false };
	bool              noDualCastMods{ false };
};

// Classifies spells as shock (or not) once, and builds the runtime forms needed to discharge them.
// Runtime forms are created with the engine's form factories, so they are ordinary forms with
// 0xFF-prefixed ids that live for the rest of the process.
class SpellCache
{
public:
	static SpellCache* GetSingleton();

	// Returns nullptr when a_item is not a shock spell (or could not be prepared).
	[[nodiscard]] const ShockSpell* Get(RE::MagicItem* a_item);

	void SetExplosionOverride(RE::BGSExplosion* a_explosion) { _explosionOverride = a_explosion; }

	[[nodiscard]] static bool IsShockEffect(const RE::Effect* a_effect);

private:
	SpellCache() = default;

	ShockSpell        Build(RE::MagicItem* a_item);
	RE::SpellItem*    CloneAsContact(RE::MagicItem* a_item) const;
	RE::BGSExplosion* GetHarmlessExplosion(RE::BGSExplosion* a_source);

	std::mutex                                        _lock;
	std::unordered_map<RE::FormID, ShockSpell>        _spells;
	std::unordered_map<RE::FormID, RE::BGSExplosion*> _explosions;
	RE::BGSExplosion*                                 _explosionOverride{ nullptr };
};
