#include <obs-module.h>
#include "plugin-support.h"
#include "l2d-model.hpp"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE(PLUGIN_NAME, "en-US")

extern struct obs_source_info live2d_source_info;

bool obs_module_load(void)
{
	if (!l2d_framework_startup()) {
		obs_log(LOG_ERROR, "Live2D Cubism failed to start");
		return false;
	}
	obs_register_source(&live2d_source_info);
	obs_log(LOG_INFO, "plugin loaded (version %s)", PLUGIN_VERSION);
	return true;
}

void obs_module_unload(void)
{
	l2d_framework_shutdown();
}

const char *obs_module_description(void)
{
	return "Live2D VTuber model source: mic lip sync, blinking, breathing, mouse follow, VTube Studio customisation.";
}
