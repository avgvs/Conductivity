#include "SpellCache.h"

#include "Settings.h"

namespace
{
	constexpr auto SHOCK_KEYWORD = "MagicDamageShock"sv;

	const char* NameOf(const RE::TESForm* a_form)
	{
		const auto name = a_form ? a_form->GetName() : nullptr;
		return name && *name ? name : "<unnamed>";
	}
}

SpellCache* SpellCache::GetSingleton()
{
	static SpellCache singleton;
	return &singleton;
}

bool SpellCache::IsShockEffect(const RE::Effect* a_effect)
{
	const auto mgef = a_effect ? a_effect->baseEffect : nullptr;
	if (!mgef) {
		return false;
	}
	if (mgef->data.resistVariable == RE::ActorValue::kResistShock) {
		return true;
	}
	return mgef->HasKeywordString(SHOCK_KEYWORD);
}

const ShockSpell* SpellCache::Get(RE::MagicItem* a_item)
{
	if (!a_item) {
		return nullptr;
	}

	const std::scoped_lock lock(_lock);

	auto it = _spells.find(a_item->GetFormID());
	if (it == _spells.end()) {
		it = _spells.emplace(a_item->GetFormID(), Build(a_item)).first;
	}
	return it->second.contact ? &it->second : nullptr;
}

ShockSpell SpellCache::Build(RE::MagicItem* a_item)
{
	ShockSpell info{};
	info.source = a_item;

	bool              shock = false;
	RE::BGSExplosion* explosion = nullptr;
	for (const auto effect : a_item->effects) {
		if (!IsShockEffect(effect)) {
			continue;
		}
		if (!shock) {
			info.shockEffect = effect->baseEffect;
		}
		shock = true;
		if (!explosion && effect->baseEffect->data.explosion) {
			explosion = effect->baseEffect->data.explosion;
		}
	}

	if (!shock) {
		logger::debug("'{}' [{:08X}] is not a shock spell", NameOf(a_item), a_item->GetFormID());
		return info;
	}

	info.contact = CloneAsContact(a_item);
	if (!info.contact) {
		return info;
	}

	info.concentration = a_item->GetCastingType() == RE::MagicSystem::CastingType::kConcentration;
	info.noDualCastMods = a_item->GetNoDualCastModifications();

	if (Settings::GetSingleton()->spawnExplosionVFX) {
		if (const auto source = _explosionOverride ? _explosionOverride : explosion) {
			info.vfx = GetHarmlessExplosion(source);
		}
	}

	logger::info("Prepared shock spell '{}' [{:08X}] -> contact clone [{:08X}], vfx {}, concentration={}",
		NameOf(a_item), a_item->GetFormID(), info.contact->GetFormID(),
		info.vfx ? fmt::format("[{:08X}]", info.vfx->GetFormID()) : "none", info.concentration);

	return info;
}

RE::SpellItem* SpellCache::CloneAsContact(RE::MagicItem* a_item) const
{
	const auto factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::SpellItem>();
	const auto clone = factory ? factory->Create() : nullptr;
	if (!clone) {
		logger::error("Could not create a runtime spell for '{}' [{:08X}]", NameOf(a_item), a_item->GetFormID());
		return nullptr;
	}

	clone->fullName = a_item->fullName;

	// Keyword array and Effect objects are shared with the source form. Both are immutable
	// after load and the source outlives the process, so sharing is safe.
	clone->keywords = a_item->keywords;
	clone->numKeywords = a_item->numKeywords;

	clone->effects.reserve(a_item->effects.size());
	for (const auto effect : a_item->effects) {
		if (effect) {
			clone->effects.push_back(effect);
		}
	}
	clone->hostileCount = a_item->hostileCount;
	clone->avEffectSetting = a_item->avEffectSetting;

	auto& data = clone->data;
	if (const auto spell = a_item->As<RE::SpellItem>()) {
		data.flags = spell->data.flags;  // keep IgnoreResistance / NoAbsorb / IgnoreLOS semantics
		data.flags.reset(RE::SpellItem::SpellFlag::kCostOverride, RE::SpellItem::SpellFlag::kPCStartSpell, RE::SpellItem::SpellFlag::kFoodItem);
	}
	data.costOverride = 0;
	data.spellType = RE::MagicSystem::SpellType::kSpell;
	data.castingType = RE::MagicSystem::CastingType::kFireAndForget;
	data.delivery = RE::MagicSystem::Delivery::kTouch;  // "Contact" in the Creation Kit: applied straight to the given target
	data.chargeTime = 0.0f;
	data.castDuration = 0.0f;
	data.range = 0.0f;
	data.castingPerk = nullptr;

	return clone;
}

RE::BGSExplosion* SpellCache::GetHarmlessExplosion(RE::BGSExplosion* a_source)
{
	auto& slot = _explosions[a_source->GetFormID()];
	if (slot) {
		return slot;
	}

	const auto factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::BGSExplosion>();
	const auto clone = factory ? factory->Create() : nullptr;
	if (!clone) {
		logger::error("Could not create a runtime explosion from '{}' [{:08X}]", NameOf(a_source), a_source->GetFormID());
		return nullptr;
	}

	clone->fullName = a_source->fullName;
	clone->boundData = a_source->boundData;

	clone->model = a_source->model;
	clone->textures = a_source->textures;
	clone->numTextures = a_source->numTextures;
	clone->addons = a_source->addons;
	clone->numAddons = a_source->numAddons;

	clone->imageSpaceModifying = a_source->imageSpaceModifying;

	clone->formEnchanting = nullptr;  // the discharge is applied per actor by the plugin, never by the explosion
	clone->castingType = a_source->castingType;
	clone->amountofEnchantment = 0;

	clone->data = a_source->data;
	clone->data.damage = 0.0f;
	clone->data.force = 0.0f;
	clone->data.spawnProjectile = nullptr;
	clone->data.impactPlacedObject = nullptr;
	clone->data.flags.set(RE::BGSExplosionData::Flag::kNoControllerVibration);

	slot = clone;
	logger::debug("Harmless explosion [{:08X}] cloned from '{}' [{:08X}]", clone->GetFormID(), NameOf(a_source), a_source->GetFormID());
	return clone;
}
