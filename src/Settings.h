#pragma once

// Values come from Data/SKSE/Plugins/Conductivity.ini; every field below is the default
// used when the file or the key is missing.
class Settings
{
public:
	static Settings* GetSingleton();

	void Load();

	// [General]
	bool  enabled{ true };
	float radius{ 450.0f };
	bool  distanceFalloff{ true };
	float minEffectiveness{ 0.25f };
	bool  affectCaster{ false };
	bool  affectCasterAllies{ true };
	bool  applyDualCastBonus{ true };
	bool  affectCritters{ true };
	float concentrationInterval{ 1.0f };

	// [Water]
	float sameWaterTolerance{ 64.0f };
	bool  ignoreDangerousWater{ true };

	// [Projectiles]
	bool missiles{ true };
	bool beams{ true };
	bool cones{ true };
	bool flames{ true };

	// [Effects]
	bool        spawnExplosionVFX{ true };
	std::string explosionOverride;  // "0x123456~Plugin.esp", resolved after kDataLoaded

	// [Debug]
	int logLevel{ 2 };

private:
	Settings() = default;
};
