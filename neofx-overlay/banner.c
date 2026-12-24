/* NeoFX Banner: banner de redes y patrocinadores que va rotando sus elementos.
 * El texto y las imágenes los dibujan las fuentes propias de OBS; aquí solo se componen y animan. */
#include "../neofx-video/icono.h"
#include <obs-module.h>
#include <graphics/vec2.h>
#include <graphics/vec4.h>
#include <math.h>
#include <stdio.h>

#define N 4
#define ENTRA_S 0.6f
#define SALE_S 0.35f

/* Caja redondeada con barra de color; el contenido ya viene premultiplicado y puede entrar desplazado. */
static const char *EFECTO =
	"uniform float4x4 ViewProj;\n"
	"uniform texture2d image;\n"
	"uniform float2 tam;\n"   /* caja visible, en píxeles */
	"uniform float2 lienzo;\n" /* tamaño del sprite, en píxeles */
	"uniform float2 mueve;\n"
	"uniform float alfa;\n"
	"uniform float4 fondo;\n"
	"uniform float4 acento;\n"
	"sampler_state s { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };\n"
	"struct V { float4 pos : POSITION; float2 uv : TEXCOORD0; };\n"
	"V vs(V v) { V o; o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj); o.uv = v.uv; return o; }\n"
	"float4 ps(V v) : TARGET {\n"
	"  float2 p = v.uv * lienzo;\n"
	"  float r = lienzo.y * 0.22;\n"
	"  float2 q = abs(p - tam * 0.5) - tam * 0.5 + r;\n"
	"  float cubre = saturate(0.5 - (length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r));\n"
	"  float4 c = float4(fondo.rgb * fondo.a, fondo.a);\n"
	"  if (p.x < lienzo.y * 0.09) c = float4(acento.rgb * acento.a, acento.a) + c * (1.0 - acento.a);\n"
	"  float2 uv = (p - mueve) / lienzo;\n"
	"  if (uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0) {\n"
	"    float4 t = image.Sample(s, uv) * alfa;\n"
	"    c = c * (1.0 - t.a) + t;\n"
	"  }\n"
	"  return c * cubre;\n"
	"}\n"
	"technique Draw { pass { vertex_shader = vs(v); pixel_shader = ps(v); } }\n";

struct banner {
	obs_source_t *fuente;
	obs_source_t *texto[N], *imagen[N];
	bool hay[N], hay_imagen[N], hay_texto[N];
	gs_texrender_t *contenido;
	gs_effect_t *efecto;
	struct vec4 fondo, acento;
	int actual, animacion;
	float t, segundos, ancho, velocidad;
	uint32_t alto;
};

static const char *banner_nombre(void *u)
{
	UNUSED_PARAMETER(u);
	return "NeoFX Banner";
}

/* ---- medidas ---- */

/* Ancho que ocupa la imagen. Sin texto es un banner y lo llena entero; con texto es un logo a su lado. */
static float ancho_imagen(struct banner *b, int i, float *escala)
{
	const uint32_t w = obs_source_get_width(b->imagen[i]), h = obs_source_get_height(b->imagen[i]);
	if (!b->hay_imagen[i] || !w || !h) {
		*escala = 0.0f;
		return 0.0f;
	}
	*escala = b->hay_texto[i] ? fminf(b->alto * 0.72f / h, b->alto * 3.0f / w)
				  : fminf((float)b->alto / h, b->alto * 8.0f / w);
	return w * *escala;
}

static float ancho_elemento(struct banner *b, int i)
{
	float escala;
	const float margen = b->alto * 0.32f, img = ancho_imagen(b, i, &escala);
	if (img > 0.0f && !b->hay_texto[i])
		return img;
	const float txt = b->hay_texto[i] ? (float)obs_source_get_width(b->texto[i]) : 0.0f;
	const float hueco = img > 0.0f && txt > 0.0f ? b->alto * 0.22f : 0.0f;
	return fminf(margen * 2.0f + b->alto * 0.09f + img + hueco + txt, b->alto * 8.0f);
}

static int siguiente(struct banner *b, int desde)
{
	for (int k = 1; k <= N; k++)
		if (b->hay[(desde + k) % N])
			return (desde + k) % N;
	return desde;
}

/* ---- ajustes ---- */

static void banner_actualizar(void *datos, obs_data_t *a)
{
	struct banner *b = datos;
	b->alto = (uint32_t)obs_data_get_int(a, "alto");
	b->segundos = (float)obs_data_get_int(a, "segundos");
	b->animacion = (int)obs_data_get_int(a, "animacion");
	b->velocidad = (float)obs_data_get_int(a, "velocidad") / 100.0f;
	vec4_from_rgba(&b->fondo, (uint32_t)obs_data_get_int(a, "color_fondo") | 0xFF000000);
	b->fondo.w = (float)obs_data_get_int(a, "opacidad") / 100.0f;
	vec4_from_rgba(&b->acento, (uint32_t)obs_data_get_int(a, "color_acento") | 0xFF000000);
	b->acento.w = (float)obs_data_get_int(a, "opacidad_barra") / 100.0f;

	obs_data_t *letra = obs_data_create();
	obs_data_set_string(letra, "face", "Segoe UI");
	obs_data_set_string(letra, "style", "Bold");
	obs_data_set_int(letra, "flags", OBS_FONT_BOLD);
	obs_data_set_int(letra, "size", b->alto * 42 / 100);
	for (int i = 0; i < N; i++) {
		char clave[16];
		snprintf(clave, sizeof(clave), "texto_%d", i + 1);
		const char *texto = obs_data_get_string(a, clave);
		snprintf(clave, sizeof(clave), "imagen_%d", i + 1);
		const char *imagen = obs_data_get_string(a, clave);
		b->hay_texto[i] = *texto != '\0';
		b->hay_imagen[i] = *imagen != '\0';
		b->hay[i] = b->hay_texto[i] || b->hay_imagen[i];

		obs_data_t *t = obs_data_create();
		obs_data_set_string(t, "text", texto);
		obs_data_set_obj(t, "font", letra);
		obs_data_set_int(t, "color", obs_data_get_int(a, "color_texto") & 0xFFFFFF);
		obs_source_update(b->texto[i], t);
		obs_data_release(t);
		obs_data_t *m = obs_data_create();
		obs_data_set_string(m, "file", imagen);
		obs_source_update(b->imagen[i], m);
		obs_data_release(m);
	}
	obs_data_release(letra);
	if (!b->hay[b->actual])
		b->actual = siguiente(b, b->actual);
	b->t = 0.0f;
}

static void banner_defecto(obs_data_t *a)
{
	obs_data_set_default_string(a, "texto_1", "@tuusuario");
	obs_data_set_default_string(a, "texto_2", "Sígueme en mis redes");
	obs_data_set_default_int(a, "segundos", 8);
	obs_data_set_default_int(a, "alto", 110);
	obs_data_set_default_int(a, "velocidad", 100);
	obs_data_set_default_int(a, "opacidad", 85);
	obs_data_set_default_int(a, "opacidad_barra", 100);
	obs_data_set_default_int(a, "color_fondo", 0xFF1C1412); /* ABGR */
	obs_data_set_default_int(a, "color_acento", 0xFFFF5C9B);
	obs_data_set_default_int(a, "color_texto", 0xFFFFFFFF);
}

static obs_properties_t *banner_propiedades(void *u)
{
	UNUSED_PARAMETER(u);
	obs_properties_t *p = obs_properties_create();
	for (int i = 1; i <= N; i++) {
		char clave[16], nombre[24];
		obs_properties_t *g = obs_properties_create();
		snprintf(clave, sizeof(clave), "imagen_%d", i);
		obs_properties_add_path(g, clave, "Imagen o logo", OBS_PATH_FILE,
					"Imágenes (*.png *.jpg *.jpeg *.gif *.webp *.bmp)", NULL);
		snprintf(clave, sizeof(clave), "texto_%d", i);
		obs_properties_add_text(g, clave, "Texto", OBS_TEXT_DEFAULT);
		snprintf(clave, sizeof(clave), "elemento_%d", i);
		snprintf(nombre, sizeof(nombre), "Elemento %d", i);
		obs_properties_add_group(p, clave, nombre, OBS_GROUP_NORMAL, g);
	}
	obs_property_t *s = obs_properties_add_int_slider(p, "segundos", "Tiempo de cada elemento", 3, 60, 1);
	obs_property_int_set_suffix(s, " s");
	s = obs_properties_add_list(p, "animacion", "Animación", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(s, "Deslizar desde abajo", 0);
	obs_property_list_add_int(s, "Deslizar desde la izquierda", 1);
	obs_property_list_add_int(s, "Fundido", 2);
	s = obs_properties_add_int_slider(p, "velocidad", "Velocidad de la animación", 25, 300, 5);
	obs_property_int_set_suffix(s, " %");
	s = obs_properties_add_int_slider(p, "alto", "Tamaño", 60, 400, 2);
	obs_property_int_set_suffix(s, " px");
	obs_properties_add_color(p, "color_texto", "Color del texto");
	obs_properties_add_color(p, "color_fondo", "Color del fondo");
	s = obs_properties_add_int_slider(p, "opacidad", "Opacidad del fondo", 0, 100, 1);
	obs_property_int_set_suffix(s, " %");
	obs_properties_add_color(p, "color_acento", "Color de la barra");
	s = obs_properties_add_int_slider(p, "opacidad_barra", "Opacidad de la barra", 0, 100, 1);
	obs_property_int_set_suffix(s, " %");
	return p;
}

/* ---- ciclo de vida ---- */

static void *banner_crear(obs_data_t *ajustes, obs_source_t *fuente)
{
	struct banner *b = bzalloc(sizeof(*b));
	b->fuente = fuente;
	const char *tipo = obs_get_latest_input_type_id("text_gdiplus");
	for (int i = 0; i < N; i++) {
		b->texto[i] = obs_source_create_private(tipo ? tipo : "text_gdiplus", "banner texto", NULL);
		b->imagen[i] = obs_source_create_private("image_source", "banner imagen", NULL);
		/* Para que las imágenes animadas avancen. */
		obs_source_add_active_child(fuente, b->texto[i]);
		obs_source_add_active_child(fuente, b->imagen[i]);
	}
	obs_enter_graphics();
	b->efecto = gs_effect_create(EFECTO, "neofx-banner.effect", NULL);
	b->contenido = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	obs_leave_graphics();
	banner_actualizar(b, ajustes);
	return b;
}

static void banner_destruir(void *datos)
{
	struct banner *b = datos;
	for (int i = 0; i < N; i++) {
		obs_source_remove_active_child(b->fuente, b->texto[i]);
		obs_source_remove_active_child(b->fuente, b->imagen[i]);
		obs_source_release(b->texto[i]);
		obs_source_release(b->imagen[i]);
	}
	obs_enter_graphics();
	gs_effect_destroy(b->efecto);
	gs_texrender_destroy(b->contenido);
	obs_leave_graphics();
	bfree(b);
}

static void banner_hijas(void *datos, obs_source_enum_proc_t cada, void *param)
{
	struct banner *b = datos;
	for (int i = 0; i < N; i++) {
		cada(b->fuente, b->texto[i], param);
		cada(b->fuente, b->imagen[i], param);
	}
}

static uint32_t banner_ancho(void *datos)
{
	return ((struct banner *)datos)->alto * 8;
}

static uint32_t banner_alto(void *datos)
{
	return ((struct banner *)datos)->alto;
}

static void banner_tick(void *datos, float s)
{
	struct banner *b = datos;
	b->t += s;
	if (b->t >= b->segundos && siguiente(b, b->actual) != b->actual) {
		b->actual = siguiente(b, b->actual);
		b->t = 0.0f;
	}
	/* La caja cambia de ancho con suavidad entre un elemento y otro. */
	const float meta = ancho_elemento(b, b->actual);
	b->ancho += (meta - b->ancho) * (1.0f - expf(-s * b->velocidad / 0.12f));
}

/* Imagen y texto del elemento actual, a un lienzo transparente. */
static bool componer(struct banner *b, uint32_t w, uint32_t h)
{
	struct vec4 nada;
	vec4_zero(&nada);
	gs_texrender_reset(b->contenido);
	if (!gs_texrender_begin(b->contenido, w, h))
		return false;
	gs_clear(GS_CLEAR_COLOR, &nada, 0.0f, 0);
	gs_ortho(0.0f, (float)w, 0.0f, (float)h, -100.0f, 100.0f);
	gs_blend_state_push();
	gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	float escala;
	const float img = ancho_imagen(b, b->actual, &escala);
	float x = b->hay_texto[b->actual] ? h * (0.32f + 0.09f) : 0.0f;
	if (img > 0.0f) {
		gs_matrix_push();
		gs_matrix_translate3f(x, (h - obs_source_get_height(b->imagen[b->actual]) * escala) * 0.5f, 0.0f);
		gs_matrix_scale3f(escala, escala, 1.0f);
		obs_source_video_render(b->imagen[b->actual]);
		gs_matrix_pop();
		x += img + h * 0.22f;
	}
	if (b->hay_texto[b->actual]) {
		gs_matrix_push();
		gs_matrix_translate3f(x, (h - (float)obs_source_get_height(b->texto[b->actual])) * 0.5f, 0.0f);
		obs_source_video_render(b->texto[b->actual]);
		gs_matrix_pop();
	}
	gs_blend_state_pop();
	gs_texrender_end(b->contenido);
	return true;
}

static void banner_dibujar(void *datos, gs_effect_t *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	struct banner *b = datos;
	const uint32_t w = b->alto * 8, h = b->alto;
	if (!b->efecto || !b->hay[b->actual] || !componer(b, w, h))
		return;

	/* p va de 0 a 1 al entrar y vuelve a 0 al salir. Con un solo elemento no sale. */
	float p = 1.0f;
	const float queda = b->segundos - b->t;
	const float entra = ENTRA_S / b->velocidad, sale = SALE_S / b->velocidad;
	if (b->t < entra)
		p = 1.0f - powf(1.0f - b->t / entra, 3.0f);
	else if (queda < sale && siguiente(b, b->actual) != b->actual)
		p = powf(fmaxf(queda, 0.0f) / sale, 2.0f);

	struct vec2 tam, lienzo, mueve;
	vec2_set(&tam, b->ancho, (float)h);
	vec2_set(&lienzo, (float)w, (float)h);
	vec2_set(&mueve, b->animacion == 1 ? -(1.0f - p) * h : 0.0f, b->animacion == 0 ? (1.0f - p) * h * 0.7f : 0.0f);
	gs_effect_set_texture(gs_effect_get_param_by_name(b->efecto, "image"), gs_texrender_get_texture(b->contenido));
	gs_effect_set_vec2(gs_effect_get_param_by_name(b->efecto, "tam"), &tam);
	gs_effect_set_vec2(gs_effect_get_param_by_name(b->efecto, "lienzo"), &lienzo);
	gs_effect_set_vec2(gs_effect_get_param_by_name(b->efecto, "mueve"), &mueve);
	gs_effect_set_float(gs_effect_get_param_by_name(b->efecto, "alfa"), p);
	gs_effect_set_vec4(gs_effect_get_param_by_name(b->efecto, "fondo"), &b->fondo);
	gs_effect_set_vec4(gs_effect_get_param_by_name(b->efecto, "acento"), &b->acento);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	while (gs_effect_loop(b->efecto, "Draw"))
		gs_draw_sprite(NULL, 0, w, h);
	gs_blend_state_pop();
}

struct obs_source_info banner_info = {
	.id = "neofx_banner",
	.icon_type = OBS_ICON_TYPE_CUSTOM,
	.get_dark_icon = neofx_icono,
	.get_light_icon = neofx_icono,
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW,
	.get_name = banner_nombre,
	.create = banner_crear,
	.destroy = banner_destruir,
	.update = banner_actualizar,
	.get_defaults = banner_defecto,
	.get_properties = banner_propiedades,
	.get_width = banner_ancho,
	.get_height = banner_alto,
	.video_tick = banner_tick,
	.video_render = banner_dibujar,
	.enum_active_sources = banner_hijas,
};
