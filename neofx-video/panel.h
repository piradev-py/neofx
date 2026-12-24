/* La ventana de Herramientas que comparten NeoFX Visual, Link y Overlay. */
#pragma once
#include <windows.h>

#define PANEL_CABECERA 199 /* id de las piezas que van sobre la franja oscura */

struct panel {
	const wchar_t *nombre;  /* «NeoFX: Overlay» */
	const char *version;
	COLORREF acento;
	const wchar_t *descripcion, *ayuda;
	const wchar_t *botones[4]; /* el primero, a lo ancho; el resto, en una fila debajo */
	void (*al_pulsar)(int boton, wchar_t *estado, size_t n);
};

void panel_abrir(const struct panel *p);
/* Franja oscura con una línea del color del plugin, y el color de las piezas que van encima. */
void panel_cabecera(HDC dc, HWND w, COLORREF acento);
INT_PTR panel_color_cabecera(HDC dc);
