#pragma once

namespace Hooks
{
	// Patches the UpdateImpl vtable slot of every projectile class that can carry a spell.
	void Install();
}
