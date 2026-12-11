// See MacMouse.h. Compiled with -fobjc-arc.
#import <AppKit/AppKit.h>
#include "MacMouse.h"
#include <cmath>
#include <cstdlib>

namespace
{
	bool locked = false;
	double acc_x = 0, acc_y = 0;
	double acc_zoom = 0;
	id monitor = nil;

	// one full pinch (magnification ~1.0) is worth this many wheel notches
	const double kPinchToWheel = 4.0;

	NSEvent *Handle(NSEvent *e)
	{
		if (!locked) return e; // menus and debug panels get every event unchanged

		switch (e.type)
		{
		case NSEventTypeScrollWheel:
			if (!e.hasPreciseScrollingDeltas) return e; // real wheel: SFML turns it into zoom
			// trackpad two-finger swipe: turn the camera like Blender's trackpad orbit.
			// Momentum after lifting the fingers is dropped, as Blender does.
			if (e.momentumPhase == NSEventPhaseNone)
			{
				// make the sign follow the fingers whatever "natural scrolling" is set to,
				// so a swipe right turns the same way as moving one finger right
				double s = e.isDirectionInvertedFromDevice ? 1.0 : -1.0;
				acc_x += s * e.scrollingDeltaX;
				acc_y += s * e.scrollingDeltaY;
			}
			return nil; // swallow, or SFML would also zoom on every swipe
		case NSEventTypeMagnify:
			acc_zoom += e.magnification * kPinchToWheel; // pinch out = zoom in, like wheel up
			return nil;
		default:
			// deltaY is positive downward, like SFML window coords
			acc_x += e.deltaX;
			acc_y += e.deltaY;
			return e;
		}
	}

	void InstallMonitor()
	{
		if (monitor) return;
		NSEventMask mask = NSEventMaskMouseMoved | NSEventMaskLeftMouseDragged |
		                   NSEventMaskRightMouseDragged | NSEventMaskOtherMouseDragged |
		                   NSEventMaskScrollWheel | NSEventMaskMagnify;
		monitor = [NSEvent addLocalMonitorForEventsMatchingMask:mask handler:^NSEvent *(NSEvent *e) {
			return Handle(e);
		}];
		// never leave the system cursor detached if the game exits while locked
		atexit([] { CGAssociateMouseAndMouseCursorPosition(true); });
	}

	void WarpToWindowCentre()
	{
		NSWindow *w = [NSApp keyWindow];
		if (!w) return;
		NSRect f = w.frame;
		// CG global coordinates have the origin at the top-left of the primary display
		CGFloat primary_h = NSScreen.screens.firstObject.frame.size.height;
		CGWarpMouseCursorPosition(CGPointMake(NSMidX(f), primary_h - NSMidY(f)));
	}
}

void macmouse::SetLocked(bool lock)
{
	InstallMonitor();
	if (lock == locked) return;
	locked = lock;
	acc_x = acc_y = acc_zoom = 0;
	if (lock) WarpToWindowCentre(); // no permission needed, unlike posting an event
	CGAssociateMouseAndMouseCursorPosition(!lock);
}

sf::Vector2i macmouse::TakeDelta()
{
	// keep the fractional part so slow movements are not lost
	int dx = (int)std::trunc(acc_x), dy = (int)std::trunc(acc_y);
	acc_x -= dx;
	acc_y -= dy;
	return sf::Vector2i(dx, dy);
}

float macmouse::TakeZoom()
{
	float z = (float)acc_zoom;
	acc_zoom = 0;
	return z;
}
