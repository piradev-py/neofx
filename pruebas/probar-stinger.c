/* Prueba el stinger en el libobs instalado: las 3 etapas de cada animacion, el logo, el texto y su coste.
 * Uso, desde <OBS>/bin/64bit: probar-stinger <dll> <carpeta data> <logo> <carpeta salida>
 * No abre OBS ni lee su configuracion. */
#include <obs.h>
#include <math.h>
#include <stdio.h>
#include <windows.h>

#define CX 1920
#define CY 1080
#define REPETICIONES 300

static int errores;

static void registro(int nivel, const char *msg, va_list args, void *p)
{
	(void)p;
	if (nivel <= LOG_WARNING) {
		vprintf(msg, args);
		printf("\n");
		errores += nivel <= LOG_ERROR;
	}
}

static void comprobar(bool bien, const char *animacion, const char *que)
{
	printf("%-6s %s: %s\n", bien ? "ok" : "FALLO", animacion, que);
	errores += !bien;
}

/* Escenas de prueba: un color puro que no usa el stinger. */
static const char *plana_nombre(void *p)
{
	(void)p;
	return "plana";
}

static void *plana_crear(obs_data_t *a, obs_source_t *s)
{
	uint32_t *c = bzalloc(sizeof(*c));
	(void)s;
	*c = (uint32_t)obs_data_get_int(a, "color");
	return c;
}

static uint32_t plana_cx(void *p)
{
	(void)p;
	return CX;
}

static uint32_t plana_cy(void *p)
{
	(void)p;
	return CY;
}

static void plana_dibujar(void *p, gs_effect_t *e)
{
	struct vec4 c;
	e = obs_get_base_effect(OBS_EFFECT_SOLID);
	vec4_from_rgba(&c, *(uint32_t *)p);
	gs_effect_set_vec4(gs_effect_get_param_by_name(e, "color"), &c);
	while (gs_effect_loop(e, "Solid"))
		gs_draw_sprite(NULL, 0, CX, CY);
}

static struct obs_source_info info_plana = {
	.id = "plana",
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW,
	.get_name = plana_nombre,
	.create = plana_crear,
	.destroy = bfree,
	.get_width = plana_cx,
	.get_height = plana_cy,
	.video_render = plana_dibujar,
};

static obs_source_t *crear_plana(const char *nombre, uint32_t color)
{
	obs_data_t *a = obs_data_create();
	obs_data_set_int(a, "color", color);
	obs_source_t *s = obs_source_create("plana", nombre, a, NULL);
	obs_data_release(a);
	return s;
}

static bool fotogramas(uint32_t n)
{
	const uint32_t meta = obs_get_total_frames() + n;
	for (int i = 0; i < 5000 && obs_get_total_frames() < meta; i++)
		Sleep(1);
	return obs_get_total_frames() >= meta;
}

/* Lleva la transicion a un instante exacto. */
static bool ir_a(obs_source_t *tr, float t)
{
	for (int i = 0; i < 600; i++) {
		obs_transition_set_manual_time(tr, t);
		fotogramas(1);
		if (fabsf(obs_transition_get_time(tr) - t) < 0.0005f)
			return true;
	}
	return false;
}

static bool dibujar(gs_texrender_t *lienzo, obs_source_t *s)
{
	struct vec4 negro;
	vec4_zero(&negro);
	gs_texrender_reset(lienzo);
	if (!gs_texrender_begin(lienzo, CX, CY))
		return false;
	gs_clear(GS_CLEAR_COLOR, &negro, 0.0f, 0);
	gs_ortho(0.0f, CX, 0.0f, CY, -100.0f, 100.0f);
	obs_source_video_render(s);
	gs_texrender_end(lienzo);
	return true;
}

static uint8_t imagen[CY][CX * 4]; /* BGRA */

static void fotografiar(gs_texrender_t *lienzo, obs_source_t *s, const char *carpeta, const char *nombre)
{
	uint8_t *px = NULL;
	uint32_t ancho = 0;
	obs_enter_graphics();
	gs_stagesurf_t *st = gs_stagesurface_create(CX, CY, GS_RGBA);
	dibujar(lienzo, s);
	gs_stage_texture(st, gs_texrender_get_texture(lienzo));
	if (gs_stagesurface_map(st, &px, &ancho)) {
		for (int y = 0; y < CY; y++)
			for (int x = 0; x < CX; x++) {
				const uint8_t *p = px + y * ancho + x * 4;
				imagen[y][x * 4] = p[2];
				imagen[y][x * 4 + 1] = p[1];
				imagen[y][x * 4 + 2] = p[0];
				imagen[y][x * 4 + 3] = 255;
			}
		gs_stagesurface_unmap(st);
	}
	gs_stagesurface_destroy(st);
	obs_leave_graphics();
	if (!nombre)
		return;
	char ruta[MAX_PATH];
	snprintf(ruta, sizeof(ruta), "%s/%s.bmp", carpeta, nombre);
	FILE *f = fopen(ruta, "wb");
	if (!f)
		return;
	BITMAPINFOHEADER ih = {sizeof(ih), CX, -CY, 1, 32, BI_RGB, sizeof(imagen), 0, 0, 0, 0};
	BITMAPFILEHEADER fh = {0x4D42, sizeof(fh) + sizeof(ih) + sizeof(imagen), 0, 0, sizeof(fh) + sizeof(ih)};
	fwrite(&fh, sizeof(fh), 1, f);
	fwrite(&ih, sizeof(ih), 1, f);
	fwrite(imagen, sizeof(imagen), 1, f);
	fclose(f);
}

/* Parte de la pantalla, de 0 a 1, en la que se ve ese color puro. */
static double visible(int r, int g, int b)
{
	int n = 0;
	for (int y = 0; y < CY; y++)
		for (int x = 0; x < CX; x++) {
			const uint8_t *p = &imagen[y][x * 4];
			n += abs(p[2] - r) < 6 && abs(p[1] - g) < 6 && abs(p[0] - b) < 6;
		}
	return (double)n / (CX * CY);
}

#define VE_A visible(0, 255, 0)
#define VE_B visible(255, 0, 255)

static double medir(gs_texrender_t *lienzo, obs_source_t *s)
{
	uint64_t ticks = 0, frecuencia = 0;
	bool separado = true;
	obs_enter_graphics();
	gs_timer_range_t *rango = gs_timer_range_create();
	gs_timer_t *reloj = gs_timer_create();
	gs_timer_range_begin(rango);
	gs_timer_begin(reloj);
	for (int i = 0; i < REPETICIONES; i++)
		dibujar(lienzo, s);
	gs_timer_end(reloj);
	gs_timer_range_end(rango);
	gs_flush();
	while (!gs_timer_range_get_data(rango, &separado, &frecuencia))
		Sleep(1);
	while (!gs_timer_get_data(reloj, &ticks))
		Sleep(1);
	gs_timer_destroy(reloj);
	gs_timer_range_destroy(rango);
	obs_leave_graphics();
	return separado || !frecuencia ? -1.0 : ticks * 1000.0 / frecuencia / REPETICIONES;
}

static void ajustar(obs_source_t *tr, const char *animacion, const char *logo, const char *texto)
{
	obs_data_t *a = obs_data_create();
	obs_data_set_string(a, "animacion", animacion);
	obs_data_set_string(a, "logo", logo);
	obs_data_set_string(a, "texto", texto);
	obs_source_update(tr, a);
	obs_data_release(a);
	fotogramas(3);
}

/* Pixeles distintos respecto a una copia, para saber si el logo o el texto se ven. */
static int distintos(const uint8_t *otra)
{
	int n = 0;
	for (size_t i = 0; i < sizeof(imagen); i += 4)
		n += abs(imagen[i / (CX * 4)][i % (CX * 4) + 1] - otra[i + 1]) > 12; /* basta con el verde */
	return n;
}

int main(int argc, char **argv)
{
	if (argc != 5)
		return 2;
	setvbuf(stdout, NULL, _IONBF, 0);
	base_set_log_handler(registro, NULL);
	/* libobs busca sus DLL junto al ejecutable; aqui hay que senalarle la carpeta de OBS. */
	wchar_t carpeta[MAX_PATH];
	GetCurrentDirectoryW(MAX_PATH, carpeta);
	AddDllDirectory(carpeta);
	struct obs_video_info ovi = {.graphics_module = "libobs-d3d11", .fps_num = 60, .fps_den = 1,
				     .base_width = CX, .base_height = CY, .output_width = CX, .output_height = CY,
				     .output_format = VIDEO_FORMAT_NV12, .colorspace = VIDEO_CS_709,
				     .range = VIDEO_RANGE_PARTIAL, .scale_type = OBS_SCALE_BILINEAR};
	obs_module_t *mod = NULL, *texto = NULL;
	if (!obs_startup("es-ES", argv[4], NULL) || obs_reset_video(&ovi) != OBS_VIDEO_SUCCESS ||
	    obs_open_module(&texto, "../../core/obs-text/obs-text.dll", "../../core/obs-text/data") != MODULE_SUCCESS ||
	    !obs_init_module(texto) || obs_open_module(&mod, argv[1], argv[2]) != MODULE_SUCCESS || !obs_init_module(mod)) {
		printf("FALLO: no arranca libobs o no carga el plugin\n");
		return 1;
	}
	obs_register_source(&info_plana);
	obs_source_t *a = crear_plana("escena 1", 0xFF00FF00), *b = crear_plana("escena 2", 0xFFFF00FF);
	obs_source_t *tr = obs_source_create("neofx_stinger", "stinger", NULL, NULL);
	if (!tr) {
		printf("FALLO: no se crea la transicion\n");
		return 1;
	}
	obs_enter_graphics();
	gs_texrender_t *lienzo = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	obs_leave_graphics();
	obs_transition_set_size(tr, CX, CY);
	comprobar(obs_transition_fixed(tr), "general", "lleva su propia duracion");

	obs_properties_t *props = obs_source_properties(tr);
	obs_property_t *lista = obs_properties_get(props, "animacion");
	const size_t n = obs_property_list_item_count(lista);
	static uint8_t sin_nada[sizeof(imagen)];

	for (size_t i = 0; i < n; i++) {
		const char *id = obs_property_list_item_string(lista, i);
		char nombre[64];
		ajustar(tr, id, argv[3], "PIRA GAMING");
		obs_transition_set(tr, a);
		fotogramas(2);
		fotografiar(lienzo, tr, argv[4], NULL);
		comprobar(VE_A == 1.0, id, "en reposo solo se ve la escena 1");

		obs_transition_start(tr, OBS_TRANSITION_MODE_MANUAL, 1000, b);
		bool llega = true, sube = true, tapada = true, mezcla = false;
		double antes = 1.0;
		const float ida[] = {0.001f, 0.1f, 0.2f, 0.3f, 0.36f};
		for (int k = 0; k < 5; k++) {
			llega &= ir_a(tr, ida[k]);
			snprintf(nombre, sizeof(nombre), "40-%02zu-%s-1", i, id);
			fotografiar(lienzo, tr, argv[4], k == 2 ? nombre : NULL);
			const double ve = VE_A;
			if (k == 0)
				comprobar(ve > 0.995, id, "A: empieza con la escena 1 limpia");
			sube &= ve <= antes + 0.0001;
			mezcla |= VE_B > 0;
			antes = ve;
		}
		comprobar(sube && antes < 0.6, id, "la va tapando sin destaparla");
		const float tapado[] = {0.4f, 0.45f, 0.499f, 0.501f, 0.55f, 0.6f};
		for (int k = 0; k < 6; k++) {
			llega &= ir_a(tr, tapado[k]);
			snprintf(nombre, sizeof(nombre), "40-%02zu-%s-2", i, id);
			fotografiar(lienzo, tr, argv[4], k == 3 ? nombre : NULL);
			tapada &= VE_A == 0.0 && VE_B == 0.0;
		}
		comprobar(tapada, id, "B: del 40 al 60 % no se ve ni un pixel de ninguna escena");
		bool baja = true;
		antes = 0.0;
		const float vuelta[] = {0.64f, 0.7f, 0.8f, 0.9f, 0.999f};
		for (int k = 0; k < 5; k++) {
			llega &= ir_a(tr, vuelta[k]);
			snprintf(nombre, sizeof(nombre), "40-%02zu-%s-3", i, id);
			fotografiar(lienzo, tr, argv[4], k == 2 ? nombre : NULL);
			const double ve = VE_B;
			baja &= ve >= antes - 0.0001;
			mezcla |= VE_A > 0;
			antes = ve;
		}
		comprobar(baja && antes > 0.995, id, "C: descubre la escena 2 hasta dejarla limpia");
		comprobar(!mezcla && llega, id, "nunca se ven las dos escenas a la vez");
		obs_transition_force_stop(tr);
		obs_transition_set(tr, b);
		fotogramas(2);
		fotografiar(lienzo, tr, argv[4], NULL);
		comprobar(VE_B == 1.0, id, "al terminar solo queda la escena 2");
	}
	obs_properties_destroy(props);

	/* Logo y texto, cada uno por su cuenta, en plena etapa B. */
	obs_transition_set(tr, a);
	obs_transition_start(tr, OBS_TRANSITION_MODE_MANUAL, 1000, b);
	ir_a(tr, 0.58f);
	ajustar(tr, "Diagonal", "", "");
	fotografiar(lienzo, tr, argv[4], "41-solo-colores");
	memcpy(sin_nada, imagen, sizeof(imagen));
	ajustar(tr, "Diagonal", argv[3], "");
	fotografiar(lienzo, tr, argv[4], "42-solo-logo");
	const int con_logo = distintos(sin_nada);
	ajustar(tr, "Diagonal", "", "PIRA GAMING");
	fotografiar(lienzo, tr, argv[4], "43-solo-texto");
	const int con_texto = distintos(sin_nada);
	ajustar(tr, "Diagonal", "C:/no/existe.png", "");
	fotografiar(lienzo, tr, argv[4], NULL);
	const int sin_archivo = distintos(sin_nada);
	printf("       pixeles: logo %d, texto %d, archivo inexistente %d\n", con_logo, con_texto, sin_archivo);
	comprobar(con_logo > 20000, "contenido", "el logo se ve");
	comprobar(con_texto > 10000, "contenido", "el texto se ve sin logo");
	comprobar(sin_archivo == 0, "contenido", "si falta el archivo del logo, sigue con los colores");

	/* Coste, sin nada mas en marcha. */
	obs_transition_force_stop(tr);
	obs_transition_set(tr, a);
	fotogramas(2);
	printf("en reposo    %.4f ms\n", medir(lienzo, tr));
	const char *const peor[] = {"Diagonal", "Cortina", "Circulo", "Ola", "Fluido", "Pintura", "Glitch"};
	for (int k = 0; k < 7; k++) {
		ajustar(tr, peor[k], argv[3], "PIRA GAMING");
		obs_transition_set(tr, a);
		obs_transition_start(tr, OBS_TRANSITION_MODE_MANUAL, 1000, b);
		ir_a(tr, 0.45f);
		printf("%-12s %.4f ms\n", peor[k], medir(lienzo, tr));
		obs_transition_force_stop(tr);
	}

	obs_transition_clear(tr);
	obs_enter_graphics();
	gs_texrender_destroy(lienzo);
	obs_leave_graphics();
	obs_source_release(tr);
	obs_source_release(a);
	obs_source_release(b);
	while (obs_wait_for_destroy_queue())
		;
	obs_shutdown();
	comprobar(bnum_allocs() == 0, "general", "sin fugas de memoria");
	printf("%d animaciones, %d errores\n", (int)n, errores);
	return errores || n != 10;
}
