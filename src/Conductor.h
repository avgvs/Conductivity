#pragma once

// Detects a shock projectile crossing a water surface and discharges the spell into
// every actor standing in that water around the crossing point.
namespace Conductor
{
	enum class Kind
	{
		kMissile,
		kBeam,
		kCone,
		kFlame
	};

	// Called from the projectile Update hooks after the engine has moved the projectile this frame.
	void OnProjectileUpdate(RE::Projectile* a_projectile, Kind a_kind, float a_delta);

	// Resolves settings that need the load order (explosion override form).
	void OnDataLoaded();
}
