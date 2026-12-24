/* NeoFX Overlay: lo que se pone encima del directo. Cada pieza vive en su archivo. */
#include <obs-module.h>

OBS_DECLARE_MODULE()

__declspec(dllimport) void obs_frontend_add_tools_menu_item(const char *nombre, void (*f)(void *), void *param);

extern struct obs_source_info banner_info, marco_info, fondo_info, cuenta_info;
void carteles_menu(void *u);

bool obs_module_load(void)
{
	obs_register_source(&banner_info);
	obs_register_source(&marco_info);
	obs_register_source(&fondo_info);
	obs_register_source(&cuenta_info);
	obs_frontend_add_tools_menu_item("NeoFX: crear mis carteles", carteles_menu, NULL);
	return true;
}
