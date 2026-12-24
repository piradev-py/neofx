/* NeoFX Cartel: pantalla de inicio, pausa o fin con logo, textos y cuenta atrás sobre un fondo animado.
 * El fondo es un NeoFX Fondo; el texto y el logo los dibujan las fuentes propias de OBS. */
#include <obs-module.h>
#include <graphics/vec4.h>
#include <math.h>
#include <stdio.h>

enum { INICIO, PAUSA, FIN, N_TIPOS };
enum { LOGO, TITULO, SUBTITULO, CUENTA, N_PIEZAS };

static const struct {
	const char *titulo, *subtitulo, *al_acabar;
} TIPOS[N_TIPOS] = {
	{"Empezamos pronto", "Ve preparando algo de beber", "¡Empezamos!"},
	{"Vuelvo enseguida", "No te vayas", "¡Ya vuelvo!"},
	{"Gracias por estar", "Nos vemos en el próximo directo", ""},
};

/* Las piezas llegan premultiplicadas en su textura; esto solo las atenúa al entrar. */
static const char *EFECTO =
	"uniform float4x4 ViewProj;\n"
	"uniform texture2d image;\n"
	"uniform float alfa;\n"
	"sampler_state s { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };\n"
	"struct V { float4 pos : POSITION; float2 uv : TEXCOORD0; };\n"
	"V vs(V v) { V o; o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj); o.uv = v.uv; return o; }\n"
	"float4 ps(V v) : TARGET { return image.Sample(s, v.uv) * alfa; }\n"
	"technique Draw { pass { vertex_shader = vs(v); pixel_shader = ps(v); } }\n";

struct cartel {
	obs_source_t *fuente, *fondo, *pieza[N_PIEZAS];
	gs_texrender_t *lienzo[N_PIEZAS];
	gs_effect_t *efecto;
	int tipo, minutos, escrito;
	bool hay[N_PIEZAS], con_fondo;
	struct vec4 acento;
	uint32_t color_texto, ancho, alto;
	float entrada, queda;
};

static const char *cartel_nombre(void *u)
{
	UNUSED_PARAMETER(u);
	return "NeoFX Cartel";
}

static void medir_lienzo(struct cartel *c)
{
	struct obs_video_info v;
	const bool hay = obs_get_video_info(&v);
	c->ancho = hay ? v.base_width : 1920;
	c->alto = hay ? v.base_height : 1080;
}

static void escribir(struct cartel *c, int pieza, const char *texto, int tamano)
{
	obs_data_t *letra = obs_data_create(), *t = obs_data_create();
	const bool gruesa = pieza != SUBTITULO;
	obs_data_set_string(letra, "face", "Segoe UI");
	obs_data_set_string(letra, "style", gruesa ? "Bold" : "Regular");
	obs_data_set_int(letra, "flags", gruesa ? OBS_FONT_BOLD : 0);
	obs_data_set_int(letra, "size", tamano);
	obs_data_set_string(t, "text", texto);
	obs_data_set_obj(t, "font", letra);
	obs_data_set_int(t, "color", c->color_texto);
	obs_source_update(c->pieza[pieza], t);
	obs_data_release(t);
	obs_data_release(letra);
}

/* Solo se vuelve a dibujar el texto cuando cambia el segundo. */
static void escribir_cuenta(struct cartel *c)
{
	const int s = (int)ceilf(c->queda);
	if (!c->hay[CUENTA] || s == c->escrito)
		return;
	c->escrito = s;
	char texto[16];
	if (s > 0)
		snprintf(texto, sizeof(texto), "%d:%02d", s / 60, s % 60);
	else
		snprintf(texto, sizeof(texto), "%s", TIPOS[c->tipo].al_acabar);
	escribir(c, CUENTA, texto, (int)c->alto * 16 / 100);
}

static void reiniciar(struct cartel *c)
{
	c->entrada = 0.0f;
	c->queda = c->minutos * 60.0f;
	c->escrito = -1;
	escribir_cuenta(c);
}

static void cartel_actualizar(void *datos, obs_data_t *a)
{
	struct cartel *c = datos;
	medir_lienzo(c);
	c->tipo = (int)obs_data_get_int(a, "tipo");
	if (c->tipo < 0 || c->tipo >= N_TIPOS)
		c->tipo = INICIO;
	c->minutos = (int)obs_data_get_int(a, "minutos");
	c->color_texto = (uint32_t)obs_data_get_int(a, "color_texto") & 0xFFFFFF;
	vec4_from_rgba(&c->acento, (uint32_t)obs_data_get_int(a, "color1") | 0xFF000000);

	const char *logo = obs_data_get_string(a, "logo");
	const char *titulo = obs_data_get_string(a, "titulo");
	const char *subtitulo = obs_data_get_string(a, "subtitulo");
	c->hay[LOGO] = *logo != '\0';
	c->hay[TITULO] = c->hay[SUBTITULO] = true;
	c->hay[CUENTA] = c->minutos > 0 && c->tipo != FIN;

	obs_data_t *m = obs_data_create();
	obs_data_set_string(m, "file", logo);
	obs_source_update(c->pieza[LOGO], m);
	obs_data_release(m);
	escribir(c, TITULO, *titulo ? titulo : TIPOS[c->tipo].titulo, (int)c->alto * 11 / 100);
	escribir(c, SUBTITULO, *subtitulo ? subtitulo : TIPOS[c->tipo].subtitulo, (int)c->alto * 45 / 1000);

	const char *estilo = obs_data_get_string(a, "estilo");
	c->con_fondo = strcmp(estilo, "ninguno") != 0;
	obs_data_t *f = obs_data_create();
	obs_data_set_string(f, "estilo", estilo);
	obs_data_set_int(f, "velocidad", 100);
	obs_data_set_int(f, "fuerza", 70);
	obs_data_set_int(f, "color_base", obs_data_get_int(a, "color_base"));
	obs_data_set_int(f, "color1", obs_data_get_int(a, "color1"));
	obs_data_set_int(f, "color2", obs_data_get_int(a, "color2"));
	obs_source_update(c->fondo, f);
	obs_data_release(f);
	reiniciar(c);
}

static void cartel_defecto(obs_data_t *a)
{
	obs_data_set_default_int(a, "tipo", INICIO);
	obs_data_set_default_int(a, "minutos", 5);
	obs_data_set_default_string(a, "estilo", "degradado");
	obs_data_set_default_int(a, "color_texto", 0xFFFFFFFF);
	obs_data_set_default_int(a, "color_base", 0xFF24100D); /* ABGR */
	obs_data_set_default_int(a, "color1", 0xFFFF5C9B);
	obs_data_set_default_int(a, "color2", 0xFFFFD24A);
}

static obs_properties_t *cartel_propiedades(void *datos)
{
	struct cartel *c = datos;
	obs_properties_t *p = obs_properties_create();
	obs_property_t *s = obs_properties_add_list(p, "tipo", "Cartel", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(s, "Inicio", INICIO);
	obs_property_list_add_int(s, "Pausa", PAUSA);
	obs_property_list_add_int(s, "Fin", FIN);
	obs_properties_add_text(p, "titulo", "Título (vacío: el del cartel)", OBS_TEXT_DEFAULT);
	obs_properties_add_text(p, "subtitulo", "Frase (vacía: la del cartel)", OBS_TEXT_DEFAULT);
	obs_properties_add_path(p, "logo", "Logo", OBS_PATH_FILE, "Imágenes (*.png *.jpg *.jpeg *.gif *.webp *.bmp)",
				NULL);
	s = obs_properties_add_int_slider(p, "minutos", "Cuenta atrás (0 = sin ella)", 0, 60, 1);
	obs_property_int_set_suffix(s, " min");

	/* Los mismos estilos que ofrece NeoFX Fondo. */
	s = obs_properties_add_list(p, "estilo", "Fondo", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(s, "Ninguno (transparente)", "ninguno");
	obs_properties_t *del_fondo = c ? obs_source_properties(c->fondo) : NULL;
	obs_property_t *lista = del_fondo ? obs_properties_get(del_fondo, "estilo") : NULL;
	for (size_t i = 0; lista && i < obs_property_list_item_count(lista); i++)
		obs_property_list_add_string(s, obs_property_list_item_name(lista, i),
					     obs_property_list_item_string(lista, i));
	obs_properties_destroy(del_fondo);

	obs_properties_add_color(p, "color_texto", "Color del texto");
	obs_properties_add_color(p, "color_base", "Color del fondo");
	obs_properties_add_color(p, "color1", "Color 1");
	obs_properties_add_color(p, "color2", "Color 2");
	return p;
}

static void *cartel_crear(obs_data_t *ajustes, obs_source_t *fuente)
{
	struct cartel *c = bzalloc(sizeof(*c));
	c->fuente = fuente;
	const char *texto = obs_get_latest_input_type_id("text_gdiplus");
	for (int i = 0; i < N_PIEZAS; i++) {
		c->pieza[i] = obs_source_create_private(i == LOGO ? "image_source" : texto ? texto : "text_gdiplus",
							"cartel pieza", NULL);
		obs_source_add_active_child(fuente, c->pieza[i]);
	}
	c->fondo = obs_source_create_private("neofx_fondo", "cartel fondo", NULL);
	obs_source_add_active_child(fuente, c->fondo);
	obs_enter_graphics();
	c->efecto = gs_effect_create(EFECTO, "neofx-cartel.effect", NULL);
	for (int i = 0; i < N_PIEZAS; i++)
		c->lienzo[i] = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	obs_leave_graphics();
	cartel_actualizar(c, ajustes);
	return c;
}

static void cartel_destruir(void *datos)
{
	struct cartel *c = datos;
	for (int i = 0; i < N_PIEZAS; i++) {
		obs_source_remove_active_child(c->fuente, c->pieza[i]);
		obs_source_release(c->pieza[i]);
	}
	obs_source_remove_active_child(c->fuente, c->fondo);
	obs_source_release(c->fondo);
	obs_enter_graphics();
	for (int i = 0; i < N_PIEZAS; i++)
		gs_texrender_destroy(c->lienzo[i]);
	gs_effect_destroy(c->efecto);
	obs_leave_graphics();
	bfree(c);
}

/* Cada vez que sale al aire empiezan de nuevo la entrada y la cuenta atrás. */
static void cartel_activar(void *datos)
{
	reiniciar(datos);
}

static void cartel_hijas(void *datos, obs_source_enum_proc_t cada, void *param)
{
	struct cartel *c = datos;
	cada(c->fuente, c->fondo, param);
	for (int i = 0; i < N_PIEZAS; i++)
		cada(c->fuente, c->pieza[i], param);
}

static void cartel_tick(void *datos, float segundos)
{
	struct cartel *c = datos;
	c->entrada = fminf(c->entrada + segundos, 10.0f);
	c->queda = fmaxf(c->queda - segundos, 0.0f);
	escribir_cuenta(c);
}

static uint32_t cartel_ancho(void *datos)
{
	return ((struct cartel *)datos)->ancho;
}

static uint32_t cartel_alto(void *datos)
{
	return ((struct cartel *)datos)->alto;
}

/* Alto en pantalla de una pieza y la escala con la que se dibuja. */
static float alto_pieza(struct cartel *c, int i, float *escala)
{
	const float w = (float)obs_source_get_width(c->pieza[i]), h = (float)obs_source_get_height(c->pieza[i]);
	*escala = 0.0f;
	if (!c->hay[i] || w < 1.0f || h < 1.0f)
		return 0.0f;
	*escala = fminf(1.0f, c->ancho * 0.9f / w);
	if (i == LOGO)
		*escala = fminf(c->alto * 0.24f / h, c->ancho * 0.5f / w);
	return h * *escala;
}

static void dibujar_pieza(struct cartel *c, int i, float y, float escala, float alfa)
{
	const uint32_t w = obs_source_get_width(c->pieza[i]), h = obs_source_get_height(c->pieza[i]);
	struct vec4 nada;
	vec4_zero(&nada);
	gs_texrender_reset(c->lienzo[i]);
	if (!gs_texrender_begin(c->lienzo[i], w, h))
		return;
	gs_clear(GS_CLEAR_COLOR, &nada, 0.0f, 0);
	gs_ortho(0.0f, (float)w, 0.0f, (float)h, -100.0f, 100.0f);
	gs_blend_state_push();
	gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	obs_source_video_render(c->pieza[i]);
	gs_blend_state_pop();
	gs_texrender_end(c->lienzo[i]);

	gs_texture_t *t = gs_texrender_get_texture(c->lienzo[i]);
	gs_effect_set_texture(gs_effect_get_param_by_name(c->efecto, "image"), t);
	gs_effect_set_float(gs_effect_get_param_by_name(c->efecto, "alfa"), alfa);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	gs_matrix_push();
	gs_matrix_translate3f((c->ancho - w * escala) * 0.5f, y, 0.0f);
	gs_matrix_scale3f(escala, escala, 1.0f);
	while (gs_effect_loop(c->efecto, "Draw"))
		gs_draw_sprite(t, 0, w, h);
	gs_matrix_pop();
	gs_blend_state_pop();
}

static void cartel_dibujar(void *datos, gs_effect_t *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	struct cartel *c = datos;
	if (!c->efecto)
		return;
	if (c->con_fondo)
		obs_source_video_render(c->fondo);

	const float H = (float)c->alto, hueco = H * 0.018f;
	float alto[N_PIEZAS], escala[N_PIEZAS], total = 0.0f;
	for (int i = 0; i < N_PIEZAS; i++) {
		alto[i] = alto_pieza(c, i, &escala[i]);
		if (alto[i] > 0.0f)
			total += alto[i] + (total > 0.0f ? hueco : 0.0f);
	}
	float y = (H - total) * 0.5f;
	int orden = 0;
	for (int i = 0; i < N_PIEZAS; i++) {
		if (alto[i] <= 0.0f)
			continue;
		/* Entran una detrás de otra, subiendo un poco. */
		float p = fminf(fmaxf((c->entrada - 0.15f * orden++) / 0.6f, 0.0f), 1.0f);
		p = 1.0f - powf(1.0f - p, 3.0f);
		if (p > 0.0f)
			dibujar_pieza(c, i, y + (1.0f - p) * H * 0.04f, escala[i], p);
		y += alto[i] + hueco;
	}
}

struct obs_source_info cartel_info = {
	.id = "neofx_cartel",
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW,
	.get_name = cartel_nombre,
	.create = cartel_crear,
	.destroy = cartel_destruir,
	.update = cartel_actualizar,
	.get_defaults = cartel_defecto,
	.get_properties = cartel_propiedades,
	.get_width = cartel_ancho,
	.get_height = cartel_alto,
	.video_tick = cartel_tick,
	.video_render = cartel_dibujar,
	.activate = cartel_activar,
	.enum_active_sources = cartel_hijas,
};
