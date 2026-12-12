// Where is the mouse? Returns -1..1 across the screen the mouse is on (right / up = +).
#include "cursor.hpp"

#include <cstdlib>
#include <cstdio>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

bool cursor_get_normalized(float *x, float *y)
{
	POINT p;
	if (!GetCursorPos(&p))
		return false;
	HMONITOR mon = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
	MONITORINFO mi = {};
	mi.cbSize = sizeof(mi);
	if (!GetMonitorInfo(mon, &mi))
		return false;
	const RECT &r = mi.rcMonitor;
	float w = (float)(r.right - r.left), h = (float)(r.bottom - r.top);
	if (w <= 0 || h <= 0)
		return false;
	*x = ((float)(p.x - r.left) / w) * 2.0f - 1.0f;
	*y = 1.0f - ((float)(p.y - r.top) / h) * 2.0f;
	return true;
}

#else

// Not used for streaming (the plugin targets Windows). For automated tests the
// cursor can be faked with L2D_TEST_CURSOR="x,y".
bool cursor_get_normalized(float *x, float *y)
{
	const char *env = getenv("L2D_TEST_CURSOR");
	if (!env)
		return false;
	return sscanf(env, "%f,%f", x, y) == 2;
}

#endif
