#include "panel.h"
#include <obs-module.h>
#include <math.h>

OBS_DECLARE_MODULE()

void aviso_iniciar(void);
void aviso_terminar(void);
void aviso_menu(void *nada);
__declspec(dllimport) void obs_frontend_add_tools_menu_item(const char *nombre, void (*f)(void *), void *param);

enum {
	CONTRASTE,
	SATURACION,
	DUOTONO,
	VINETA,
	GRANO,
	ABERRACION,
	GLITCH,
	VHS,
	CRT,
	PIXEL,
	LENTE,
	REMOLINO,
	N_VALORES
};
static const char *const UNIFORMS[N_VALORES] = {"contraste", "saturacion", "duotono", "vineta", "grano", "aberracion",
						"glitch",    "vhs",        "crt",     "pixel",  "lente",
						"remolino"};

/* Valores con la intensidad al 100 %. Sombras y luces se suman al color.
 * ABERRACION y PIXEL van en píxeles de una imagen de 1920x1080. */
static const struct estilo {
	const char *id, *texto;
	float valor[N_VALORES];
	float sombras[3], luces[3];
} ESTILOS[] = {
	{.id = "natural",
	 .texto = "Natural: más vida sin que se note",
	 .valor = {[CONTRASTE] = 0.3f, [SATURACION] = 0.15f},
	 .luces = {0.02f, 0.01f, 0}},
	{.id = "cine",
	 .texto = "Cine: sombras azuladas y piel cálida",
	 .valor = {[CONTRASTE] = 0.5f, [SATURACION] = -0.1f, [VINETA] = 0.45f, [GRANO] = 0.08f},
	 .sombras = {-0.02f, 0.02f, 0.05f},
	 .luces = {0.06f, 0.02f, -0.05f}},
	{.id = "calido",
	 .texto = "Cálido: ambiente acogedor",
	 .valor = {[CONTRASTE] = 0.2f, [SATURACION] = 0.1f, [VINETA] = 0.25f},
	 .sombras = {0.05f, 0.02f, 0},
	 .luces = {0.07f, 0.03f, -0.06f}},
	{.id = "frio",
	 .texto = "Frío: limpio y tecnológico",
	 .valor = {[CONTRASTE] = 0.35f, [SATURACION] = -0.1f, [VINETA] = 0.2f},
	 .sombras = {-0.01f, 0.02f, 0.07f},
	 .luces = {-0.06f, 0.01f, 0.06f}},
	{.id = "neon",
	 .texto = "Neón: violeta y cian para la noche",
	 .valor = {[CONTRASTE] = 0.5f, [SATURACION] = 0.35f, [VINETA] = 0.4f},
	 .sombras = {0.07f, -0.02f, 0.14f},
	 .luces = {-0.04f, 0.04f, 0.07f}},
	{.id = "duotono", .texto = "Duotono: la imagen en dos colores", .valor = {[CONTRASTE] = 0.4f, [DUOTONO] = 1.0f}},
	{.id = "vhs",
	 .texto = "VHS: cinta de los 90",
	 .valor = {[CONTRASTE] = 0.1f, [SATURACION] = -0.15f, [VINETA] = 0.25f, [VHS] = 1.6f},
	 .sombras = {0.05f, 0.02f, 0.06f},
	 .luces = {0.01f, 0, -0.03f}},
	{.id = "crt",
	 .texto = "Pantalla CRT: tubo antiguo",
	 .valor = {[CONTRASTE] = 0.2f, [SATURACION] = 0.2f, [VINETA] = 0.4f, [CRT] = 0.9f}},
	{.id = "glitch",
	 .texto = "Glitch: interferencias a ráfagas",
	 .valor = {[CONTRASTE] = 0.3f, [ABERRACION] = 1.5f, [GLITCH] = 0.8f}},
	{.id = "aberracion", .texto = "Aberración cromática: bordes rojos y azules", .valor = {[ABERRACION] = 10.0f}},
	{.id = "pixel", .texto = "Píxel: de fino a retro", .valor = {[PIXEL] = 24.0f}},
	{.id = "remolino", .texto = "Remolino: licuado en espiral", .valor = {[REMOLINO] = 7.0f}}, /* radianes en el centro */
	{.id = "ojo", .texto = "Ojo de pez: gran angular", .valor = {[LENTE] = 1.2f}},
};
#define N_ESTILOS (sizeof(ESTILOS) / sizeof(ESTILOS[0]))

struct estilos {
	obs_source_t *filtro;
	gs_effect_t *efecto;
	gs_eparam_t *p[N_VALORES], *p_tam, *p_tiempo, *p_sombras, *p_luces, *p_oscuro, *p_claro, *p_franjas, *p_salto;
	const struct estilo *estilo;
	struct vec4 oscuro, claro;
	float intensidad;
	float franjas, salto;
	float tiempo;
};

static const char *estilos_nombre(void *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	return "NeoFX: estilo de vídeo";
}

static void estilos_actualizar(void *datos, obs_data_t *ajustes)
{
	struct estilos *e = datos;
	const char *id = obs_data_get_string(ajustes, "estilo");
	const struct estilo *elegido = &ESTILOS[0];
	for (size_t i = 0; i < N_ESTILOS; i++)
		if (strcmp(id, ESTILOS[i].id) == 0)
			elegido = &ESTILOS[i];
	e->estilo = elegido;
	e->intensidad = (float)obs_data_get_int(ajustes, "intensidad") / 100.0f;
	/* Tamaño del glitch: de 96 franjas finas a 6 gruesas, con un salto proporcional. */
	const float distorsion = (float)obs_data_get_int(ajustes, "distorsion") / 50.0f;
	e->franjas = 24.0f * powf(4.0f, 1.0f - distorsion);
	e->salto = 0.14f * distorsion;
	vec4_from_rgba(&e->oscuro, (uint32_t)obs_data_get_int(ajustes, "color_oscuro"));
	vec4_from_rgba(&e->claro, (uint32_t)obs_data_get_int(ajustes, "color_claro"));
}

static void *estilos_crear(obs_data_t *ajustes, obs_source_t *filtro)
{
	char *ruta = obs_module_file("estilos.effect");
	char *error = NULL;
	gs_effect_t *efecto = NULL;

	if (ruta) {
		/* libobs cachea por ruta: todas las instancias comparten el mismo shader */
		obs_enter_graphics();
		efecto = gs_effect_create_from_file(ruta, &error);
		obs_leave_graphics();
	}
	if (!efecto)
		blog(LOG_ERROR, "[neofx-video] no se pudo cargar el shader: %s", error ? error : "no encontrado");
	bfree(error);
	bfree(ruta);
	if (!efecto)
		return NULL;

	struct estilos *e = bzalloc(sizeof(*e));
	e->filtro = filtro;
	e->efecto = efecto;
	for (size_t i = 0; i < N_VALORES; i++)
		e->p[i] = gs_effect_get_param_by_name(efecto, UNIFORMS[i]);
	e->p_tam = gs_effect_get_param_by_name(efecto, "tam");
	e->p_tiempo = gs_effect_get_param_by_name(efecto, "tiempo");
	e->p_sombras = gs_effect_get_param_by_name(efecto, "sombras");
	e->p_luces = gs_effect_get_param_by_name(efecto, "luces");
	e->p_oscuro = gs_effect_get_param_by_name(efecto, "color_oscuro");
	e->p_claro = gs_effect_get_param_by_name(efecto, "color_claro");
	e->p_franjas = gs_effect_get_param_by_name(efecto, "franjas");
	e->p_salto = gs_effect_get_param_by_name(efecto, "salto");
	estilos_actualizar(e, ajustes);
	return e;
}

static void estilos_destruir(void *datos)
{
	bfree(datos);
}

static bool al_cambiar_estilo(obs_properties_t *props, obs_property_t *p, obs_data_t *ajustes)
{
	UNUSED_PARAMETER(p);
	const char *id = obs_data_get_string(ajustes, "estilo");
	const bool duotono = strcmp(id, "duotono") == 0;
	obs_property_set_description(obs_properties_get(props, "intensidad"),
				     strcmp(id, "pixel") == 0 ? "Tamaño del píxel" : "Intensidad");
	obs_property_set_visible(obs_properties_get(props, "color_oscuro"), duotono);
	obs_property_set_visible(obs_properties_get(props, "color_claro"), duotono);
	obs_property_set_visible(obs_properties_get(props, "distorsion"), strcmp(id, "glitch") == 0);
	return true;
}

static obs_properties_t *estilos_propiedades(void *datos)
{
	UNUSED_PARAMETER(datos);
	obs_properties_t *props = obs_properties_create();
	obs_property_t *p =
		obs_properties_add_list(props, "estilo", "Estilo", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	for (size_t i = 0; i < N_ESTILOS; i++)
		obs_property_list_add_string(p, ESTILOS[i].texto, ESTILOS[i].id);
	obs_property_set_modified_callback(p, al_cambiar_estilo);

	p = obs_properties_add_int_slider(props, "intensidad", "Intensidad", 0, 100, 1);
	obs_property_int_set_suffix(p, " %");
	p = obs_properties_add_int_slider(props, "distorsion", "Tamaño de las distorsiones", 5, 100, 1);
	obs_property_int_set_suffix(p, " %");
	obs_properties_add_color(props, "color_oscuro", "Color de las sombras");
	obs_properties_add_color(props, "color_claro", "Color de las luces");
	return props;
}

static void estilos_defecto(obs_data_t *ajustes)
{
	obs_data_set_default_string(ajustes, "estilo", "cine");
	obs_data_set_default_int(ajustes, "intensidad", 70);
	obs_data_set_default_int(ajustes, "distorsion", 50);
	obs_data_set_default_int(ajustes, "color_oscuro", 0xFF5A1E28); /* ABGR */
	obs_data_set_default_int(ajustes, "color_claro", 0xFF8CD2FF);
}

static void estilos_tick(void *datos, float segundos)
{
	struct estilos *e = datos;
	e->tiempo = fmodf(e->tiempo + segundos, 64.0f); /* acotado: conserva la precisión del ruido */
}

static void poner_color(gs_eparam_t *p, const float color[3], float escala)
{
	struct vec3 v;
	vec3_set(&v, color[0] * escala, color[1] * escala, color[2] * escala);
	gs_effect_set_vec3(p, &v);
}

static void estilos_dibujar(void *datos, gs_effect_t *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	struct estilos *e = datos;
	const struct estilo *estilo = e->estilo;
	obs_source_t *destino = obs_filter_get_target(e->filtro);
	struct vec2 tam;
	vec2_set(&tam, (float)obs_source_get_base_width(destino), (float)obs_source_get_base_height(destino));

	if (e->intensidad <= 0.0f || tam.x < 1.0f || tam.y < 1.0f) {
		obs_source_skip_video_filter(e->filtro);
		return;
	}
	if (!obs_source_process_filter_begin(e->filtro, GS_RGBA, OBS_ALLOW_DIRECT_RENDERING))
		return;

	for (size_t i = 0; i < N_VALORES; i++)
		gs_effect_set_float(e->p[i], estilo->valor[i] * e->intensidad);
	/* Entero, para que todos los bloques midan lo mismo. */
	gs_effect_set_float(e->p[PIXEL], roundf(estilo->valor[PIXEL] * e->intensidad * tam.y / 1080.0f));
	poner_color(e->p_sombras, estilo->sombras, e->intensidad);
	poner_color(e->p_luces, estilo->luces, e->intensidad);
	poner_color(e->p_oscuro, e->oscuro.ptr, 1.0f);
	poner_color(e->p_claro, e->claro.ptr, 1.0f);
	gs_effect_set_vec2(e->p_tam, &tam);
	gs_effect_set_float(e->p_tiempo, e->tiempo);
	gs_effect_set_float(e->p_franjas, e->franjas);
	gs_effect_set_float(e->p_salto, e->salto);

	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	obs_source_process_filter_end(e->filtro, e->efecto, 0, 0);
	gs_blend_state_pop();
}

static struct obs_source_info info_estilos = {
	.id = "neofx_estilo",
	.type = OBS_SOURCE_TYPE_FILTER,
	.output_flags = OBS_SOURCE_VIDEO,
	.get_name = estilos_nombre,
	.create = estilos_crear,
	.destroy = estilos_destruir,
	.update = estilos_actualizar,
	.get_properties = estilos_propiedades,
	.get_defaults = estilos_defecto,
	.video_tick = estilos_tick,
	.video_render = estilos_dibujar,
};

#define CADENA2(x) #x
#define CADENA(x) CADENA2(x)

/* Exportada para poder abrirla desde las pruebas. */
EXPORT void neofx_panel(void *u)
{
	UNUSED_PARAMETER(u);
	static const struct panel p = {
		.nombre = L"NeoFX: Visual",
		.version = CADENA(NEOFX_VER),
		.acento = RGB(139, 61, 255),
		.descripcion = L"Efectos para tu cámara, modos de escena y transiciones con tu logo.",
		.ayuda = L"•  Estilos: clic derecho en tu cámara → Filtros → + → «NeoFX: estilo de vídeo».\n"
			 L"•  Charlar, Reaccionar y Mover: en los filtros de la escena, + → «NeoFX: modo de escena».\n"
			 L"•  Transición con tu logo: en Transiciones de escena, + → «NeoFX: stinger».",
	};
	panel_abrir(&p);
}

bool obs_module_load(void)
{
	obs_register_source(&info_estilos);
	obs_frontend_add_tools_menu_item("NeoFX: Visual", neofx_panel, NULL);
	aviso_iniciar();
	return true;
}

void obs_module_unload(void)
{
	aviso_terminar();
}
