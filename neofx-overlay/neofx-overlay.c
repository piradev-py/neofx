/* NeoFX Overlay: lo que se pone encima del directo. Cada pieza vive en su archivo. */
#include <obs-module.h>
#include <stdio.h>
#include "../neofx-video/panel.h"

OBS_DECLARE_MODULE()

__declspec(dllimport) void obs_frontend_add_tools_menu_item(const char *nombre, void (*f)(void *), void *param);

extern struct obs_source_info banner_info, marco_info, fondo_info, cuenta_info;
int neofx_crear_carteles(int cual);
void aviso_iniciar(void);
void aviso_terminar(void);

#define CADENA2(x) #x
#define CADENA(x) CADENA2(x)

static void al_pulsar(int boton, wchar_t *estado, size_t n)
{
	const int creadas = neofx_crear_carteles(boton - 1); /* el primer botón, -1: todos */
	if (creadas)
		_snwprintf(estado, n - 1, L"✔  Listo: %d %ls.", creadas, creadas == 1 ? L"escena creada" : L"escenas creadas");
	else
		_snwprintf(estado, n - 1, L"Ya existe: no se ha tocado nada.");
}

/* Exportada para poder abrirla desde las pruebas. */
EXPORT void neofx_panel(void *u)
{
	UNUSED_PARAMETER(u);
	static const struct panel p = {
		.nombre = L"NeoFX: Overlay",
		.version = CADENA(NEOFX_VER),
		.acento = RGB(236, 72, 153),
		.descripcion = L"Lo que va encima de tu directo: marco para la cámara, banner de patrocinadores, fondos "
			       L"animados y carteles de inicio, pausa y fin.",
		.ayuda = L"•  Carteles: pulsa un botón de arriba y aparecen las escenas. Mueve las cosas con el ratón; "
			 L"doble clic en el nombre de una fuente para cambiar texto, logo o minutos.\n"
			 L"•  Banner y Fondo: en Fuentes, + → «NeoFX Banner» o «NeoFX Fondo».\n"
			 L"•  Marco: clic derecho en tu cámara → Filtros → + → «NeoFX Marco».",
		.botones = {L"Crear mis carteles (los tres)", L"Solo Inicio", L"Solo Pausa", L"Solo Fin"},
		.al_pulsar = al_pulsar,
	};
	panel_abrir(&p);
}

bool obs_module_load(void)
{
	obs_register_source(&banner_info);
	obs_register_source(&marco_info);
	obs_register_source(&fondo_info);
	obs_register_source(&cuenta_info);
	obs_frontend_add_tools_menu_item("NeoFX: Overlay", neofx_panel, NULL);
	aviso_iniciar();
	return true;
}

void obs_module_unload(void)
{
	aviso_terminar();
}
