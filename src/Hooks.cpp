#include "Hooks.h"

#include "Conductor.h"

namespace Hooks
{
	namespace
	{
		// Projectile::UpdateImpl(float a_delta): SE/AE vtable index 0xAB, VR 0xAC.
		// The original runs first so the projectile is already at this frame's position.
		template <class T, Conductor::Kind kind>
		struct UpdateImpl
		{
			static void thunk(T* a_projectile, float a_delta)
			{
				func(a_projectile, a_delta);
				Conductor::OnProjectileUpdate(a_projectile, kind, a_delta);
			}
			static inline REL::Relocation<decltype(thunk)> func;

			static void Install()
			{
				REL::Relocation<std::uintptr_t> vtbl{ T::VTABLE[0] };
				func = vtbl.write_vfunc(REL::Relocate(0xAB, 0xAB, 0xAC), thunk);
				logger::info("Hooked {}::UpdateImpl", typeid(T).name());
			}
		};
	}

	void Install()
	{
		UpdateImpl<RE::MissileProjectile, Conductor::Kind::kMissile>::Install();
		UpdateImpl<RE::BeamProjectile, Conductor::Kind::kBeam>::Install();
		UpdateImpl<RE::ConeProjectile, Conductor::Kind::kCone>::Install();
		UpdateImpl<RE::FlameProjectile, Conductor::Kind::kFlame>::Install();
	}
}
