/* Telón: fondo pixelado o de color para los modos de escena.
 * Dibuja el fondo en una textura pequeña, así cuesta muy poco y sirve para todas las vistas. */
#include "telon.h"
#include <math.h>

#define MAX_DEBAJO 128
#define SOMBRA 26.0f /* en una pantalla de 1080 */
#define SILUETA 192  /* lado de la textura de la sombra; la cámara ocupa el centro */
#define SILUETA_DENTRO 144

void telon_apuntar(obs_weak_source_t **destino, obs_source_t *s)
{
	obs_weak_source_release(*destino);
	*destino = s ? obs_source_get_weak_source(s) : NULL;
}

static const char *telon_nombre(void *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	return NOMBRE_TELON;
}

static void *telon_crear(obs_data_t *ajustes, obs_source_t *fuente)
{
	UNUSED_PARAMETER(ajustes);
	char *ruta = obs_module_file("telon.effect");
	char *error = NULL;
	gs_effect_t *efecto = NULL;

	if (ruta) {
		obs_enter_graphics();
		efecto = gs_effect_create_from_file(ruta, &error);
		obs_leave_graphics();
	}
	if (!efecto)
		blog(LOG_ERROR, "[neofx-escenas] no se pudo cargar el shader: %s", error ? error : "no encontrado");
	bfree(error);
	bfree(ruta);
	if (!efecto)
		return NULL;

	struct telon *t = bzalloc(sizeof(*t));
	t->fuente = fuente;
	t->efecto = efecto;
	return t;
}

static void telon_destruir(void *datos)
{
	struct telon *t = datos;
	telon_apuntar(&t->escena, NULL);
	telon_apuntar(&t->captura, NULL);
	telon_apuntar(&t->camara, NULL);
	obs_enter_graphics();
	gs_texrender_destroy(t->mini);
	gs_texrender_destroy(t->copia);
	gs_texrender_destroy(t->silueta);
	gs_texrender_destroy(t->sombra);
	obs_leave_graphics();
	bfree(t);
}

static void telon_tick(void *datos, float segundos)
{
	UNUSED_PARAMETER(segundos);
	struct telon *t = datos;
	t->listo = t->copia_lista = t->sombra_lista = false;
}

struct debajo {
	obs_source_t *telon;
	obs_sceneitem_t *items[MAX_DEBAJO];
	int capas[MAX_DEBAJO];
	size_t n;
	int capa;
};

static bool apuntar_debajo(obs_scene_t *escena, obs_sceneitem_t *item, void *p)
{
	UNUSED_PARAMETER(escena);
	struct debajo *d = p;
	if (obs_sceneitem_get_source(item) == d->telon || d->n == MAX_DEBAJO)
		return false;
	if (obs_sceneitem_visible(item)) {
		obs_sceneitem_addref(item);
		d->capas[d->n] = d->capa;
		d->items[d->n++] = item;
	}
	d->capa++;
	return true;
}

/* shortcut: no reproduce modos de fusión ni animaciones de mostrar u ocultar de cada fuente; pixelado apenas se nota. */
static void dibujar_fuente(obs_source_t *s, const struct obs_sceneitem_crop *r, const struct matrix4 *m, float cx, float cy,
			   uint32_t w, uint32_t h)
{
	const float iw = (float)((int)obs_source_get_width(s) - r->left - r->right);
	const float ih = (float)((int)obs_source_get_height(s) - r->top - r->bottom);
	if (iw < 1.0f || ih < 1.0f)
		return;

	/* El recorte se hace limitando la ventana de dibujo al rectángulo visible de la fuente. */
	const bool recortada = r->left || r->right || r->top || r->bottom;
	if (recortada) {
		const float dx1 = m->x.x * iw, dx2 = m->y.x * ih, dy1 = m->x.y * iw, dy2 = m->y.y * ih;
		const float x0 = m->t.x + fminf(dx1, 0) + fminf(dx2, 0), x1 = m->t.x + fmaxf(dx1, 0) + fmaxf(dx2, 0);
		const float y0 = m->t.y + fminf(dy1, 0) + fminf(dy2, 0), y1 = m->t.y + fmaxf(dy1, 0) + fmaxf(dy2, 0);
		const int px0 = (int)roundf(fmaxf(x0, 0) * w / cx), px1 = (int)roundf(fminf(x1, cx) * w / cx);
		const int py0 = (int)roundf(fmaxf(y0, 0) * h / cy), py1 = (int)roundf(fminf(y1, cy) * h / cy);
		if (px1 <= px0 || py1 <= py0)
			return;
		gs_viewport_push();
		gs_projection_push();
		gs_set_viewport(px0, py0, px1 - px0, py1 - py0);
		gs_ortho(px0 * cx / w, px1 * cx / w, py0 * cy / h, py1 * cy / h, -100.0f, 100.0f);
	}
	gs_matrix_push();
	gs_matrix_mul(m);
	gs_matrix_translate3f(-(float)r->left, -(float)r->top, 0.0f);
	obs_source_video_render(s);
	gs_matrix_pop();
	if (recortada) {
		gs_projection_pop();
		gs_viewport_pop();
	}
}

static void dibujar_debajo(struct telon *t, uint32_t w, uint32_t h)
{
	struct debajo d = {.telon = t->fuente};
	const float cx = (float)t->cx, cy = (float)t->cy;
	obs_source_t *escena = obs_weak_source_get_source(t->escena);
	obs_source_t *captura = t->posada ? obs_weak_source_get_source(t->captura) : NULL;
	/* Primero se apuntan y luego se dibujan: dibujar con la escena bloqueada frenaría el audio. */
	obs_scene_enum_items(obs_scene_from_source(escena), apuntar_debajo, &d);
	for (size_t i = 0; i <= d.n; i++) {
		if (captura && (i == d.n || d.capas[i] >= t->capa)) {
			dibujar_fuente(captura, &t->recorte, &t->matriz, cx, cy, w, h);
			obs_source_release(captura);
			captura = NULL;
		}
		if (i == d.n)
			break;
		struct obs_sceneitem_crop r;
		struct matrix4 m;
		obs_sceneitem_get_crop(d.items[i], &r);
		obs_sceneitem_get_draw_transform(d.items[i], &m);
		dibujar_fuente(obs_sceneitem_get_source(d.items[i]), &r, &m, cx, cy, w, h);
		obs_sceneitem_release(d.items[i]);
	}
	obs_source_release(escena);
}

static void preparar_mini(struct telon *t)
{
	const uint32_t h = t->lineas, w = (uint32_t)roundf((float)t->lineas * t->cx / t->cy);
	struct vec4 negro;
	vec4_set(&negro, 0.0f, 0.0f, 0.0f, 1.0f);
	if (!t->mini)
		t->mini = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_texrender_reset(t->mini);
	if (!gs_texrender_begin(t->mini, w, h))
		return;
	gs_clear(GS_CLEAR_COLOR, &negro, 0.0f, 0);
	gs_ortho(0.0f, (float)t->cx, 0.0f, (float)t->cy, -100.0f, 100.0f);
	gs_blend_state_push();
	gs_reset_blend_state();
	const bool lineal = gs_set_linear_srgb(true);
	dibujar_debajo(t, w, h);
	gs_set_linear_srgb(lineal);
	gs_blend_state_pop();
	gs_texrender_end(t->mini);
}

static void poner_color(gs_effect_t *e, const char *nombre, uint32_t color)
{
	struct vec4 v;
	vec4_from_rgba_srgb(&v, color);
	gs_effect_set_vec4(gs_effect_get_param_by_name(e, nombre), &v);
}

/* Dónde se ve ahora mismo una fuente de la escena. */
struct sitio {
	obs_source_t *fuente;
	obs_sceneitem_t *item;
	struct obs_sceneitem_crop recorte;
	struct vec2 centro, medida;
	float rot, ancho, alto; /* ancho y alto: lo que queda de la fuente tras el recorte */
	bool espejo_x, espejo_y;
};

static bool es_la_fuente(obs_scene_t *escena, obs_sceneitem_t *item, void *p)
{
	UNUSED_PARAMETER(escena);
	struct sitio *s = p;
	if (obs_sceneitem_get_source(item) != s->fuente)
		return true;
	obs_sceneitem_addref(item);
	s->item = item;
	return false;
}

/* Hay que llamar siempre a soltar_sitio(). */
static bool buscar_sitio(struct telon *t, obs_weak_source_t *fuente, struct sitio *s)
{
	memset(s, 0, sizeof(*s));
	s->fuente = obs_weak_source_get_source(fuente);
	if (!s->fuente)
		return false;
	obs_source_t *escena = obs_weak_source_get_source(t->escena);
	obs_scene_enum_items(obs_scene_from_source(escena), es_la_fuente, s);
	obs_source_release(escena);
	if (!s->item || !obs_sceneitem_visible(s->item))
		return false;

	struct obs_transform_info info;
	struct matrix4 m;
	obs_sceneitem_get_crop(s->item, &s->recorte);
	obs_sceneitem_get_info2(s->item, &info);
	obs_sceneitem_get_draw_transform(s->item, &m);
	s->ancho = (float)((int)obs_source_get_width(s->fuente) - s->recorte.left - s->recorte.right);
	s->alto = (float)((int)obs_source_get_height(s->fuente) - s->recorte.top - s->recorte.bottom);
	vec2_set(&s->centro, m.t.x + (m.x.x * s->ancho + m.y.x * s->alto) * 0.5f,
		 m.t.y + (m.x.y * s->ancho + m.y.y * s->alto) * 0.5f);
	vec2_set(&s->medida, hypotf(m.x.x, m.x.y) * s->ancho, hypotf(m.y.x, m.y.y) * s->alto);
	s->rot = RAD(info.rot);
	s->espejo_x = info.scale.x < 0.0f;
	s->espejo_y = info.scale.y < 0.0f;
	return s->ancho >= 1.0f && s->alto >= 1.0f;
}

static void soltar_sitio(struct sitio *s)
{
	obs_sceneitem_release(s->item);
	obs_source_release(s->fuente);
}

/* Dibuja una técnica en un rectángulo de la escena. */
static void dibujar_rectangulo(struct telon *t, const char *tecnica, struct vec2 centro, float w, float h, float rot)
{
	gs_matrix_push();
	gs_matrix_translate3f(centro.x, centro.y, 0.0f);
	gs_matrix_rotaa4f(0.0f, 0.0f, 1.0f, rot);
	gs_matrix_scale3f(w, h, 1.0f);
	gs_matrix_translate3f(-0.5f, -0.5f, 0.0f);
	while (gs_effect_loop(t->efecto, tecnica))
		gs_draw_sprite(NULL, 0, 1, 1);
	gs_matrix_pop();
}

static void dibujar_marco(struct telon *t, struct vec2 centro, struct vec2 medida, float rot, float opacidad)
{
	const float escala = t->cy / 1080.0f, extra = (t->grosor + SOMBRA) * escala * 2.0f;
	struct vec2 tam;
	vec2_set(&tam, medida.x + extra, medida.y + extra);
	/* OBS olvida los parámetros al terminar cada técnica. */
	gs_effect_set_vec2(gs_effect_get_param_by_name(t->efecto, "puntos"), &tam);
	gs_effect_set_float(gs_effect_get_param_by_name(t->efecto, "grosor"), t->grosor * escala);
	gs_effect_set_float(gs_effect_get_param_by_name(t->efecto, "sombra"), SOMBRA * escala);
	gs_effect_set_float(gs_effect_get_param_by_name(t->efecto, "opacidad"), opacidad);
	gs_effect_set_float(gs_effect_get_param_by_name(t->efecto, "trazo"), t->trazo * t->trazo * (3.0f - 2.0f * t->trazo));
	poner_color(t->efecto, "color1", t->color_marco);
	dibujar_rectangulo(t, "Marco", centro, tam.x, tam.y, rot);
}

/* El marco va justo detrás de la captura y la sigue al moverla o cambiarla de tamaño. */
static void enmarcar_captura(struct telon *t)
{
	struct sitio s;
	if (buscar_sitio(t, t->captura, &s))
		dibujar_marco(t, s.centro, s.medida, s.rot, t->opacidad);
	soltar_sitio(&s);
}

static void dibujar_en_bruto(obs_source_t *s, const struct obs_sceneitem_crop *r, float w, float h)
{
	gs_ortho((float)r->left, r->left + w, (float)r->top, r->top + h, -100.0f, 100.0f);
	gs_blend_state_push();
	gs_reset_blend_state();
	const bool lineal = gs_set_linear_srgb(true);
	obs_source_video_render(s);
	gs_set_linear_srgb(lineal);
	gs_blend_state_pop();
}

static bool empezar_textura(gs_texrender_t **tr, uint32_t w, uint32_t h)
{
	struct vec4 vacio;
	vec4_zero(&vacio);
	if (!*tr)
		*tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_texrender_reset(*tr);
	if (!gs_texrender_begin(*tr, w, h))
		return false;
	gs_clear(GS_CLEAR_COLOR, &vacio, 0.0f, 0);
	return true;
}

/* La silueta de la cámara en pequeño, y desenfocada en otra textura igual de pequeña. Así la sombra sigue
 * los bordes de verdad aunque la cámara sea una escena con un marco recortado, y cuesta muy poco. */
static void preparar_sombra(struct telon *t, const struct sitio *s)
{
	const int borde = (SILUETA - SILUETA_DENTRO) / 2;
	const float total = (float)SILUETA / SILUETA_DENTRO, radio = SOMBRA * t->cy / 1080.0f;
	struct vec2 r;
	if (empezar_textura(&t->silueta, SILUETA, SILUETA)) {
		gs_set_viewport(borde, borde, SILUETA_DENTRO, SILUETA_DENTRO);
		dibujar_en_bruto(s->fuente, &s->recorte, s->ancho, s->alto);
		gs_texrender_end(t->silueta);
	}
	gs_texture_t *tex = gs_texrender_get_texture(t->silueta);
	if (!tex || !empezar_textura(&t->sombra, SILUETA, SILUETA))
		return;
	gs_ortho(0.0f, 1.0f, 0.0f, 1.0f, -100.0f, 100.0f);
	vec2_set(&r, radio / (s->medida.x * total), radio / (s->medida.y * total));
	gs_blend_state_push();
	gs_enable_blending(false);
	gs_effect_set_texture(gs_effect_get_param_by_name(t->efecto, "image"), tex);
	gs_effect_set_vec2(gs_effect_get_param_by_name(t->efecto, "puntos"), &r);
	while (gs_effect_loop(t->efecto, "Desenfocar"))
		gs_draw_sprite(NULL, 0, 1, 1);
	gs_blend_state_pop();
	gs_texrender_end(t->sombra);
}

static void dibujar_sombra_camara(struct telon *t)
{
	const float total = (float)SILUETA / SILUETA_DENTRO;
	struct sitio s;
	if (buscar_sitio(t, t->camara, &s)) {
		if (!t->sombra_lista) {
			const bool previo = gs_framebuffer_srgb_enabled();
			gs_enable_framebuffer_srgb(false);
			t->sombra_lista = true;
			preparar_sombra(t, &s);
			gs_enable_framebuffer_srgb(previo);
		}
		gs_texture_t *tex = gs_texrender_get_texture(t->sombra);
		if (tex) {
			gs_effect_set_texture(gs_effect_get_param_by_name(t->efecto, "image"), tex);
			gs_effect_set_float(gs_effect_get_param_by_name(t->efecto, "opacidad"), t->opacidad);
			dibujar_rectangulo(t, "Sombra", s.centro, s.medida.x * (s.espejo_x ? -total : total),
					   s.medida.y * (s.espejo_y ? -total : total), s.rot);
		}
	}
	soltar_sitio(&s);
}

/* Necesita su propia textura para poder fundirla; se libera al terminar el viaje. */
static void preparar_copia(struct telon *t)
{
	obs_source_t *s = obs_weak_source_get_source(t->captura);
	const struct obs_sceneitem_crop *r = &t->recorte;
	const float w = (float)((int)obs_source_get_width(s) - r->left - r->right);
	const float h = (float)((int)obs_source_get_height(s) - r->top - r->bottom);
	if (s && w >= 1.0f && h >= 1.0f &&
	    empezar_textura(&t->copia, (uint32_t)fminf(w, (float)t->cx), (uint32_t)fminf(h, (float)t->cy))) {
		dibujar_en_bruto(s, r, w, h);
		gs_texrender_end(t->copia);
	}
	obs_source_release(s);
}

static void dibujar_copia(struct telon *t)
{
	if (t->opacidad_copia <= 0.0f)
		return;
	if (!t->copia_lista) {
		t->copia_lista = true;
		preparar_copia(t);
	}
	gs_texture_t *tex = gs_texrender_get_texture(t->copia);
	if (!tex)
		return;
	if (t->trazo > 0.0f)
		dibujar_marco(t, t->centro, t->medida, t->rot, t->opacidad_copia);
	gs_effect_set_texture_srgb(gs_effect_get_param_by_name(t->efecto, "image"), tex);
	gs_effect_set_float(gs_effect_get_param_by_name(t->efecto, "opacidad"), t->opacidad_copia);
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	dibujar_rectangulo(t, "Copia", t->centro, t->espejo_x ? -t->medida.x : t->medida.x,
			   t->espejo_y ? -t->medida.y : t->medida.y, t->rot);
}

static void telon_dibujar(void *datos, gs_effect_t *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	struct telon *t = datos;
	if (!t->vuelo && t->copia) {
		gs_texrender_destroy(t->copia);
		t->copia = NULL;
	}
	if (t->opacidad <= 0.0f || !t->cx || !t->cy)
		return;

	const bool colores = t->tipo == TELON_COLORES;
	if (!colores && !t->listo) {
		t->listo = true;
		preparar_mini(t);
	}
	gs_texture_t *tex = colores ? NULL : gs_texrender_get_texture(t->mini);
	if (!colores && !tex)
		return;

	const bool previo = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_effect_set_float(gs_effect_get_param_by_name(t->efecto, "opacidad"), t->opacidad);
	if (colores) {
		poner_color(t->efecto, "color1", t->color1);
		poner_color(t->efecto, "color2", t->color2);
	} else {
		struct vec2 puntos;
		vec2_set(&puntos, (float)gs_texture_get_width(tex), (float)gs_texture_get_height(tex));
		gs_effect_set_texture_srgb(gs_effect_get_param_by_name(t->efecto, "image"), tex);
		gs_effect_set_vec2(gs_effect_get_param_by_name(t->efecto, "puntos"), &puntos);
	}
	gs_blend_state_push();
	gs_reset_blend_state();
	while (gs_effect_loop(t->efecto, colores ? "Colores" : "Pixelado"))
		gs_draw_sprite(NULL, 0, t->cx, t->cy);
	dibujar_sombra_camara(t);
	if (t->vuelo)
		dibujar_copia(t);
	else if (t->trazo > 0.0f)
		enmarcar_captura(t);
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(previo);
}

static uint32_t telon_ancho(void *datos)
{
	return ((struct telon *)datos)->cx;
}

static uint32_t telon_alto(void *datos)
{
	return ((struct telon *)datos)->cy;
}

struct obs_source_info info_telon = {
	.id = ID_TELON,
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB | OBS_SOURCE_CAP_DISABLED,
	.get_name = telon_nombre,
	.create = telon_crear,
	.destroy = telon_destruir,
	.get_width = telon_ancho,
	.get_height = telon_alto,
	.video_tick = telon_tick,
	.video_render = telon_dibujar,
};
