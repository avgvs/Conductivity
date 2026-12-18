#include "Conductor.h"

#include "Settings.h"
#include "SpellCache.h"
#include "Water.h"

namespace Conductor
{
	namespace
	{
		double Now()
		{
			using namespace std::chrono;
			return duration<double>(steady_clock::now().time_since_epoch()).count();
		}

		// A missile crosses the surface in exactly one frame, but a beam lingers at its end point
		// for several frames while it fades, so every projectile discharges at most once. Concentration
		// spells (Sparks) are instead allowed once per interval, per projectile and per caster+spell.
		class Throttle
		{
		public:
			bool Allow(RE::Projectile* a_projectile, const ShockSpell& a_info)
			{
				const double now = Now();
				Prune(now);

				const float interval = Settings::GetSingleton()->concentrationInterval;
				const auto  projectileKey = a_projectile->GetHandle().native_handle();

				auto& lastProjectile = _byProjectile[projectileKey];
				if (lastProjectile != 0.0 && (!a_info.concentration || now - lastProjectile < interval)) {
					return false;
				}

				if (a_info.concentration) {
					const auto shooter = a_projectile->GetProjectileRuntimeData().shooter.native_handle();
					const auto casterKey = (static_cast<std::uint64_t>(shooter) << 32) | a_info.source->GetFormID();

					auto& lastCaster = _byCaster[casterKey];
					if (lastCaster != 0.0 && now - lastCaster < interval) {
						return false;
					}
					lastCaster = now;
				}

				lastProjectile = now;
				return true;
			}

		private:
			void Prune(double a_now)
			{
				constexpr double pruneEvery = 30.0;
				constexpr double maxAge = 120.0;  // no projectile lives this long; handles carry an age counter so reuse is not a concern

				if (a_now - _lastPrune < pruneEvery) {
					return;
				}
				_lastPrune = a_now;
				std::erase_if(_byProjectile, [&](const auto& a_entry) { return a_now - a_entry.second > maxAge; });
				std::erase_if(_byCaster, [&](const auto& a_entry) { return a_now - a_entry.second > maxAge; });
			}

			std::unordered_map<std::uint32_t, double> _byProjectile;
			std::unordered_map<std::uint64_t, double> _byCaster;
			double                                    _lastPrune{ 0.0 };
		};

		Throttle g_throttle;

		struct SurfaceHit
		{
			RE::NiPoint3   point;    // where the projectile pierced the surface
			Water::Surface surface;  // the surface itself: height plus owning water object when known
		};

		// Beams and flames are segments from the projectile (its origin) to the impact point or beam end;
		// find where that segment pierces the water plane. Missiles and cones are points that moved this
		// frame; compare against where they were a frame ago.
		//
		// A point can be under several surfaces (an elevated placed pond inside a cell whose own water
		// level is a lake far below). The surface that matters is the highest one the projectile was
		// still above, because that is the first one it can pierce.
		std::optional<SurfaceHit> FindSurfaceCrossing(RE::Projectile* a_projectile, Kind a_kind, float a_delta)
		{
			// Not const: CommonLib's const BSSimpleList::front() does not compile.
			auto&      runtime = a_projectile->GetProjectileRuntimeData();
			const auto start = a_projectile->GetPosition();

			if (a_kind == Kind::kBeam || a_kind == Kind::kFlame) {
				RE::NiPoint3 end;
				if (!runtime.impacts.empty() && runtime.impacts.front()) {
					end = runtime.impacts.front()->desiredTargetLoc;
				} else if (a_kind == Kind::kBeam) {
					const auto root = a_projectile->Get3D();
					const auto beamEnd = root ? root->GetObjectByName(RE::BSFixedString("BeamEnd")) : nullptr;
					if (!beamEnd) {
						return std::nullopt;
					}
					end = beamEnd->world.translate;
				} else {
					return std::nullopt;
				}

				// The end can be far from the projectile (which sits at the beam's origin), so look the
				// water up at the end itself, not through the projectile.
				const auto surface = Water::SurfacesAt(nullptr, end, a_projectile->GetParentCell()).HighestBelow(start.z);
				if (!surface) {
					return std::nullopt;
				}
				// Must end meaningfully below the surface.
				if (end.z >= surface->height - 1.0f) {
					return std::nullopt;
				}
				const float t = (surface->height - start.z) / (end.z - start.z);
				SurfaceHit  hit{ start + (end - start) * t, *surface };
				hit.point.z = surface->height;
				return hit;
			}

			const auto surfaces = Water::SurfacesAt(a_projectile, start);
			if (surfaces.Size() == 0) {
				return std::nullopt;
			}

			// Where the projectile was before this frame's integration step.
			const auto previous = start - runtime.linearVelocity * a_delta;
			if (const auto surface = surfaces.HighestBelow(previous.z); surface && start.z <= surface->height) {
				const float dz = previous.z - start.z;
				const float t = dz > 1.0e-4f ? (previous.z - surface->height) / dz : 1.0f;
				SurfaceHit  hit{ previous + (start - previous) * t, *surface };
				hit.point.z = surface->height;
				return hit;
			}

			// Slow or oddly integrated projectiles: catch the frame in which the body is partially submerged
			// under the nearest surface no more than one body height above it.
			const float height = a_projectile->GetHeight();
			if (height > 0.0f) {
				if (const auto nearby = surfaces.HighestBelow(start.z + height)) {
					const float level = (nearby->height - start.z) / height;
					if (level > 0.01f && level < 1.0f) {
						return SurfaceHit{ { start.x, start.y, nearby->height }, *nearby };
					}
				}
			}

			return std::nullopt;
		}

		float FalloffMultiplier(float a_distance, float a_radius)
		{
			const auto settings = Settings::GetSingleton();
			if (!settings->distanceFalloff || a_radius <= 0.0f) {
				return 1.0f;
			}
			const float t = std::clamp(a_distance / a_radius, 0.0f, 1.0f);
			return 1.0f - t * (1.0f - settings->minEffectiveness);
		}

		bool ShouldAffect(RE::Actor* a_actor, RE::Actor* a_caster)
		{
			const auto settings = Settings::GetSingleton();

			if (!a_actor || a_actor->IsDead()) {
				return false;
			}
			if (!a_caster) {
				return true;
			}
			if (a_actor == a_caster) {
				return settings->affectCaster;
			}
			if (settings->affectCasterAllies) {
				return true;
			}
			if (a_caster->IsPlayerRef()) {
				// Followers, and anything the player commands (summons, reanimated dead).
				return !(a_actor->IsPlayerTeammate() || (a_actor->IsCommandedActor() && a_actor->GetCommandingActor().get() == a_caster));
			}
			if (a_actor->IsCommandedActor() && !a_actor->IsHostileToActor(a_caster)) {
				const auto commander = a_actor->GetCommandingActor();
				return commander.get() != a_caster;
			}
			return true;
		}

		float DualCastMultiplier()
		{
			static const float multiplier = []() {
				const auto collection = RE::GameSettingCollection::GetSingleton();
				const auto setting = collection ? collection->GetSetting("fMagicDualCastingEffectivenessMult") : nullptr;
				return setting ? setting->GetFloat() : 2.2f;
			}();
			return multiplier;
		}

		struct Target
		{
			RE::Actor* actor;
			float      distance;
		};

		std::vector<Target> CollectTargets(const SurfaceHit& a_hit, RE::Actor* a_caster)
		{
			const auto settings = Settings::GetSingleton();
			const float radius = settings->radius;
			const float radiusSq = radius * radius;

			std::vector<Target> targets;

			const auto consider = [&](RE::Actor* a_actor) {
				if (!ShouldAffect(a_actor, a_caster) || !a_actor->GetParentCell() || !a_actor->Is3DLoaded()) {
					return;
				}

				const auto  pos = a_actor->GetPosition();
				const float dx = pos.x - a_hit.point.x;
				const float dy = pos.y - a_hit.point.y;
				const float distSq = dx * dx + dy * dy;
				if (distSq > radiusSq) {
					return;
				}

				// Feet below a surface that belongs to the body of water that was hit, ignoring any
				// other water (different height, or a separate pond at the same height) under the actor.
				if (!Water::SurfacesAt(a_actor, pos).CoversSameBody(pos.z, a_hit.surface, settings->sameWaterTolerance)) {
					logger::trace("  -- '{}' at {:.0f} units is not in the water that was hit (feet z {:.0f}, surface z {:.0f})",
						a_actor->GetName(), std::sqrt(distSq), pos.z, a_hit.surface.height);
					return;
				}

				targets.push_back({ a_actor, std::sqrt(distSq) });
			};

			consider(RE::PlayerCharacter::GetSingleton());

			// Every process level, not just high: actors farther from the player, and calm ones such as
			// idle slaughterfish, run at middle or low process while still loaded and in the water.
			if (const auto lists = RE::ProcessLists::GetSingleton()) {
				for (const auto list : { &lists->highActorHandles, &lists->middleHighActorHandles, &lists->middleLowActorHandles, &lists->lowActorHandles }) {
					for (const auto& handle : *list) {
						if (const auto actor = handle.get()) {
							consider(actor.get());
						}
					}
				}
			}

			return targets;
		}

		// Whether a_ref carries a script that is Critter or derives from it (critterFish, mod critters).
		// Fish, butterflies and the like are activators driven by that script, not actors.
		RE::VMHandle CritterHandle(RE::TESObjectREFR* a_ref)
		{
			const auto vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			const auto policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
			if (!policy) {
				return 0;
			}
			const auto handle = policy->GetHandleForObject(a_ref->GetFormType(), a_ref);
			if (handle == policy->EmptyHandle()) {
				return 0;
			}

			const RE::BSSpinLockGuard guard(vm->attachedScriptsLock);
			const auto it = vm->attachedScripts.find(handle);
			if (it == vm->attachedScripts.end()) {
				return 0;
			}
			for (const auto& script : it->second) {
				const auto object = script.get();
				for (auto type = object ? object->GetTypeInfo() : nullptr; type; type = type->GetParent()) {
					if (_stricmp(type->GetName(), "Critter") == 0) {
						return handle;
					}
				}
			}
			return 0;
		}

		// Critters can't be targets of a spell, so they get the event the engine would send them on a
		// magic hit. The vanilla Critter script answers OnMagicEffectApply with Die(): the critter is
		// removed and drops its ingredient, the same as when it is hit by a spell directly.
		std::size_t ShockCritters(RE::Projectile* a_projectile, const ShockSpell& a_info, const SurfaceHit& a_hit, RE::Actor* a_caster)
		{
			const auto settings = Settings::GetSingleton();
			const auto vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			if (!settings->affectCritters || !vm) {
				return 0;
			}

			const float radius = settings->radius;

			// The hit point's cell and the cells around it that the radius reaches.
			std::vector<RE::TESObjectCELL*> cells;
			const auto addCell = [&](RE::TESObjectCELL* a_cell) {
				if (a_cell && a_cell->IsAttached() && std::ranges::find(cells, a_cell) == cells.end()) {
					cells.push_back(a_cell);
				}
			};
			if (const auto tes = RE::TES::GetSingleton()) {
				for (const auto [dx, dy] : { std::pair{ 0.0f, 0.0f }, { radius, radius }, { radius, -radius }, { -radius, radius }, { -radius, -radius } }) {
					addCell(tes->GetCell(RE::NiPoint3{ a_hit.point.x + dx, a_hit.point.y + dy, a_hit.point.z }));
				}
			}
			if (cells.empty()) {
				addCell(a_projectile->GetParentCell());
			}

			std::vector<std::pair<RE::TESObjectREFR*, RE::VMHandle>> critters;
			for (const auto cell : cells) {
				cell->ForEachReference([&](RE::TESObjectREFR* a_ref) {
					const auto base = a_ref ? a_ref->GetBaseObject() : nullptr;
					if (!base || !base->Is(RE::FormType::Activator) || a_ref->IsDisabled() || a_ref->IsDeleted() || !a_ref->Is3DLoaded()) {
						return RE::BSContainer::ForEachResult::kContinue;
					}
					const auto  pos = a_ref->GetPosition();
					const float dx = pos.x - a_hit.point.x;
					const float dy = pos.y - a_hit.point.y;
					if (dx * dx + dy * dy > radius * radius) {
						return RE::BSContainer::ForEachResult::kContinue;
					}
					// In the water that was hit: fish swim in it, butterflies over the shore do not count.
					if (!Water::SurfacesAt(a_ref, pos).CoversSameBody(pos.z, a_hit.surface, settings->sameWaterTolerance)) {
						return RE::BSContainer::ForEachResult::kContinue;
					}
					if (const auto handle = CritterHandle(a_ref)) {
						critters.emplace_back(a_ref, handle);
					}
					return RE::BSContainer::ForEachResult::kContinue;
				});
			}

			// Sent after the cell walk, never from inside it.
			const RE::BSFixedString event{ "OnMagicEffectApply" };
			for (const auto& [ref, handle] : critters) {
				auto args = RE::MakeFunctionArguments(static_cast<RE::TESObjectREFR*>(a_caster), static_cast<RE::EffectSetting*>(a_info.shockEffect));
				vm->SendEvent(handle, event, args);
				logger::trace("  -> critter '{}' [{:08X}]", ref->GetName(), ref->GetFormID());
			}
			return critters.size();
		}

		// Purely cosmetic. The hit shaders on each actor come from the spell application, not from here.
		void SpawnCue(RE::Projectile* a_projectile, const ShockSpell& a_info, const SurfaceHit& a_hit)
		{
			if (!Settings::GetSingleton()->spawnExplosionVFX || !a_info.vfx) {
				return;
			}
			const auto cell = a_projectile->GetParentCell();
			const auto handler = RE::TESDataHandler::GetSingleton();
			if (!cell || !handler) {
				return;
			}
			// Same route as Papyrus PlaceAtMe; an explosion reference detonates as soon as it is created.
			handler->CreateReferenceAtLocation(a_info.vfx, a_hit.point, RE::NiPoint3{}, cell, a_projectile->GetWorldspace(),
				nullptr, nullptr, RE::ObjectRefHandle(), false, true);
		}

		void Discharge(RE::Projectile* a_projectile, const ShockSpell& a_info, const SurfaceHit& a_hit)
		{
			const auto  settings = Settings::GetSingleton();
			const auto& runtime = a_projectile->GetProjectileRuntimeData();

			const auto shooter = runtime.shooter.get();
			const auto caster = shooter ? shooter->As<RE::Actor>() : nullptr;

			float effectiveness = 1.0f;
			if (settings->applyDualCastBonus && !a_info.noDualCastMods && (runtime.flags & static_cast<std::uint32_t>(RE::Projectile::Flags::kIsDual)) != 0) {
				effectiveness *= DualCastMultiplier();
			}

			const auto targets = CollectTargets(a_hit, caster);

			std::size_t discharged = 0;
			for (const auto& [actor, distance] : targets) {
				// The caster's instant caster is what the engine itself uses for weapon enchantments and
				// "apply spell on hit" perks: effects land on the target directly, credited to the caster,
				// with the caster's perks. Spells fired by traps have no actor to cast from; the target
				// applies the effect to itself in that case.
				auto magicCaster = caster ? caster->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant) : nullptr;
				if (!magicCaster) {
					magicCaster = actor->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant);
				}
				if (!magicCaster) {
					continue;
				}

				const float scaled = effectiveness * FalloffMultiplier(distance, settings->radius);
				magicCaster->CastSpellImmediate(a_info.contact, false, actor, scaled, false, 0.0f, caster);
				++discharged;

				logger::trace("  -> '{}' at {:.0f} units, effectiveness {:.2f}", actor->GetName(), distance, scaled);
			}

			const auto critters = ShockCritters(a_projectile, a_info, a_hit, caster);

			SpawnCue(a_projectile, a_info, a_hit);

			logger::debug("'{}' discharged into water at ({:.0f}, {:.0f}, {:.0f}) by '{}': {} actor(s) and {} critter(s) hit",
				a_info.source->GetName(), a_hit.point.x, a_hit.point.y, a_hit.point.z,
				caster ? caster->GetName() : "<no actor>", discharged, critters);
		}

		bool KindEnabled(Kind a_kind)
		{
			const auto settings = Settings::GetSingleton();
			switch (a_kind) {
			case Kind::kMissile:
				return settings->missiles;
			case Kind::kBeam:
				return settings->beams;
			case Kind::kCone:
				return settings->cones;
			case Kind::kFlame:
				return settings->flames;
			default:
				return false;
			}
		}
	}

	void OnProjectileUpdate(RE::Projectile* a_projectile, Kind a_kind, float a_delta)
	{
		const auto settings = Settings::GetSingleton();
		if (!settings->enabled || !KindEnabled(a_kind)) {
			return;
		}
		if (!a_projectile || a_projectile->IsDisabled() || a_projectile->IsDeleted() || !a_projectile->GetParentCell()) {
			return;
		}

		const auto spell = a_projectile->GetProjectileRuntimeData().spell;
		if (!spell) {
			return;  // arrows, bolts and the like
		}

		const auto info = SpellCache::GetSingleton()->Get(spell);
		if (!info) {
			return;
		}

		const auto hit = FindSurfaceCrossing(a_projectile, a_kind, a_delta);
		if (!hit) {
			return;
		}

		if (!g_throttle.Allow(a_projectile, *info)) {
			return;
		}

		if (const auto player = RE::PlayerCharacter::GetSingleton()) {
			logger::debug("'{}' crossed water at z {:.0f}, {:.0f} units from the player",
				info->source->GetName(), hit->surface.height, player->GetPosition().GetDistance(hit->point));
		}

		Discharge(a_projectile, *info, *hit);
	}

	void OnDataLoaded()
	{
		const auto& text = Settings::GetSingleton()->explosionOverride;
		if (text.empty()) {
			return;
		}

		// FormID~Plugin, e.g. 0x0C9B8B~Skyrim.esm
		const auto split = text.find('~');
		if (split == std::string::npos) {
			logger::warn("sExplosionOverride '{}' is not in FormID~Plugin form; ignoring", text);
			return;
		}

		RE::FormID localID = 0;
		try {
			localID = static_cast<RE::FormID>(std::stoul(text.substr(0, split), nullptr, 16));
		} catch (...) {
			logger::warn("sExplosionOverride '{}' has an invalid form id; ignoring", text);
			return;
		}
		const auto plugin = text.substr(split + 1);

		const auto handler = RE::TESDataHandler::GetSingleton();
		const auto explosion = handler ? handler->LookupForm<RE::BGSExplosion>(localID, plugin) : nullptr;
		if (!explosion) {
			logger::warn("sExplosionOverride '{}' did not resolve to an explosion; ignoring", text);
			return;
		}

		SpellCache::GetSingleton()->SetExplosionOverride(explosion);
		logger::info("Explosion override: '{}' [{:08X}]", explosion->GetName(), explosion->GetFormID());
	}
}
