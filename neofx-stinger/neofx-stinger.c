/* Stinger maker: una transición con la marca del streamer, sin archivo de vídeo.
 * A: escena 1 -> B: pantalla tapada con logo y texto -> C: escena 2. El corte ocurre a mitad de B, así que
 * nunca hay que dibujar las dos escenas a la vez. */
#include <obs-module.h>
#include <graphics/image-file.h>
#include <math.h>

OBS_DECLARE_MODULE()

#define TAPADA 0.4f    /* fracción del tiempo en la que la pantalla ya está cubierta... */
#define DESTAPA 0.6f   /* ...y en la que empieza a descubrirse */
#define SALE_LOGO 0.3f /* el logo empieza a crecer un poco antes, sobre lo ya cubierto */

#define LINEAS_MAPA 180

/* La técnica es el nombre en el shader y el valor guardado en los ajustes. Las formas caras de calcular tienen
 * además un `mapa`: se calcula en pequeño y a tamaño completo solo se recorta el borde. */
static const struct animacion {
	const char *tecnica, *texto, *mapa;
} ANIMACIONES[] = {
	{"Diagonal", "Barrido diagonal", NULL},
	{"Lateral", "Barrido lateral", NULL},
	{"Vertical", "Barrido vertical", NULL},
	{"Cortina", "Cortina", NULL},
	{"Puertas", "Puertas", NULL},
	{"Circulo", "Círculo", NULL},
	{"Ola", "Ola", NULL},
	{"Fluido", "Fluido", "MapaFluido"},
	{"Pintura", "Manchas de pintura", "MapaPintura"},
	{"Glitch", "Glitch", NULL},
};
#define N_ANIMACIONES (sizeof(ANIMACIONES) / sizeof(ANIMACIONES[0]))

struct stinger {
	obs_source_t *fuente;
	gs_effect_t *efecto;
	const struct animacion *animacion;
	gs_texrender_t *mapa;
	uint32_t fondo, banda, filo;
	float segundos;

	/* Logo y texto, compuestos una sola vez al cambiar los ajustes. */
	char *logo, *texto;
	gs_texrender_t *cartel;
	float cartel_w, cartel_h;  /* en una pantalla de 1080 de alto */
	obs_source_t *texto_listo; /* OBS dibuja el texto un fotograma después de crearlo */
};

static const char *stinger_nombre(void *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	return "NeoFX: stinger";
}

/* ---------- Logo y texto ---------- */

/* Dibuja la imagen ya encogida con media de área: un logo grande no pierde detalle ni hace dientes. */
static void dibujar_logo(gs_texture_t *tex, float x, float y, float w, float h)
{
	const float cx = (float)gs_texture_get_width(tex), cy = (float)gs_texture_get_height(tex);
	gs_effect_t *e = obs_get_base_effect(w < cx ? OBS_EFFECT_AREA : OBS_EFFECT_DEFAULT);
	gs_eparam_t *base = gs_effect_get_param_by_name(e, "base_dimension");
	gs_eparam_t *base_i = gs_effect_get_param_by_name(e, "base_dimension_i");
	struct vec2 v;
	if (base) {
		vec2_set(&v, cx, cy);
		gs_effect_set_vec2(base, &v);
	}
	if (base_i) {
		vec2_set(&v, 1.0f / cx, 1.0f / cy);
		gs_effect_set_vec2(base_i, &v);
	}
	gs_effect_set_texture_srgb(gs_effect_get_param_by_name(e, "image"), tex);
	gs_matrix_push();
	gs_matrix_translate3f(x, y, 0.0f);
	gs_matrix_scale3f(w / cx, h / cy, 1.0f);
	while (gs_effect_loop(e, "Draw"))
		gs_draw_sprite(tex, 0, 0, 0);
	gs_matrix_pop();
}

/* Blanco o negro, lo que mejor se lea sobre el fondo. */
static uint32_t color_legible(uint32_t fondo)
{
	struct vec4 c;
	vec4_from_rgba(&c, fondo);
	return c.x * 0.299f + c.y * 0.587f + c.z * 0.114f > 0.6f ? 0xFF101010 : 0xFFFFFFFF;
}

static obs_source_t *crear_texto(const struct stinger *s)
{
	if (!*s->texto)
		return NULL;
	obs_data_t *a = obs_data_create(), *letra = obs_data_create();
	obs_data_set_string(letra, "face", "Segoe UI");
	obs_data_set_int(letra, "size", 160);
	obs_data_set_int(letra, "flags", OBS_FONT_BOLD);
	obs_data_set_obj(a, "font", letra);
	obs_data_set_string(a, "text", s->texto);
	obs_data_set_int(a, "color", color_legible(s->fondo));
	const char *id = obs_get_latest_input_type_id("text_gdiplus");
	obs_source_t *texto = id ? obs_source_create_private(id, "NeoFX: texto", a) : NULL;
	obs_data_release(letra);
	obs_data_release(a);
	return texto;
}

static void encajar(float *w, float *h, float max_w, float max_h)
{
	const float e = *w > 0.0f && *h > 0.0f ? fminf(max_w / *w, max_h / *h) : 0.0f;
	*w *= e;
	*h *= e;
}

static void componer_cartel(struct stinger *s)
{
	gs_image_file_ex_t imagen = {0};
	if (*s->logo) {
		gs_image_file_ex_init(&imagen, s->logo, GS_IMAGE_ALPHA_PREMULTIPLY_SRGB);
		if (!imagen.loaded)
			blog(LOG_WARNING, "[neofx-stinger] no se pudo abrir el logo");
	}
	obs_source_t *texto = s->texto_listo;

	obs_enter_graphics();
	gs_image_file_ex_init_texture(&imagen);
	gs_texrender_destroy(s->cartel);
	s->cartel = NULL;

	const bool hay_logo = imagen.texture != NULL;
	float lw = hay_logo ? (float)imagen.cx : 0.0f, lh = hay_logo ? (float)imagen.cy : 0.0f;
	const float tw0 = (float)obs_source_get_width(texto), th0 = (float)obs_source_get_height(texto);
	float tw = tw0, th = th0;
	const bool hay_texto = tw0 > 0.0f && th0 > 0.0f;
	encajar(&lw, &lh, 960.0f, hay_texto ? 470.0f : 620.0f);
	encajar(&tw, &th, 1300.0f, hay_logo ? 120.0f : 200.0f);
	const float hueco = hay_logo && hay_texto ? 20.0f : 0.0f;
	s->cartel_w = fmaxf(lw, tw);
	s->cartel_h = lh + hueco + th;

	const uint32_t w = (uint32_t)ceilf(s->cartel_w), h = (uint32_t)ceilf(s->cartel_h);
	if (w && h)
		s->cartel = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	if (s->cartel && gs_texrender_begin(s->cartel, w, h)) {
		struct vec4 vacio;
		vec4_zero(&vacio);
		gs_clear(GS_CLEAR_COLOR, &vacio, 0.0f, 0);
		gs_ortho(0.0f, (float)w, 0.0f, (float)h, -100.0f, 100.0f);
		const bool previo = gs_framebuffer_srgb_enabled();
		const bool lineal = gs_set_linear_srgb(true);
		gs_enable_framebuffer_srgb(true);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		if (hay_logo)
			dibujar_logo(imagen.texture, (s->cartel_w - lw) * 0.5f, 0.0f, lw, lh);
		if (hay_texto) {
			gs_matrix_push();
			gs_matrix_translate3f((s->cartel_w - tw) * 0.5f, lh + hueco, 0.0f);
			gs_matrix_scale3f(tw / tw0, th / th0, 1.0f);
			obs_source_video_render(texto);
			gs_matrix_pop();
		}
		gs_blend_state_pop();
		gs_enable_framebuffer_srgb(previo);
		gs_set_linear_srgb(lineal);
		gs_texrender_end(s->cartel);
	}
	gs_image_file_ex_free(&imagen);
	obs_leave_graphics();
	if (hay_texto) { /* ya está en el cartel: no hace falta mantenerlo en memoria */
		obs_source_release(s->texto_listo);
		s->texto_listo = NULL;
	}
}

static void stinger_tick(void *datos, float segundos)
{
	UNUSED_PARAMETER(segundos);
	struct stinger *s = datos;
	if (s->texto_listo && obs_source_get_width(s->texto_listo))
		componer_cartel(s);
}

/* ---------- Transición ---------- */

static bool cambiar_texto(char **guardado, const char *nuevo)
{
	if (*guardado && strcmp(*guardado, nuevo) == 0)
		return false;
	bfree(*guardado);
	*guardado = bstrdup(nuevo);
	return true;
}

static void stinger_actualizar(void *datos, obs_data_t *ajustes)
{
	struct stinger *s = datos;
	const char *tecnica = obs_data_get_string(ajustes, "animacion");
	const uint32_t fondo = (uint32_t)obs_data_get_int(ajustes, "fondo");
	const uint32_t duracion = (uint32_t)obs_data_get_int(ajustes, "duracion");

	const struct animacion *elegida = &ANIMACIONES[0];
	for (size_t i = 0; i < N_ANIMACIONES; i++)
		if (strcmp(tecnica, ANIMACIONES[i].tecnica) == 0)
			elegida = &ANIMACIONES[i];
	s->animacion = elegida;
	obs_transition_enable_fixed(s->fuente, true, duracion);
	s->segundos = duracion / 1000.0f;
	s->banda = (uint32_t)obs_data_get_int(ajustes, "banda");
	s->filo = (uint32_t)obs_data_get_int(ajustes, "filo");

	/* El fondo decide si el texto va en blanco o en negro. */
	bool rehacer = color_legible(fondo) != color_legible(s->fondo);
	s->fondo = fondo;
	rehacer |= cambiar_texto(&s->logo, obs_data_get_string(ajustes, "logo"));
	rehacer |= cambiar_texto(&s->texto, obs_data_get_string(ajustes, "texto"));
	if (rehacer) {
		obs_source_release(s->texto_listo);
		s->texto_listo = crear_texto(s);
		componer_cartel(s); /* con el logo; el texto se añade en cuanto OBS lo tenga */
	}
}

static void *stinger_crear(obs_data_t *ajustes, obs_source_t *fuente)
{
	char *ruta = obs_module_file("stinger.effect");
	char *error = NULL;
	gs_effect_t *efecto = NULL;

	if (ruta) {
		obs_enter_graphics();
		efecto = gs_effect_create_from_file(ruta, &error);
		obs_leave_graphics();
	}
	if (!efecto)
		blog(LOG_ERROR, "[neofx-stinger] no se pudo cargar el shader: %s", error ? error : "no encontrado");
	bfree(error);
	bfree(ruta);
	if (!efecto)
		return NULL;

	struct stinger *s = bzalloc(sizeof(*s));
	s->fuente = fuente;
	s->efecto = efecto;
	stinger_actualizar(s, ajustes);
	return s;
}

static void stinger_destruir(void *datos)
{
	struct stinger *s = datos;
	obs_source_release(s->texto_listo);
	obs_enter_graphics();
	gs_texrender_destroy(s->cartel);
	gs_texrender_destroy(s->mapa);
	obs_leave_graphics();
	bfree(s->logo);
	bfree(s->texto);
	bfree(s);
}

static obs_properties_t *stinger_propiedades(void *datos)
{
	UNUSED_PARAMETER(datos);
	obs_properties_t *props = obs_properties_create();
	obs_property_t *p = obs_properties_add_list(props, "animacion", "Animación", OBS_COMBO_TYPE_LIST,
						    OBS_COMBO_FORMAT_STRING);
	for (size_t i = 0; i < N_ANIMACIONES; i++)
		obs_property_list_add_string(p, ANIMACIONES[i].texto, ANIMACIONES[i].tecnica);
	obs_properties_add_path(props, "logo", "Logo (mejor un PNG transparente)", OBS_PATH_FILE,
				"Imágenes (*.png *.jpg *.jpeg *.bmp *.webp)", NULL);
	obs_properties_add_text(props, "texto", "Texto (opcional)", OBS_TEXT_DEFAULT);
	obs_properties_add_color(props, "fondo", "Color de fondo");
	obs_properties_add_color(props, "banda", "Color de la banda");
	obs_properties_add_color(props, "filo", "Color del filo");
	p = obs_properties_add_int_slider(props, "duracion", "Duración", 800, 3000, 100);
	obs_property_int_set_suffix(p, " ms");
	return props;
}

static void stinger_defecto(obs_data_t *ajustes)
{
	obs_data_set_default_string(ajustes, "animacion", ANIMACIONES[0].tecnica);
	obs_data_set_default_int(ajustes, "fondo", 0xFF1E1214); /* ABGR */
	obs_data_set_default_int(ajustes, "banda", 0xFFFF5C7C);
	obs_data_set_default_int(ajustes, "filo", 0xFFE6D23C);
	obs_data_set_default_int(ajustes, "duracion", 1500);
}

static void poner_color(gs_effect_t *e, const char *nombre, uint32_t color)
{
	struct vec4 v;
	vec4_from_rgba_srgb(&v, color);
	gs_effect_set_vec4(gs_effect_get_param_by_name(e, nombre), &v);
}

/* Media precisión: basta con un canal de 16 bits para situar el borde al píxel. */
static gs_texture_t *calcular_mapa(struct stinger *s, const struct vec2 *tam, float entrada, float salida)
{
	if (!s->mapa)
		s->mapa = gs_texrender_create(GS_R16F, GS_ZS_NONE);
	gs_texrender_reset(s->mapa);
	if (!gs_texrender_begin(s->mapa, (uint32_t)roundf(LINEAS_MAPA * tam->x / tam->y), LINEAS_MAPA))
		return NULL;
	gs_ortho(0.0f, 1.0f, 0.0f, 1.0f, -100.0f, 100.0f);
	gs_effect_set_vec2(gs_effect_get_param_by_name(s->efecto, "tam"), tam);
	gs_effect_set_float(gs_effect_get_param_by_name(s->efecto, "entrada"), entrada);
	gs_effect_set_float(gs_effect_get_param_by_name(s->efecto, "salida"), salida);
	gs_blend_state_push();
	gs_enable_blending(false);
	while (gs_effect_loop(s->efecto, s->animacion->mapa))
		gs_draw_sprite(NULL, 0, 1, 1);
	gs_blend_state_pop();
	gs_texrender_end(s->mapa);
	return gs_texrender_get_texture(s->mapa);
}

static void stinger_dibujar(void *datos, gs_effect_t *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	struct stinger *s = datos;
	const float t = obs_transition_get_time(s->fuente);
	/* Fuera de una transición devuelve false y no se dibuja nada más. */
	if (!obs_transition_video_render_direct(s->fuente, t < 0.5f ? OBS_TRANSITION_SOURCE_A : OBS_TRANSITION_SOURCE_B))
		return;
	const uint32_t cx = obs_source_get_width(s->fuente), cy = obs_source_get_height(s->fuente);
	if (t >= 1.0f || !cx || !cy)
		return;

	const float entrada = fminf(t / TAPADA, 1.0f), salida = fmaxf((t - DESTAPA) / (1.0f - DESTAPA), 0.0f);
	/* Lo que avanza el borde en medio fotograma de 60: la curva va más deprisa a mitad de camino. */
	const float p = salida > 0.0f ? salida : entrada;
	const float estela = 6.0f * p * (1.0f - p) * 2.0f / (TAPADA * s->segundos) / 120.0f;
	float silueta = 0.0f;
	struct vec2 tam, cartel = {0};
	vec2_set(&tam, (float)cx, (float)cy);
	/* Antes que nada: OBS olvida los parámetros del shader al terminar cada técnica. */
	gs_texture_t *mapa = s->animacion->mapa ? calcular_mapa(s, &tam, entrada, salida) : NULL;
	if (mapa)
		gs_effect_set_texture(gs_effect_get_param_by_name(s->efecto, "mapa"), mapa);
	gs_texture_t *tex = s->cartel ? gs_texrender_get_texture(s->cartel) : NULL;
	if (tex && t > SALE_LOGO) {
		/* Crece con un rebote elástico y luego sigue acercándose muy despacio. */
		const float x = (t - SALE_LOGO) / 0.25f;
		const float zoom = (1.0f - powf(2.0f, -9.0f * x) * cosf(x * 9.0f)) * (1.0f + 0.08f * (t - SALE_LOGO));
		silueta = fmaxf(1.0f - x * 1.4f, 0.0f);
		const float escala = zoom * fminf(tam.y / 1080.0f, tam.x / 1920.0f);
		vec2_set(&cartel, s->cartel_w * escala, s->cartel_h * escala);
		gs_effect_set_texture_srgb(gs_effect_get_param_by_name(s->efecto, "image"), tex);
	}

	const bool previo = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_effect_set_vec2(gs_effect_get_param_by_name(s->efecto, "tam"), &tam);
	gs_effect_set_vec2(gs_effect_get_param_by_name(s->efecto, "cartel"), &cartel);
	gs_effect_set_float(gs_effect_get_param_by_name(s->efecto, "entrada"), entrada);
	gs_effect_set_float(gs_effect_get_param_by_name(s->efecto, "salida"), salida);
	gs_effect_set_float(gs_effect_get_param_by_name(s->efecto, "estela"), estela);
	gs_effect_set_float(gs_effect_get_param_by_name(s->efecto, "silueta"), silueta);
	poner_color(s->efecto, "fondo", s->fondo);
	poner_color(s->efecto, "banda", s->banda);
	poner_color(s->efecto, "filo", s->filo);
	gs_blend_state_push();
	gs_reset_blend_state();
	while (gs_effect_loop(s->efecto, s->animacion->tecnica))
		gs_draw_sprite(NULL, 0, cx, cy);
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(previo);
}

static float volumen_a(void *datos, float t)
{
	UNUSED_PARAMETER(datos);
	return 1.0f - t;
}

static float volumen_b(void *datos, float t)
{
	UNUSED_PARAMETER(datos);
	return t;
}

static bool stinger_audio(void *datos, uint64_t *ts, struct obs_source_audio_mix *audio, uint32_t mezclas, size_t canales,
			  size_t frecuencia)
{
	struct stinger *s = datos;
	return obs_transition_audio_render(s->fuente, ts, audio, mezclas, canales, frecuencia, volumen_a, volumen_b);
}

static enum gs_color_space stinger_color(void *datos, size_t n, const enum gs_color_space *preferidos)
{
	UNUSED_PARAMETER(n);
	UNUSED_PARAMETER(preferidos);
	return obs_transition_video_get_color_space(((struct stinger *)datos)->fuente);
}

static struct obs_source_info info_stinger = {
	.id = "neofx_stinger",
	.type = OBS_SOURCE_TYPE_TRANSITION,
	.get_name = stinger_nombre,
	.create = stinger_crear,
	.destroy = stinger_destruir,
	.update = stinger_actualizar,
	.get_properties = stinger_propiedades,
	.get_defaults = stinger_defecto,
	.video_tick = stinger_tick,
	.video_render = stinger_dibujar,
	.audio_render = stinger_audio,
	.video_get_color_space = stinger_color,
};

bool obs_module_load(void)
{
	obs_register_source(&info_stinger);
	return true;
}
