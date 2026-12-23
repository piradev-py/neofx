/* Carga neofx-video en el libobs instalado, dibuja cada estilo y mide su coste en GPU.
 * Uso, desde <OBS>/bin/64bit: probar-video <dll> <carpeta data> <imagen> <carpeta salida>
 * No abre OBS ni lee su configuración. */
#include <obs.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

#define CX 1920
#define CY 1080
#define REPETICIONES 300

static int errores;

static void registro(int nivel, const char *msg, va_list args, void *p)
{
	(void)p;
	if (nivel <= (getenv("NEOFX_LOG") ? LOG_INFO : LOG_WARNING)) {
		vprintf(msg, args);
		printf("\n");
		/* Sin OBS no hay menú Herramientas donde apuntar el botón: ese aviso no cuenta. */
		errores += nivel <= LOG_ERROR && !strstr(msg, "with no callbacks");
	}
}

static bool cargar(const char *dll, const char *datos)
{
	obs_module_t *m = NULL;
	return obs_open_module(&m, dll, datos) == MODULE_SUCCESS && obs_init_module(m);
}

/* Fuente mínima. CUSTOM_DRAW obliga a OBS a capturarla en textura antes del filtro, como una captura de juego. */
static gs_texture_t *foto;

static const char *foto_nombre(void *p)
{
	(void)p;
	return "foto";
}

static void *foto_crear(obs_data_t *a, obs_source_t *s)
{
	(void)a;
	return s;
}

static void foto_destruir(void *p)
{
	(void)p;
}

static uint32_t foto_cx(void *p)
{
	(void)p;
	return gs_texture_get_width(foto);
}

static uint32_t foto_cy(void *p)
{
	(void)p;
	return gs_texture_get_height(foto);
}

static void foto_dibujar(void *p, gs_effect_t *e)
{
	(void)p;
	e = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_effect_set_texture(gs_effect_get_param_by_name(e, "image"), foto);
	while (gs_effect_loop(e, "Draw"))
		gs_draw_sprite(foto, 0, 0, 0);
}

static struct obs_source_info info_foto = {
	.id = "foto",
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW,
	.get_name = foto_nombre,
	.create = foto_crear,
	.destroy = foto_destruir,
	.get_width = foto_cx,
	.get_height = foto_cy,
	.video_render = foto_dibujar,
};

/* Los ajustes de un filtro se aplican en el siguiente fotograma. */
static bool esperar_fotogramas(uint32_t n)
{
	const uint32_t meta = obs_get_total_frames() + n;
	for (int i = 0; i < 5000 && obs_get_total_frames() < meta; i++)
		Sleep(1);
	return obs_get_total_frames() >= meta;
}

static bool dibujar(gs_texrender_t *tr, obs_source_t *s)
{
	struct vec4 negro;
	vec4_zero(&negro);
	gs_texrender_reset(tr);
	if (!gs_texrender_begin(tr, CX, CY))
		return false;
	gs_clear(GS_CLEAR_COLOR, &negro, 0.0f, 0);
	gs_ortho(0.0f, CX, 0.0f, CY, -100.0f, 100.0f);
	gs_matrix_push();
	gs_matrix_scale3f((float)CX / obs_source_get_width(s), (float)CY / obs_source_get_height(s), 1.0f);
	obs_source_video_render(s);
	gs_matrix_pop();
	gs_texrender_end(tr);
	return true;
}

/* Media de muchas pasadas. OBS captura la fuente una vez por fotograma, así que la captura casi no cuenta aquí. */
static double medir(gs_texrender_t *tr, obs_source_t *s)
{
	uint64_t ticks = 0, frecuencia = 0;
	bool separado = true;
	gs_timer_range_t *rango = gs_timer_range_create();
	gs_timer_t *reloj = gs_timer_create();
	gs_timer_range_begin(rango);
	gs_timer_begin(reloj);
	for (int i = 0; i < REPETICIONES; i++)
		dibujar(tr, s);
	gs_timer_end(reloj);
	gs_timer_range_end(rango);
	gs_flush();
	while (!gs_timer_range_get_data(rango, &separado, &frecuencia))
		Sleep(1);
	while (!gs_timer_get_data(reloj, &ticks))
		Sleep(1);
	gs_timer_destroy(reloj);
	gs_timer_range_destroy(rango);
	return separado || !frecuencia ? -1.0 : ticks * 1000.0 / frecuencia / REPETICIONES;
}

/* Guarda en BMP y devuelve el brillo medio, para detectar imágenes vacías. */
static uint64_t huella;
static double guardar(gs_texrender_t *tr, const char *ruta)
{
	gs_stagesurf_t *st = gs_stagesurface_create(CX, CY, GS_RGBA);
	uint8_t *px = NULL;
	uint32_t ancho = 0;
	double suma = 0;
	huella = 0;
	gs_stage_texture(st, gs_texrender_get_texture(tr));
	FILE *f = fopen(ruta, "wb");
	if (f && gs_stagesurface_map(st, &px, &ancho)) {
		BITMAPINFOHEADER ih = {sizeof(ih), CX, -CY, 1, 24, BI_RGB, CX * CY * 3, 0, 0, 0, 0};
		BITMAPFILEHEADER fh = {0x4D42, sizeof(fh) + sizeof(ih) + CX * CY * 3, 0, 0, sizeof(fh) + sizeof(ih)};
		fwrite(&fh, sizeof(fh), 1, f);
		fwrite(&ih, sizeof(ih), 1, f);
		for (int y = 0; y < CY; y++) {
			static uint8_t fila[CX * 3];
			for (int x = 0; x < CX; x++) {
				const uint8_t *p = px + y * ancho + x * 4;
				fila[x * 3] = p[2];
				fila[x * 3 + 1] = p[1];
				fila[x * 3 + 2] = p[0];
				suma += p[0] + p[1] + p[2];
				huella = huella * 31 + p[0] + p[1] * 7 + p[2] * 13;
			}
			fwrite(fila, sizeof(fila), 1, f);
		}
		gs_stagesurface_unmap(st);
	}
	if (f)
		fclose(f);
	gs_stagesurface_destroy(st);
	return suma / (CX * CY * 3.0);
}

int main(int argc, char **argv)
{
	if (argc != 5)
		return 2;
	base_set_log_handler(registro, NULL);
	/* libobs busca sus DLL junto al ejecutable; aquí hay que señalarle la carpeta de OBS. */
	wchar_t carpeta[MAX_PATH];
	GetCurrentDirectoryW(MAX_PATH, carpeta);
	AddDllDirectory(carpeta);
	struct obs_video_info ovi = {.graphics_module = "libobs-d3d11", .fps_num = 60, .fps_den = 1,
				     .base_width = CX, .base_height = CY, .output_width = CX, .output_height = CY,
				     .output_format = VIDEO_FORMAT_NV12, .colorspace = VIDEO_CS_709,
				     .range = VIDEO_RANGE_PARTIAL, .scale_type = OBS_SCALE_BILINEAR};
	const bool arranca = obs_startup("es-ES", argv[4], NULL);
	const int video = arranca ? obs_reset_video(&ovi) : -99;
	if (video != OBS_VIDEO_SUCCESS) {
		printf("FALLO: no arranca libobs (inicio %d, video %d)\n", arranca, video);
		return 1;
	}
	obs_register_source(&info_foto);
	if (!cargar(argv[1], argv[2])) {
		printf("FALLO: no carga el plugin\n");
		return 1;
	}

	obs_data_t *a;
	obs_enter_graphics();
	foto = gs_texture_create_from_file(argv[3]);
	obs_leave_graphics();
	obs_source_t *imagen = obs_source_create("foto", "imagen", NULL, NULL);
	obs_source_t *filtro = obs_source_create("neofx_estilo", "estilo", NULL, NULL);
	if (!filtro || !foto) {
		printf("FALLO: no se crea el filtro o la imagen\n");
		return 1;
	}

	obs_enter_graphics();
	gs_texrender_t *tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	const double base = medir(tr, imagen);
	printf("%-12s %.4f ms\n", "sin filtro", base);
	char ruta[MAX_PATH];
	snprintf(ruta, sizeof(ruta), "%s/intensidad0.tmp", argv[4]);
	dibujar(tr, imagen);
	guardar(tr, ruta);
	const uint64_t original = huella;
	obs_leave_graphics();

	obs_source_filter_add(imagen, filtro);
	obs_properties_t *props = obs_source_properties(filtro);
	obs_property_t *lista = obs_properties_get(props, "estilo");
	const size_t n = obs_property_list_item_count(lista);
	for (size_t i = 0; i < n; i++) {
		const char *id = obs_property_list_item_string(lista, i);
		a = obs_data_create();
		obs_data_set_string(a, "estilo", id);
		obs_source_update(filtro, a);
		obs_data_release(a);
		if (!esperar_fotogramas(2)) {
			printf("FALLO: el motor no avanza\n");
			return 1;
		}

		obs_enter_graphics();
		const double ms = medir(tr, imagen);
		snprintf(ruta, sizeof(ruta), "%s/%02d-%s.bmp", argv[4], (int)i, id);
		const double brillo = guardar(tr, ruta);
		obs_leave_graphics();
		printf("%-12s %.4f ms  brillo %.0f%s\n", id, ms, brillo, brillo < 5 ? "  FALLO: imagen vacia" : "");
		errores += brillo < 5;
	}
	/* El glitch va a ráfagas: fuera de ellas la imagen no cambia. Busca primero esa imagen limpia
	 * (en una ráfaga cambia cada 5 fotogramas) y luego guarda una ráfaga de cada tamaño. */
	a = obs_data_create();
	obs_data_set_string(a, "estilo", "glitch");
	obs_source_update(filtro, a);
	esperar_fotogramas(2);
	snprintf(ruta, sizeof(ruta), "%s/intensidad0.tmp", argv[4]);
	uint64_t limpia = 0;
	for (int i = 0, iguales = 0; i < 600 && iguales < 8 && esperar_fotogramas(2); i++) {
		obs_enter_graphics();
		dibujar(tr, imagen);
		guardar(tr, ruta);
		obs_leave_graphics();
		iguales = huella == limpia ? iguales + 1 : 0;
		limpia = huella;
	}
	bool cambia = true;
	for (int tam = 10; tam <= 100 && cambia; tam += 45) {
		obs_data_set_int(a, "distorsion", tam);
		obs_source_update(filtro, a);
		esperar_fotogramas(2);
		snprintf(ruta, sizeof(ruta), "%s/13-glitch-tam-%03d.bmp", argv[4], tam);
		cambia = false;
		for (int i = 0; i < 600 && !cambia && esperar_fotogramas(2); i++) {
			obs_enter_graphics();
			dibujar(tr, imagen);
			guardar(tr, ruta);
			obs_leave_graphics();
			cambia = huella != limpia;
		}
	}

	/* Píxel con el deslizador bajo: debe quedar fino. */
	obs_data_t *fino = obs_data_create();
	obs_data_set_string(fino, "estilo", "pixel");
	obs_data_set_int(fino, "intensidad", 20);
	obs_source_update(filtro, fino);
	obs_data_release(fino);
	esperar_fotogramas(2);
	snprintf(ruta, sizeof(ruta), "%s/14-pixel-al-20.bmp", argv[4]);
	obs_enter_graphics();
	dibujar(tr, imagen);
	guardar(tr, ruta);
	obs_leave_graphics();
	printf("glitch a rafagas: %s\n", cambia ? "si" : "FALLO");
	errores += !cambia;

	obs_data_set_int(a, "intensidad", 0);
	obs_source_update(filtro, a);
	obs_data_release(a);
	esperar_fotogramas(2);
	snprintf(ruta, sizeof(ruta), "%s/intensidad0.tmp", argv[4]);
	obs_enter_graphics();
	dibujar(tr, imagen);
	guardar(tr, ruta);
	obs_leave_graphics();
	remove(ruta);
	printf("intensidad 0 deja la imagen intacta: %s\n", huella == original ? "si" : "FALLO");
	errores += huella != original;
	/* Cada control extra solo debe verse en su estilo. */
	bool controles = true;
	for (size_t i = 0; i < n; i++) {
		const char *id = obs_property_list_item_string(lista, i);
		obs_data_t *c = obs_data_create();
		obs_data_set_string(c, "estilo", id);
		obs_property_modified(lista, c);
		obs_data_release(c);
		controles &= obs_property_visible(obs_properties_get(props, "distorsion")) == !strcmp(id, "glitch");
		controles &= obs_property_visible(obs_properties_get(props, "color_oscuro")) == !strcmp(id, "duotono");
		controles &= !strcmp(obs_property_description(obs_properties_get(props, "intensidad")), "Intensidad") ==
			     !!strcmp(id, "pixel");
	}
	printf("controles visibles correctos: %s\n", controles ? "si" : "FALLO");
	errores += !controles;
	obs_properties_destroy(props);

	obs_enter_graphics();
	gs_texrender_destroy(tr);
	obs_leave_graphics();
	obs_source_filter_remove(imagen, filtro);
	obs_source_release(filtro);
	obs_source_release(imagen);
	obs_enter_graphics();
	gs_texture_destroy(foto);
	obs_leave_graphics();
	obs_shutdown();
	printf("%d estilos, %d errores, %ld fugas de memoria\n", (int)n, errores, bnum_allocs());
	return errores || n != 13;
}
