#pragma once
// macOS mouselook. The game recenters the cursor every frame with
// sf::Mouse::setPosition, which SFML implements on macOS by posting a synthetic
// event that the OS drops unless the app has Accessibility permission, so the
// camera spun. Instead, freeze the cursor and read raw movement deltas.
#include <SFML/System/Vector2.hpp>

namespace macmouse
{
	// locked: cursor frozen at the window centre, movement collected as deltas
	void SetLocked(bool locked);
	// movement since the last call while locked, in window points (y down)
	// trackpad two-finger swipes are added to it too, like Blender's trackpad orbit
	sf::Vector2i TakeDelta();
	// trackpad pinch since the last call while locked, in mouse-wheel notches
	float TakeZoom();
}
