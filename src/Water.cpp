#include "Water.h"

#include "Settings.h"

namespace Water
{
	namespace
	{
		// Bounds taller than this are sloped water (waterfalls, rapids), not a flat surface.
		constexpr float kMaxFlatBoundHeight = 10.0f;

		// How close two water objects' bounds must come to count as touching. Adjacent cell water
		// objects share an edge exactly; the margin absorbs float noise and small seams.
		constexpr float kTouchMargin = 64.0f;

		bool IsFlat(const RE::BSMultiBoundAABB& a_bound) noexcept
		{
			return a_bound.size.z <= kMaxFlatBoundHeight;
		}

		bool ContainsXY(const RE::BSMultiBoundAABB& a_bound, const RE::NiPoint3& a_pos) noexcept
		{
			const auto& c = a_bound.center;
			const auto& s = a_bound.size;
			return a_pos.x >= c.x - s.x && a_pos.x <= c.x + s.x &&
			       a_pos.y >= c.y - s.y && a_pos.y <= c.y + s.y;
		}

		bool TouchXY(const RE::BSMultiBoundAABB& a_lhs, const RE::BSMultiBoundAABB& a_rhs, float a_margin) noexcept
		{
			const auto& lc = a_lhs.center;
			const auto& ls = a_lhs.size;
			const auto& rc = a_rhs.center;
			const auto& rs = a_rhs.size;
			return std::fabs(lc.x - rc.x) <= ls.x + rs.x + a_margin &&
			       std::fabs(lc.y - rc.y) <= ls.y + rs.y + a_margin;
		}

		bool IsUsable(const RE::TESWaterObject* a_object, bool a_ignoreDangerous) noexcept
		{
			if (!a_object) {
				return false;
			}
			if (a_ignoreDangerous && a_object->waterType && a_object->waterType->GetDangerous()) {
				return false;
			}
			return true;
		}

		// Reports every water object whose flat bounds contain the point, not just the first, so
		// stacked bodies are all visible to the caller.
		void AddFromWaterSystem(Surfaces& a_out, const RE::NiPoint3& a_pos, bool a_ignoreDangerous)
		{
			const auto system = RE::TESWaterSystem::GetSingleton();
			if (!system) {
				return;
			}

			const RE::BSSpinLockGuard guard(system->lock);

			for (const auto& objectPtr : system->waterObjects) {
				const auto object = objectPtr.get();
				if (!IsUsable(object, a_ignoreDangerous)) {
					continue;
				}
				for (const auto& boundPtr : object->multiBounds) {
					const auto bound = boundPtr.get();
					if (bound && IsFlat(*bound) && ContainsXY(*bound, a_pos)) {
						a_out.Add(bound->center.z, object);
						break;  // one entry per object
					}
				}
			}
		}

		// Any flat bound of a_lhs within kTouchMargin of any flat bound of a_rhs.
		bool ObjectsTouch(const RE::TESWaterObject* a_lhs, const RE::TESWaterObject* a_rhs)
		{
			const auto system = RE::TESWaterSystem::GetSingleton();
			if (!system) {
				return false;
			}

			const RE::BSSpinLockGuard guard(system->lock);

			// Both pointers were read from the water system earlier this frame; confirm they are still live
			// before touching their bounds.
			bool lhsLive = false;
			bool rhsLive = false;
			for (const auto& objectPtr : system->waterObjects) {
				const auto object = objectPtr.get();
				lhsLive = lhsLive || object == a_lhs;
				rhsLive = rhsLive || object == a_rhs;
			}
			if (!lhsLive || !rhsLive) {
				return false;
			}

			for (const auto& lhsPtr : a_lhs->multiBounds) {
				const auto lhs = lhsPtr.get();
				if (!lhs || !IsFlat(*lhs)) {
					continue;
				}
				for (const auto& rhsPtr : a_rhs->multiBounds) {
					const auto rhs = rhsPtr.get();
					if (rhs && IsFlat(*rhs) && TouchXY(*lhs, *rhs, kTouchMargin)) {
						return true;
					}
				}
			}
			return false;
		}
	}

	void Surfaces::Add(float a_height, const RE::TESWaterObject* a_object) noexcept
	{
		if (!IsValid(a_height)) {
			return;
		}
		for (std::size_t i = 0; i < _count; ++i) {
			auto& entry = _entries[i];
			if (std::fabs(entry.height - a_height) >= 0.5f) {
				continue;
			}
			// Same plane reported twice. Keep one entry, but never lose a known owner.
			if (!entry.object) {
				entry.object = a_object;
				return;
			}
			if (!a_object || entry.object == a_object) {
				return;
			}
			// Two different objects at the same height here: keep both, identity decides later.
		}
		if (_count < kCapacity) {
			_entries[_count++] = Surface{ a_height, a_object };
		}
	}

	std::optional<Surface> Surfaces::HighestBelow(float a_maxZ) const noexcept
	{
		std::optional<Surface> best;
		for (std::size_t i = 0; i < _count; ++i) {
			const auto& entry = _entries[i];
			if (entry.height < a_maxZ && (!best || entry.height > best->height)) {
				best = entry;
			}
		}
		return best;
	}

	bool Surfaces::CoversSameBody(float a_z, const Surface& a_hit, float a_tolerance) const
	{
		for (std::size_t i = 0; i < _count; ++i) {
			const auto& entry = _entries[i];
			if (entry.height > a_z && SameBody(entry, a_hit, a_tolerance)) {
				return true;
			}
		}
		return false;
	}

	Surfaces SurfacesAt(const RE::TESObjectREFR* a_ref, const RE::NiPoint3& a_pos, RE::TESObjectCELL* a_fallbackCell)
	{
		Surfaces surfaces;

		// Water objects first so their identity is attached to the plane; the plain heights below
		// then merge into those entries when they describe the same plane.
		AddFromWaterSystem(surfaces, a_pos, Settings::GetSingleton()->ignoreDangerousWater);

		if (a_ref) {
			// loadedData->relevantWaterHeight when the engine has one, else the cell's water level.
			surfaces.Add(a_ref->GetWaterHeight());
		}

		// The water level of the cell that holds the point itself, not the reference's cell: the
		// tracked height above may be a placed pond while the point is over the cell's lake, or the
		// point may be in another cell altogether.
		RE::TESObjectCELL* cell = nullptr;
		if (const auto tes = RE::TES::GetSingleton()) {
			cell = tes->GetCell(a_pos);
		}
		if (!cell) {
			cell = a_fallbackCell ? a_fallbackCell : (a_ref ? a_ref->GetParentCell() : nullptr);
		}
		if (cell) {
			float height = kNoWater;
			if (cell->GetWaterHeight(a_pos, height)) {
				surfaces.Add(height);
			}
			surfaces.Add(cell->GetExteriorWaterHeight());
		}

		return surfaces;
	}

	bool SameBody(const Surface& a_lhs, const Surface& a_rhs, float a_tolerance)
	{
		if (a_lhs.object && a_rhs.object) {
			if (a_lhs.object == a_rhs.object) {
				return true;
			}
			if (std::fabs(a_lhs.height - a_rhs.height) > a_tolerance) {
				return false;
			}
			return ObjectsTouch(a_lhs.object, a_rhs.object);
		}
		return std::fabs(a_lhs.height - a_rhs.height) <= a_tolerance;
	}
}
