// Live2D Cubism Core isn't part of this plugin. The user downloads it from Live2D (see
// core-download.cpp) and we load it from disk at runtime.
#pragma once

#include <string>

#ifdef __cplusplus
extern "C" {
#endif
// Pointer to Core function number `index` (see core-shim.cpp). Only valid once loaded.
void *l2d_core_fn(int index);
#ifdef __cplusplus
}
#endif

// Where the downloaded core lives: OBS's plugin settings folder for this plugin.
std::string l2d_core_path();

// Loads the core library from l2d_core_path() and starts Live2D's framework.
// Safe to call repeatedly; returns true once everything is ready.
bool l2d_core_ensure_loaded();
bool l2d_core_loaded();
std::string l2d_core_version_text(); // e.g. "6.0.1"
std::string l2d_core_last_error();
void l2d_core_unload();
