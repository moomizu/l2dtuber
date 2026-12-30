#include <obs-module.h>
#include "plugin-support.h"
#include "core-loader.hpp"
#include "core-download.hpp"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE(PLUGIN_NAME, "en-US")

extern struct obs_source_info live2d_source_info;

bool obs_module_load(void)
{
	// Live2D Cubism Core is downloaded separately by the user; load it if it's already there.
	if (!l2d_core_ensure_loaded())
		obs_log(LOG_INFO, "Live2D Cubism Core not loaded yet: %s", l2d_core_last_error().c_str());
	obs_register_source(&live2d_source_info);
	obs_log(LOG_INFO, "plugin loaded (version %s)", PLUGIN_VERSION);
	return true;
}

void obs_module_unload(void)
{
	core_download_shutdown();
	l2d_core_unload();
}

const char *obs_module_description(void)
{
	return "L2DTuber: a lightweight Live2D VTuber source with mic lip sync, blinking, breathing, idle animations, mouse follow and VTube Studio customisation.";
}
