/* NeoFX Carteles: «Herramientas → crear mis carteles» arma las escenas de inicio, pausa y fin con fuentes
 * normales de OBS, que se mueven y editan en la vista previa. Aquí solo está además la cuenta atrás. */
#include "../neofx-video/icono.h"
#include <obs-module.h>
#include <math.h>
#include <stdio.h>

__declspec(dllimport) void obs_frontend_set_current_scene(obs_source_t *escena);
__declspec(dllimport) bool obs_frontend_streaming_active(void);
__declspec(dllimport) bool obs_frontend_recording_active(void);
__declspec(dllimport) void obs_frontend_save(void);

/* ---------- Fuente «Cuenta atrás» ---------- */

struct cuenta {
	obs_source_t *fuente, *texto;
	obs_data_t *letra;
	char al_acabar[128];
	uint32_t color;
	int minutos, escrito;
	float queda;
};

/* Solo se vuelve a dibujar el texto cuando cambia el segundo. */
static void escribir(struct cuenta *c, bool siempre)
{
	const int s = (int)ceilf(c->queda);
	if (s == c->escrito && !siempre)
		return;
	c->escrito = s;
	char reloj[16];
	snprintf(reloj, sizeof(reloj), "%d:%02d", s / 60, s % 60);
	obs_data_t *t = obs_data_create();
	obs_data_set_string(t, "text", s > 0 ? reloj : c->al_acabar);
	obs_data_set_obj(t, "font", c->letra);
	obs_data_set_int(t, "color", c->color);
	obs_source_update(c->texto, t);
	obs_data_release(t);
}

static void cuenta_reiniciar(struct cuenta *c)
{
	c->queda = c->minutos * 60.0f;
	escribir(c, true);
}

static const char *cuenta_nombre(void *u)
{
	UNUSED_PARAMETER(u);
	return "NeoFX Cuenta atrás";
}

static void cuenta_actualizar(void *datos, obs_data_t *a)
{
	struct cuenta *c = datos;
	const int minutos = (int)obs_data_get_int(a, "minutos");
	obs_data_release(c->letra);
	c->letra = obs_data_get_obj(a, "fuente");
	c->color = (uint32_t)obs_data_get_int(a, "color") & 0xFFFFFF;
	snprintf(c->al_acabar, sizeof(c->al_acabar), "%s", obs_data_get_string(a, "al_acabar"));
	/* Cambiar la letra o el color no reinicia la cuenta; cambiar los minutos, sí. */
	if (minutos != c->minutos) {
		c->minutos = minutos;
		cuenta_reiniciar(c);
	} else {
		escribir(c, true);
	}
}

static void cuenta_defecto(obs_data_t *a)
{
	obs_data_set_default_int(a, "minutos", 5);
	obs_data_set_default_string(a, "al_acabar", "¡Empezamos!");
	obs_data_set_default_int(a, "color", 0xFFFFFFFF);
	obs_data_t *letra = obs_data_create();
	obs_data_set_string(letra, "face", "Segoe UI");
	obs_data_set_string(letra, "style", "Bold");
	obs_data_set_int(letra, "flags", OBS_FONT_BOLD);
	obs_data_set_int(letra, "size", 170);
	obs_data_set_default_obj(a, "fuente", letra);
	obs_data_release(letra);
}

static obs_properties_t *cuenta_propiedades(void *u)
{
	UNUSED_PARAMETER(u);
	obs_properties_t *p = obs_properties_create();
	obs_property_int_set_suffix(obs_properties_add_int(p, "minutos", "Minutos", 1, 180, 1), " min");
	obs_properties_add_text(p, "al_acabar", "Texto al llegar a cero", OBS_TEXT_DEFAULT);
	obs_properties_add_font(p, "fuente", "Fuente y tamaño");
	obs_properties_add_color(p, "color", "Color");
	return p;
}

static void *cuenta_crear(obs_data_t *ajustes, obs_source_t *fuente)
{
	struct cuenta *c = bzalloc(sizeof(*c));
	c->fuente = fuente;
	const char *tipo = obs_get_latest_input_type_id("text_gdiplus");
	c->texto = obs_source_create_private(tipo ? tipo : "text_gdiplus", "cuenta texto", NULL);
	obs_source_add_active_child(fuente, c->texto);
	cuenta_actualizar(c, ajustes);
	return c;
}

static void cuenta_destruir(void *datos)
{
	struct cuenta *c = datos;
	obs_source_remove_active_child(c->fuente, c->texto);
	obs_source_release(c->texto);
	obs_data_release(c->letra);
	bfree(c);
}

/* Cada vez que sale al aire vuelve a empezar. */
static void cuenta_activar(void *datos)
{
	cuenta_reiniciar(datos);
}

static void cuenta_tick(void *datos, float segundos)
{
	struct cuenta *c = datos;
	if (!obs_source_active(c->fuente))
		return;
	c->queda = fmaxf(c->queda - segundos, 0.0f);
	escribir(c, false);
}

static uint32_t cuenta_ancho(void *datos)
{
	return obs_source_get_width(((struct cuenta *)datos)->texto);
}

static uint32_t cuenta_alto(void *datos)
{
	return obs_source_get_height(((struct cuenta *)datos)->texto);
}

static void cuenta_dibujar(void *datos, gs_effect_t *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	obs_source_video_render(((struct cuenta *)datos)->texto);
}

static void cuenta_hijas(void *datos, obs_source_enum_proc_t cada, void *param)
{
	struct cuenta *c = datos;
	cada(c->fuente, c->texto, param);
}

struct obs_source_info cuenta_info = {
	.id = "neofx_cuenta",
	.icon_type = OBS_ICON_TYPE_CUSTOM,
	.get_dark_icon = neofx_icono,
	.get_light_icon = neofx_icono,
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW,
	.get_name = cuenta_nombre,
	.create = cuenta_crear,
	.destroy = cuenta_destruir,
	.update = cuenta_actualizar,
	.get_defaults = cuenta_defecto,
	.get_properties = cuenta_propiedades,
	.get_width = cuenta_ancho,
	.get_height = cuenta_alto,
	.video_tick = cuenta_tick,
	.video_render = cuenta_dibujar,
	.activate = cuenta_activar,
	.enum_active_sources = cuenta_hijas,
};

/* ---------- Crear las escenas ---------- */

static const struct {
	const char *nombre, *titulo, *frase, *al_acabar; /* al_acabar NULL: sin cuenta atrás */
} CARTELES[] = {
	{"Inicio", "Empezamos pronto", "Ve preparando algo de beber", "¡Empezamos!"},
	{"Pausa", "Vuelvo enseguida", "No te vayas", "¡Ya vuelvo!"},
	{"Fin", "Gracias por estar", "Nos vemos en el próximo directo", NULL},
};

/* Añade una fuente a la escena, centrada en esa altura. Se traga los ajustes. */
static obs_sceneitem_t *poner(obs_scene_t *escena, const char *tipo, const char *pieza, const char *cartel,
			      obs_data_t *ajustes, float x, float y)
{
	char nombre[96];
	snprintf(nombre, sizeof(nombre), "%s · %s", pieza, cartel);
	/* Si quedó de una vez anterior se reutiliza, con lo que se le hubiera cambiado. */
	obs_source_t *fuente = obs_get_source_by_name(nombre);
	if (!fuente)
		fuente = obs_source_create(tipo, nombre, ajustes, NULL);
	obs_data_release(ajustes);
	if (!fuente)
		return NULL;
	obs_sceneitem_t *item = obs_scene_add(escena, fuente);
	obs_source_release(fuente);
	if (item) {
		struct vec2 pos;
		vec2_set(&pos, x, y);
		obs_sceneitem_set_alignment(item, OBS_ALIGN_CENTER);
		obs_sceneitem_set_pos(item, &pos);
	}
	return item;
}

static obs_data_t *letra(int tamano, bool gruesa)
{
	obs_data_t *l = obs_data_create();
	obs_data_set_string(l, "face", "Segoe UI");
	obs_data_set_string(l, "style", gruesa ? "Bold" : "Regular");
	obs_data_set_int(l, "flags", gruesa ? OBS_FONT_BOLD : 0);
	obs_data_set_int(l, "size", tamano);
	return l;
}

static obs_data_t *texto(const char *que, int tamano, bool gruesa)
{
	obs_data_t *a = obs_data_create(), *l = letra(tamano, gruesa);
	obs_data_set_string(a, "text", que);
	obs_data_set_obj(a, "font", l);
	obs_data_set_int(a, "color", 0xFFFFFF);
	obs_data_release(l);
	return a;
}

/* Crea el cartel `cual`, o todos si es -1, y devuelve cuántas escenas nuevas. Las que ya existen no se tocan. */
EXPORT int neofx_crear_carteles(int cual)
{
	struct obs_video_info v;
	const bool hay = obs_get_video_info(&v);
	const float W = hay ? (float)v.base_width : 1920.0f, H = hay ? (float)v.base_height : 1080.0f;
	const char *tipo_texto = obs_get_latest_input_type_id("text_gdiplus");
	if (!tipo_texto)
		tipo_texto = "text_gdiplus";
	obs_source_t *primera = NULL;
	int creadas = 0;

	for (size_t i = 0; i < sizeof(CARTELES) / sizeof(CARTELES[0]); i++) {
		if (cual >= 0 && (size_t)cual != i)
			continue;
		const char *cartel = CARTELES[i].nombre;
		char nombre[64];
		snprintf(nombre, sizeof(nombre), "NeoFX - %s", cartel);
		obs_source_t *existe = obs_get_source_by_name(nombre);
		if (existe) {
			obs_source_release(existe);
			continue;
		}
		obs_scene_t *escena = obs_scene_create(nombre);
		if (!escena)
			continue;
		creadas++;
		/* La primera fuente queda al fondo. */
		poner(escena, "neofx_fondo", "Fondo", cartel, obs_data_create(), W * 0.5f, H * 0.5f);
		obs_sceneitem_t *logo =
			poner(escena, "image_source", "Logo", cartel, obs_data_create(), W * 0.5f, H * 0.23f);
		if (logo) {
			/* Sea cual sea su tamaño, la imagen cabe en este hueco. */
			struct vec2 hueco;
			vec2_set(&hueco, W * 0.4f, H * 0.24f);
			obs_sceneitem_set_bounds_type(logo, OBS_BOUNDS_SCALE_INNER);
			obs_sceneitem_set_bounds_alignment(logo, OBS_ALIGN_CENTER);
			obs_sceneitem_set_bounds(logo, &hueco);
		}
		poner(escena, tipo_texto, "Título", cartel, texto(CARTELES[i].titulo, (int)(H * 0.11f), true),
		      W * 0.5f, H * 0.46f);
		poner(escena, tipo_texto, "Frase", cartel, texto(CARTELES[i].frase, (int)(H * 0.045f), false),
		      W * 0.5f, H * 0.58f);
		if (CARTELES[i].al_acabar) {
			obs_data_t *a = obs_data_create(), *l = letra((int)(H * 0.16f), true);
			obs_data_set_string(a, "al_acabar", CARTELES[i].al_acabar);
			obs_data_set_obj(a, "fuente", l);
			obs_data_release(l);
			poner(escena, "neofx_cuenta", "Cuenta atrás", cartel, a, W * 0.5f, H * 0.73f);
		}
		if (!primera)
			primera = obs_source_get_ref(obs_scene_get_source(escena));
		obs_scene_release(escena);
	}
	/* En directo o grabando no se cambia de escena: saldría al aire sin querer. */
	if (primera && !obs_frontend_streaming_active() && !obs_frontend_recording_active())
		obs_frontend_set_current_scene(primera);
	obs_source_release(primera);
	if (creadas)
		obs_frontend_save();
	return creadas;
}
