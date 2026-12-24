/* NeoFX Overlay: lo que se pone encima del directo. Cada pieza vive en su archivo. */
#include <obs-module.h>

OBS_DECLARE_MODULE()

extern struct obs_source_info banner_info, marco_info, fondo_info, cartel_info;

bool obs_module_load(void)
{
	obs_register_source(&banner_info);
	obs_register_source(&marco_info);
	obs_register_source(&fondo_info);
	obs_register_source(&cartel_info);
	return true;
}
