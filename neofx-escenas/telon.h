#pragma once
#include <obs-module.h>
#include <graphics/matrix4.h>

#define ID_TELON "neofx_telon"
#define NOMBRE_TELON "NeoFX: fondo"

enum tipo_telon {
	TELON_DEBAJO,  /* lo que haya debajo en la escena, pixelado */
	TELON_COLORES, /* degradado de dos colores */
};

/* Capa temporal que pone el modo de escena. Solo se toca desde el hilo gráfico. */
struct telon {
	obs_source_t *fuente;
	enum tipo_telon tipo;
	uint32_t cx, cy;
	float opacidad;
	uint32_t lineas; /* alto de la textura pequeña; cada bloque son 4x4 de sus puntos */
	uint32_t color1, color2;
	obs_weak_source_t *escena;
	obs_weak_source_t *camara; /* para su sombra */

	/* La captura de Reaccionar. Mientras viaja, el telón dibuja una copia con fundido y la de verdad
	 * espera en su capa; al llegar pasa delante, y el fondo la dibuja donde estaba. */
	obs_weak_source_t *captura;
	struct obs_sceneitem_crop recorte;
	struct matrix4 matriz;
	int capa; /* cuántas capas tenía debajo */
	bool posada;
	bool vuelo, espejo_x, espejo_y;
	struct vec2 centro, medida;
	float rot, opacidad_copia;
	float trazo; /* cuánto marco se ha dibujado, de 0 a 1 */
	float grosor; /* del marco, en una pantalla de 1080 */
	uint32_t color_marco;

	gs_effect_t *efecto;
	gs_texrender_t *mini, *copia, *silueta, *sombra;
	bool listo, copia_lista, sombra_lista;
};

/* Sustituye la referencia débil `*destino` por una a `s` (puede ser NULL). */
void telon_apuntar(obs_weak_source_t **destino, obs_source_t *s);

extern struct obs_source_info info_telon;
