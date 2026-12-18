#include "Settings.h"

namespace
{
	// Relative to the game root, which is the working directory while Skyrim runs.
	constexpr auto INI_PATH = "Data/SKSE/Plugins/Conductivity.ini"sv;

	std::string Trim(std::string_view a_text)
	{
		constexpr auto whitespace = " \t\r\n"sv;
		const auto     first = a_text.find_first_not_of(whitespace);
		if (first == std::string_view::npos) {
			return {};
		}
		const auto last = a_text.find_last_not_of(whitespace);
		return std::string{ a_text.substr(first, last - first + 1) };
	}

	std::string Lower(std::string a_text)
	{
		std::ranges::transform(a_text, a_text.begin(), [](unsigned char a_ch) { return static_cast<char>(std::tolower(a_ch)); });
		return a_text;
	}

	// Minimal INI reader: [section], key = value, ';' or '#' comments. Keys are case-insensitive.
	class Ini
	{
	public:
		bool Load(const std::filesystem::path& a_path)
		{
			std::ifstream file(a_path);
			if (!file) {
				return false;
			}

			std::string line;
			std::string section;
			while (std::getline(file, line)) {
				const auto text = Trim(line);
				if (text.empty() || text.front() == ';' || text.front() == '#') {
					continue;
				}
				if (text.front() == '[' && text.back() == ']') {
					section = Lower(Trim(text.substr(1, text.size() - 2)));
					continue;
				}
				const auto eq = text.find('=');
				if (eq == std::string::npos) {
					continue;
				}
				const auto key = Lower(Trim(text.substr(0, eq)));
				auto       value = Trim(text.substr(eq + 1));
				if (const auto comment = value.find(" ;"); comment != std::string::npos) {
					value = Trim(value.substr(0, comment));
				}
				_values[section + "." + key] = value;
			}
			return true;
		}

		bool GetBool(std::string_view a_section, std::string_view a_key, bool a_default) const
		{
			const auto raw = Find(a_section, a_key);
			if (!raw) {
				return a_default;
			}
			const auto value = Lower(*raw);
			if (value == "1" || value == "true" || value == "yes" || value == "on") {
				return true;
			}
			if (value == "0" || value == "false" || value == "no" || value == "off") {
				return false;
			}
			return a_default;
		}

		float GetFloat(std::string_view a_section, std::string_view a_key, float a_default) const
		{
			const auto raw = Find(a_section, a_key);
			if (!raw) {
				return a_default;
			}
			try {
				return std::stof(*raw);
			} catch (...) {
				return a_default;
			}
		}

		int GetInt(std::string_view a_section, std::string_view a_key, int a_default) const
		{
			const auto raw = Find(a_section, a_key);
			if (!raw) {
				return a_default;
			}
			try {
				return std::stoi(*raw);
			} catch (...) {
				return a_default;
			}
		}

		std::string GetString(std::string_view a_section, std::string_view a_key, std::string_view a_default) const
		{
			const auto raw = Find(a_section, a_key);
			return raw ? *raw : std::string{ a_default };
		}

	private:
		const std::string* Find(std::string_view a_section, std::string_view a_key) const
		{
			const auto it = _values.find(Lower(std::string{ a_section } + "." + std::string{ a_key }));
			return it != _values.end() ? &it->second : nullptr;
		}

		std::unordered_map<std::string, std::string> _values;
	};

	void ApplyLogLevel(int a_level)
	{
		const auto level = static_cast<spdlog::level::level_enum>(std::clamp(a_level, 0, static_cast<int>(spdlog::level::off)));
		spdlog::set_level(level);
		spdlog::flush_on(level);
	}
}

Settings* Settings::GetSingleton()
{
	static Settings singleton;
	return &singleton;
}

void Settings::Load()
{
	Ini ini;
	if (!ini.Load(std::filesystem::path{ INI_PATH })) {
		logger::warn("{} not found, using defaults", INI_PATH);
		ApplyLogLevel(logLevel);
		return;
	}

	enabled = ini.GetBool("General"sv, "bEnabled"sv, enabled);
	radius = std::max(0.0f, ini.GetFloat("General"sv, "fRadius"sv, radius));
	distanceFalloff = ini.GetBool("General"sv, "bDistanceFalloff"sv, distanceFalloff);
	minEffectiveness = std::clamp(ini.GetFloat("General"sv, "fMinEffectiveness"sv, minEffectiveness), 0.0f, 1.0f);
	affectCaster = ini.GetBool("General"sv, "bAffectCaster"sv, affectCaster);
	affectCasterAllies = ini.GetBool("General"sv, "bAffectCasterAllies"sv, affectCasterAllies);
	applyDualCastBonus = ini.GetBool("General"sv, "bApplyDualCastBonus"sv, applyDualCastBonus);
	affectCritters = ini.GetBool("General"sv, "bAffectCritters"sv, affectCritters);
	concentrationInterval = std::max(0.05f, ini.GetFloat("General"sv, "fConcentrationInterval"sv, concentrationInterval));

	sameWaterTolerance = std::max(0.0f, ini.GetFloat("Water"sv, "fSameWaterTolerance"sv, sameWaterTolerance));
	ignoreDangerousWater = ini.GetBool("Water"sv, "bIgnoreDangerousWater"sv, ignoreDangerousWater);

	missiles = ini.GetBool("Projectiles"sv, "bMissiles"sv, missiles);
	beams = ini.GetBool("Projectiles"sv, "bBeams"sv, beams);
	cones = ini.GetBool("Projectiles"sv, "bCones"sv, cones);
	flames = ini.GetBool("Projectiles"sv, "bFlames"sv, flames);

	spawnExplosionVFX = ini.GetBool("Effects"sv, "bSpawnExplosionVFX"sv, spawnExplosionVFX);
	explosionOverride = ini.GetString("Effects"sv, "sExplosionOverride"sv, explosionOverride);

	logLevel = ini.GetInt("Debug"sv, "iLogLevel"sv, logLevel);
	ApplyLogLevel(logLevel);

	logger::info(
		"Settings: enabled={} radius={} falloff={} minEff={} caster={} allies={} dualCast={} critters={} concInterval={} "
		"waterTol={} ignoreDangerous={} missiles={} beams={} cones={} flames={} vfx={} override='{}' log={}",
		enabled, radius, distanceFalloff, minEffectiveness, affectCaster, affectCasterAllies, applyDualCastBonus,
		affectCritters, concentrationInterval, sameWaterTolerance, ignoreDangerousWater, missiles, beams, cones, flames,
		spawnExplosionVFX, explosionOverride, logLevel);
}
