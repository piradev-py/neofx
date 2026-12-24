/* Copia de fuente: enseña otra fuente y admite sus propios filtros.
 * OBS comparte los filtros entre todas las apariciones de una misma fuente; aquí no.
 * No captura nada: vuelve a dibujar la imagen que el original ya tiene en la gráfica. */
#include "../neofx-video/icono.h"
#include <obs-module.h>
#include <stdio.h>
#include <windows.h>

#define REINTENTO 0.5f
#define LARGO_UUID 40

static SRWLOCK cerrojo = SRWLOCK_INIT;

struct copia {
	obs_source_t *fuente;
	char uuid[LARGO_UUID];
	bool con_filtros;
	float espera;
	volatile LONG cambiada;
	gs_texrender_t *minima;
	obs_source_t *original; /* lo cambia el hilo gráfico; los demás lo leen con tomar() */
};

/* Devuelve una referencia, o NULL. */
static obs_source_t *tomar(struct copia *c)
{
	AcquireSRWLockShared(&cerrojo);
	obs_source_t *s = c->original ? obs_source_get_ref(c->original) : NULL;
	ReleaseSRWLockShared(&cerrojo);
	return s;
}

/* Se queda con la referencia de `nuevo`. */
static void cambiar_original(struct copia *c, obs_source_t *nuevo)
{
	AcquireSRWLockExclusive(&cerrojo);
	obs_source_t *viejo = c->original;
	c->original = nuevo;
	ReleaseSRWLockExclusive(&cerrojo);
	if (viejo) {
		obs_source_remove_active_child(c->fuente, viejo);
		obs_source_release(viejo);
	}
}

static const char *copia_nombre(void *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	return "NeoFX: copia de fuente";
}

static void copia_actualizar(void *datos, obs_data_t *ajustes)
{
	struct copia *c = datos;
	snprintf(c->uuid, sizeof(c->uuid), "%s", obs_data_get_string(ajustes, "original"));
	c->con_filtros = obs_data_get_bool(ajustes, "con_filtros");
	InterlockedExchange(&c->cambiada, 1);
}

static void *copia_crear(obs_data_t *ajustes, obs_source_t *fuente)
{
	struct copia *c = bzalloc(sizeof(*c));
	c->fuente = fuente;
	copia_actualizar(c, ajustes);
	return c;
}

static void copia_destruir(void *datos)
{
	struct copia *c = datos;
	cambiar_original(c, NULL);
	obs_enter_graphics();
	gs_texrender_destroy(c->minima);
	obs_leave_graphics();
	bfree(c);
}

static void copia_tick(void *datos, float segundos)
{
	struct copia *c = datos;
	if (c->original && obs_source_removed(c->original))
		cambiar_original(c, NULL);

	/* Al abrir OBS el original puede cargarse después; también reaparece si se deshace un borrado. */
	c->espera += segundos;
	const bool cambiada = InterlockedExchange(&c->cambiada, 0);
	if (!cambiada && (c->original || !*c->uuid || c->espera < REINTENTO))
		return;
	c->espera = 0.0f;
	obs_source_t *nuevo = *c->uuid ? obs_get_source_by_uuid(c->uuid) : NULL;
	if (nuevo == c->original) {
		obs_source_release(nuevo);
		return;
	}
	cambiar_original(c, NULL);
	if (!nuevo)
		return;
	/* OBS lo rechaza si se formaría un bucle, como copiar la escena que contiene esta copia. */
	if (!obs_source_removed(nuevo) && obs_source_add_active_child(c->fuente, nuevo))
		cambiar_original(c, nuevo);
	else
		obs_source_release(nuevo);
}

static void primer_filtro(obs_source_t *padre, obs_source_t *filtro, void *p)
{
	UNUSED_PARAMETER(padre);
	obs_source_t **primero = p;
	if (!*primero)
		*primero = obs_source_get_ref(filtro);
}

static void copia_dibujar(void *datos, gs_effect_t *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	struct copia *c = datos;
	obs_source_t *original = tomar(c);
	obs_source_t *filtro = NULL;
	if (!original)
		return;

	/* El primer filtro de la cadena recibe la fuente en bruto: saltárselo la dibuja sin ningún filtro. */
	if (!c->con_filtros)
		obs_source_enum_filters(original, primer_filtro, &filtro);
	if (!filtro) {
		obs_source_video_render(original);
	} else {
		if (obs_source_get_output_flags(original) & OBS_SOURCE_ASYNC) {
			/* OBS solo actualiza una cámara al dibujarla entera; si está oculta, la copia se congelaría. */
			if (!c->minima)
				c->minima = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
			gs_texrender_reset(c->minima);
			if (gs_texrender_begin(c->minima, 1, 1)) {
				gs_ortho(0.0f, 1.0f, 0.0f, 1.0f, -100.0f, 100.0f);
				obs_source_video_render(original);
				gs_texrender_end(c->minima);
			}
		}
		obs_source_skip_video_filter(filtro);
		obs_source_release(filtro);
	}
	obs_source_release(original);
}

static uint32_t medir(struct copia *c, uint32_t (*entera)(obs_source_t *), uint32_t (*en_bruto)(obs_source_t *))
{
	obs_source_t *original = tomar(c);
	const uint32_t n = original ? (c->con_filtros ? entera : en_bruto)(original) : 0;
	obs_source_release(original);
	return n;
}

static uint32_t copia_ancho(void *datos)
{
	return medir(datos, obs_source_get_width, obs_source_get_base_width);
}

static uint32_t copia_alto(void *datos)
{
	return medir(datos, obs_source_get_height, obs_source_get_base_height);
}

static void copia_enumerar(void *datos, obs_source_enum_proc_t avisar, void *param)
{
	struct copia *c = datos;
	obs_source_t *original = tomar(c);
	if (original)
		avisar(c->fuente, original, param);
	obs_source_release(original);
}

static enum gs_color_space copia_color(void *datos, size_t n, const enum gs_color_space *preferidos)
{
	obs_source_t *original = tomar(datos);
	const enum gs_color_space espacio = original ? obs_source_get_color_space(original, n, preferidos) : GS_CS_SRGB;
	obs_source_release(original);
	return espacio;
}

struct listado {
	obs_property_t *lista;
	obs_source_t *propia;
};

static bool listar(void *p, obs_source_t *s)
{
	struct listado *l = p;
	if (s != l->propia && (obs_source_get_output_flags(s) & OBS_SOURCE_VIDEO))
		obs_property_list_add_string(l->lista, obs_source_get_name(s), obs_source_get_uuid(s));
	return true;
}

static obs_properties_t *copia_propiedades(void *datos)
{
	struct copia *c = datos;
	obs_properties_t *props = obs_properties_create();
	struct listado l = {obs_properties_add_list(props, "original", "Fuente que se copia", OBS_COMBO_TYPE_LIST,
						    OBS_COMBO_FORMAT_STRING),
			    c ? c->fuente : NULL};
	obs_property_list_add_string(l.lista, "(ninguna)", "");
	obs_enum_sources(listar, &l);
	obs_enum_scenes(listar, &l);
	obs_properties_add_bool(props, "con_filtros", "Incluir los filtros de la original");
	return props;
}

struct obs_source_info info_copia = {
	.id = "neofx_copia",
	.icon_type = OBS_ICON_TYPE_CUSTOM,
	.get_dark_icon = neofx_icono,
	.get_light_icon = neofx_icono,
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB,
	.get_name = copia_nombre,
	.create = copia_crear,
	.destroy = copia_destruir,
	.update = copia_actualizar,
	.get_properties = copia_propiedades,
	.get_width = copia_ancho,
	.get_height = copia_alto,
	.video_tick = copia_tick,
	.video_render = copia_dibujar,
	.video_get_color_space = copia_color,
	.enum_active_sources = copia_enumerar,
};
