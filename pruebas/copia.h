/* Pruebas de la copia de fuente. Lo incluye probar-escenas.c, que aporta láminas y utilidades. */

/* Filtro de prueba: lo tapa todo con un color. */
static const char *tapa_nombre(void *p)
{
	(void)p;
	return "tapa";
}

static void *tapa_crear(obs_data_t *a, obs_source_t *s)
{
	uint32_t *t = bzalloc(sizeof(*t));
	(void)s;
	*t = (uint32_t)obs_data_get_int(a, "color");
	return t;
}

static void tapa_dibujar(void *p, gs_effect_t *e)
{
	struct vec4 c;
	e = obs_get_base_effect(OBS_EFFECT_SOLID);
	vec4_from_rgba(&c, *(uint32_t *)p);
	gs_effect_set_vec4(gs_effect_get_param_by_name(e, "color"), &c);
	while (gs_effect_loop(e, "Solid"))
		gs_draw_sprite(NULL, 0, 64, 64);
}

static struct obs_source_info info_tapa = {
	.id = "tapa",
	.type = OBS_SOURCE_TYPE_FILTER,
	.output_flags = OBS_SOURCE_VIDEO,
	.get_name = tapa_nombre,
	.create = tapa_crear,
	.destroy = lamina_destruir,
	.video_render = tapa_dibujar,
};

/* Cámara de prueba: fuente asíncrona, como una webcam real. */
static void *camara_crear(obs_data_t *a, obs_source_t *s)
{
	(void)a;
	return s;
}

static void camara_destruir(void *p)
{
	(void)p;
}

static struct obs_source_info info_camara = {
	.id = "camara",
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_ASYNC_VIDEO,
	.get_name = tapa_nombre,
	.create = camara_crear,
	.destroy = camara_destruir,
};

static void emitir(obs_source_t *camara, uint32_t bgra)
{
	static uint32_t px[64 * 64];
	for (int i = 0; i < 64 * 64; i++)
		px[i] = bgra;
	struct obs_source_frame f = {.data = {(uint8_t *)px}, .linesize = {64 * 4}, .width = 64, .height = 64,
				     .timestamp = os_gettime_ns(), .format = VIDEO_FORMAT_BGRA, .full_range = true};
	obs_source_output_video(camara, &f);
}

/* Color RGB en el centro de una fuente de 64x64. */
static uint32_t color_de(obs_source_t *s)
{
	uint32_t color = 0, ancho = 0;
	uint8_t *px = NULL;
	struct vec4 negro;
	vec4_zero(&negro);
	obs_enter_graphics();
	gs_texrender_t *tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_stagesurf_t *st = gs_stagesurface_create(64, 64, GS_RGBA);
	if (gs_texrender_begin(tr, 64, 64)) {
		gs_clear(GS_CLEAR_COLOR, &negro, 0.0f, 0);
		gs_ortho(0.0f, 64.0f, 0.0f, 64.0f, -100.0f, 100.0f);
		obs_source_video_render(s);
		gs_texrender_end(tr);
	}
	gs_stage_texture(st, gs_texrender_get_texture(tr));
	if (gs_stagesurface_map(st, &px, &ancho)) {
		const uint8_t *p = px + 32 * ancho + 32 * 4;
		color = (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
		gs_stagesurface_unmap(st);
	}
	gs_stagesurface_destroy(st);
	gs_texrender_destroy(tr);
	obs_leave_graphics();
	return color;
}

static bool esperar_color(obs_source_t *s, uint32_t color)
{
	uint32_t visto = 0;
	for (int i = 0; i < 90; i++) {
		if ((visto = color_de(s)) == color)
			return true;
		fotogramas(1);
	}
	printf("       color %06X; debe ser %06X\n", visto, color);
	return false;
}

static void copiar_de(obs_source_t *copia, obs_source_t *original, bool con_filtros)
{
	obs_data_t *a = obs_data_create();
	obs_data_set_string(a, "original", obs_source_get_uuid(original));
	obs_data_set_bool(a, "con_filtros", con_filtros);
	obs_source_update(copia, a);
	obs_data_release(a);
	fotogramas(3);
}

static void tapar(obs_source_t *s, uint32_t color)
{
	obs_data_t *a = obs_data_create();
	obs_data_set_int(a, "color", color);
	obs_source_t *f = obs_source_create_private("tapa", "tapa", a);
	obs_source_filter_add(s, f);
	obs_source_release(f);
	obs_data_release(a);
}

static void probar_copia(void)
{
	obs_register_source(&info_tapa);
	obs_register_source(&info_camara);

	/* Colores de OBS en ABGR; color_de() los da en RGB. */
	obs_source_t *original = crear_lamina("original", 0xFF00FF00, 64, 64);
	obs_source_t *copia = obs_source_create("neofx_copia", "copia", NULL, NULL);
	tapar(original, 0xFF0000FF);
	copiar_de(copia, original, false);
	comprobar(esperar_color(original, 0xFF0000), "copia: la original se ve con su filtro");
	comprobar(esperar_color(copia, 0x00FF00) && obs_source_get_width(copia) == 64, "copia: sale limpia, sin ese filtro");
	copiar_de(copia, original, true);
	comprobar(esperar_color(copia, 0xFF0000), "copia: con la casilla, incluye los filtros de la original");
	tapar(copia, 0xFFFF0000);
	comprobar(esperar_color(copia, 0x0000FF) && esperar_color(original, 0xFF0000),
		  "copia: su filtro no afecta a la original");

	/* La cámara no está en ninguna escena: solo la copia la dibuja. */
	obs_source_t *camara = obs_source_create("camara", "camara", NULL, NULL);
	obs_source_t *copia2 = obs_source_create("neofx_copia", "copia2", NULL, NULL);
	tapar(camara, 0xFF0000FF);
	copiar_de(copia2, camara, false);
	obs_source_inc_showing(copia2);
	emitir(camara, 0xFF00FF00);
	const bool verde = esperar_color(copia2, 0x00FF00);
	emitir(camara, 0xFF0000FF);
	comprobar(verde && esperar_color(copia2, 0x0000FF), "copia: una camara oculta sigue en movimiento");

	obs_source_t *e = escena_actual();
	obs_scene_add(obs_scene_from_source(e), copia);
	copiar_de(copia, e, false);
	comprobar(obs_source_get_width(copia) == 0, "copia: rechaza copiar la escena que la contiene");
	copiar_de(copia, copia2, false);
	copiar_de(copia2, copia, false);
	comprobar(obs_source_get_width(copia2) == 0, "copia: dos copias no pueden mirarse entre si");
	obs_source_release(e);

	copiar_de(copia2, original, false);
	obs_source_dec_showing(copia2);
	obs_source_remove(original);
	obs_source_release(original);
	fotogramas(3);
	original = obs_get_source_by_name("original");
	comprobar(!original && obs_source_get_width(copia2) == 0, "copia: si se borra la original, queda vacia y la suelta");

	obs_source_release(camara);
	obs_source_release(copia);
	obs_source_release(copia2);
}
