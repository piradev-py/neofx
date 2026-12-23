/* NeoFX Link: vídeo de un PC a otro por la red de casa. El mismo plugin en los dos; ver PLAN.md. */
#include "red.h"

OBS_DECLARE_MODULE()

/* De obs-frontend-api.h */
#define EVENTO_SALIR 17 /* OBS_FRONTEND_EVENT_EXIT */
#define EVENTO_CARGADO 26 /* OBS_FRONTEND_EVENT_FINISHED_LOADING */
__declspec(dllimport) void obs_frontend_add_tools_menu_item(const char *nombre, void (*f)(void *), void *param);
__declspec(dllimport) void obs_frontend_add_event_callback(void (*f)(int, void *), void *param);

extern struct obs_output_info info_salida;
extern struct obs_output_info info_salida_cpu;
extern struct obs_source_info info_recibir, info_audio;
void enviar_menu(void *p);
void enviar_parar(void);
void enviar_restaurar(void);
void enviar_proc(void *p, calldata_t *cd);
void aviso_iniciar(void);
void aviso_terminar(void);

/* Al cerrar OBS hay que soltar el codificador antes de que desmonte el vídeo. */
static void al_evento(int evento, void *p)
{
	(void)p;
	if (evento == EVENTO_SALIR)
		enviar_parar();
	else if (evento == EVENTO_CARGADO)
		enviar_restaurar();
}

MODULE_EXPORT const char *obs_module_description(void)
{
	return "NeoFX Link: envía el vídeo de un PC a otro.";
}

bool obs_module_load(void)
{
	WSADATA w;
	if (WSAStartup(MAKEWORD(2, 2), &w))
		return false;
	obs_register_output(&info_salida);
	obs_register_output(&info_salida_cpu);
	obs_register_source(&info_recibir);
	obs_register_source(&info_audio);
	proc_handler_add(obs_get_proc_handler(), "void neofx_link_enviar(in bool activar, in bool cpu, out bool activo)",
			 enviar_proc, NULL);
	obs_frontend_add_tools_menu_item("NeoFX: enviar a otro PC", enviar_menu, NULL);
	obs_frontend_add_event_callback(al_evento, NULL);
	aviso_iniciar();
	return true;
}

void obs_module_unload(void)
{
	aviso_terminar();
	enviar_parar();
	WSACleanup();
}
