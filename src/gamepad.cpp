#include "gamepad.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

// Removes the small "drift" area around the centre and rescales the rest back to 0..1.
static void apply_deadzone(float &x, float &y, float dz)
{
	float mag = std::sqrt(x * x + y * y);
	if (mag <= dz) {
		x = y = 0;
		return;
	}
	float scaled = std::fmin(1.0f, (mag - dz) / (1.0f - dz));
	x = x / mag * scaled;
	y = y / mag * scaled;
}

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <xinput.h>

typedef DWORD(WINAPI *XInputGetStateFn)(DWORD, XINPUT_STATE *);

static XInputGetStateFn load_xinput()
{
	static bool tried = false;
	static XInputGetStateFn fn = nullptr;
	if (tried)
		return fn;
	tried = true;
	// Built into Windows 10/11 (xinput1_4); older name as a fallback.
	static const wchar_t *const dlls[] = {L"xinput1_4.dll", L"xinput9_1_0.dll", L"xinput1_3.dll"};
	for (const wchar_t *dll : dlls) {
		HMODULE h = LoadLibraryW(dll);
		if (h) {
			fn = (XInputGetStateFn)GetProcAddress(h, "XInputGetState");
			if (fn)
				break;
		}
	}
	return fn;
}

bool gamepad_read(float *lx, float *ly, float *rx, float *ry)
{
	XInputGetStateFn get = load_xinput();
	if (!get)
		return false;
	for (DWORD i = 0; i < XUSER_MAX_COUNT; i++) {
		XINPUT_STATE st = {};
		if (get(i, &st) != ERROR_SUCCESS)
			continue;
		const XINPUT_GAMEPAD &g = st.Gamepad;
		*lx = std::fmax(-1.0f, g.sThumbLX / 32767.0f);
		*ly = std::fmax(-1.0f, g.sThumbLY / 32767.0f);
		*rx = std::fmax(-1.0f, g.sThumbRX / 32767.0f);
		*ry = std::fmax(-1.0f, g.sThumbRY / 32767.0f);
		apply_deadzone(*lx, *ly, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE / 32767.0f);
		apply_deadzone(*rx, *ry, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE / 32767.0f);
		return true;
	}
	return false;
}

#else

// The plugin targets Windows. For automated tests a controller can be faked with
// L2D_TEST_PAD="lx,ly,rx,ry".
bool gamepad_read(float *lx, float *ly, float *rx, float *ry)
{
	const char *env = getenv("L2D_TEST_PAD");
	if (!env)
		return false;
	if (sscanf(env, "%f,%f,%f,%f", lx, ly, rx, ry) != 4)
		return false;
	apply_deadzone(*lx, *ly, 0.24f);
	apply_deadzone(*rx, *ry, 0.27f);
	return true;
}

#endif
