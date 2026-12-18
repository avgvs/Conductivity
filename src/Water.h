#pragma once

// Water surface queries. No Havok, no collision layers: the engine already tracks the water
// plane that is relevant to every loaded reference (used for swimming/wading), every exterior
// cell stores its own water level, and the water system keeps axis-aligned bounds for every
// water object (cell water and placed water alike). All of these are plain height lookups.
//
// A point can sit under several candidate surfaces at once (a cell whose water level is a low
// lake that also holds a placed pond higher up), so queries work on the whole candidate set
// instead of trusting the first source that answers. Where the water system knows which water
// object owns a surface, that identity is kept so two separate ponds at the same height can be
// told apart.
namespace Water
{
	// The engine's "no water here" sentinel is -NI_INFINITY, which is -FLT_MAX (not -inf).
	inline constexpr float kNoWater = -RE::NI_INFINITY;

	[[nodiscard]] inline bool IsValid(float a_height) noexcept
	{
		return a_height > -1.0e30f;
	}

	struct Surface
	{
		float                     height{ kNoWater };
		const RE::TESWaterObject* object{ nullptr };  // owning water object when known; only valid during the current frame
	};

	// Every distinct water surface under a point. Small fixed capacity: a point is realistically
	// under one to three surfaces.
	class Surfaces
	{
	public:
		static constexpr std::size_t kCapacity = 8;

		void Add(float a_height, const RE::TESWaterObject* a_object = nullptr) noexcept;

		[[nodiscard]] std::size_t    Size() const noexcept { return _count; }
		[[nodiscard]] const Surface& operator[](std::size_t a_index) const noexcept { return _entries[a_index]; }

		// Highest surface strictly below a_maxZ: the first surface something falling from a_maxZ would pierce.
		[[nodiscard]] std::optional<Surface> HighestBelow(float a_maxZ) const noexcept;

		// Whether a point at height a_z is under a surface that belongs to the same body of water as a_hit.
		[[nodiscard]] bool CoversSameBody(float a_z, const Surface& a_hit, float a_tolerance) const;

	private:
		std::array<Surface, kCapacity> _entries{};
		std::size_t                    _count{ 0 };
	};

	// Collects the candidate surfaces at a_pos (X/Y only): placed water objects, the water level of
	// the cell that holds a_pos, and, when a_ref is given, the height the engine tracks for that
	// reference. Pass a_ref only when a_pos is where that reference is: a beam's end can be cells
	// away from the projectile, whose tracked height then describes the wrong water. a_fallbackCell
	// is used when no cell can be found at a_pos (interiors).
	[[nodiscard]] Surfaces SurfacesAt(const RE::TESObjectREFR* a_ref, const RE::NiPoint3& a_pos, RE::TESObjectCELL* a_fallbackCell = nullptr);

	// Whether two surfaces are the same body of water. Same water object: yes. Different objects:
	// only if their heights match within a_tolerance and their bounds touch (a lake spans several
	// cells and therefore several objects; two ponds that merely share a height do not touch).
	// Surfaces with no known object fall back to the height comparison alone.
	[[nodiscard]] bool SameBody(const Surface& a_lhs, const Surface& a_rhs, float a_tolerance);
}
