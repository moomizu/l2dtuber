#include "core-loader.hpp"
#include "l2d-model.hpp"
#include "plugin-support.h"

#include <obs-module.h>
#include <util/platform.h>
#include <util/bmem.h>

#include <mutex>
#include <vector>

#ifdef _WIN32
#include <windows.h>
static const char *kCoreFile = "Live2DCubismCore.dll";
#else
#include <dlfcn.h>
static const char *kCoreFile = "libLive2DCubismCore.so";
#endif

extern "C" const char *const l2d_core_function_names[];
extern "C" const int l2d_core_function_count;

namespace {
std::mutex g_lock;
void *g_lib = nullptr;
std::vector<void *> g_fns;
bool g_ready = false;
std::string g_error;
std::string g_version;
} // namespace

extern "C" void *l2d_core_fn(int index)
{
	return g_fns[(size_t)index];
}

std::string l2d_core_path()
{
	char *p = obs_module_config_path(kCoreFile);
	std::string out = p ? p : "";
	bfree(p);
	return out;
}

static void *open_lib(const std::string &path)
{
#ifdef _WIN32
	wchar_t *w = nullptr;
	os_utf8_to_wcs_ptr(path.c_str(), 0, &w);
	HMODULE h = w ? LoadLibraryW(w) : nullptr;
	bfree(w);
	return (void *)h;
#else
	return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
}

static void *find_fn(void *lib, const char *name)
{
#ifdef _WIN32
	return (void *)GetProcAddress((HMODULE)lib, name);
#else
	return dlsym(lib, name);
#endif
}

static void close_lib(void *lib)
{
#ifdef _WIN32
	FreeLibrary((HMODULE)lib);
#else
	dlclose(lib);
#endif
}

bool l2d_core_ensure_loaded()
{
	std::lock_guard<std::mutex> g(g_lock);
	if (g_ready)
		return true;

	std::string path = l2d_core_path();
	if (path.empty() || !os_file_exists(path.c_str())) {
		g_error = "Live2D Cubism Core isn't installed yet.";
		return false;
	}
	void *lib = open_lib(path);
	if (!lib) {
		g_error = "Couldn't open " + path;
		return false;
	}
	std::vector<void *> fns((size_t)l2d_core_function_count, nullptr);
	for (int i = 0; i < l2d_core_function_count; i++) {
		fns[(size_t)i] = find_fn(lib, l2d_core_function_names[i]);
		if (!fns[(size_t)i]) {
			close_lib(lib);
			g_error = std::string("The installed Live2D Cubism Core is too old (missing ") +
				  l2d_core_function_names[i] + "). Download it again.";
			return false;
		}
	}
	g_lib = lib;
	g_fns = fns;

	// csmGetVersion is function 0: 0xMMmmpppp
	unsigned v = ((unsigned (*)(void))g_fns[0])();
	g_version = std::to_string(v >> 24) + "." + std::to_string((v >> 16) & 0xFF) + "." + std::to_string(v & 0xFFFF);

	if (!l2d_framework_startup()) {
		g_error = "Live2D's framework failed to start.";
		return false;
	}
	g_ready = true;
	g_error.clear();
	obs_log(LOG_INFO, "Loaded Live2D Cubism Core %s from %s", g_version.c_str(), path.c_str());
	return true;
}

bool l2d_core_loaded()
{
	std::lock_guard<std::mutex> g(g_lock);
	return g_ready;
}

std::string l2d_core_version_text()
{
	std::lock_guard<std::mutex> g(g_lock);
	return g_version;
}

std::string l2d_core_last_error()
{
	std::lock_guard<std::mutex> g(g_lock);
	return g_error;
}

void l2d_core_unload()
{
	std::lock_guard<std::mutex> g(g_lock);
	if (g_ready)
		l2d_framework_shutdown();
	g_ready = false;
	if (g_lib)
		close_lib(g_lib);
	g_lib = nullptr;
	g_fns.clear();
}
