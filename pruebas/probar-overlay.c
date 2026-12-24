/* Prueba NeoFX Overlay (Marco, Banner, Fondos y Carteles) en el libobs instalado, sin abrir OBS.
 * Uso, desde <OBS>/bin/64bit: probar-overlay <dll> <carpeta data> <imagen> <carpeta salida> */
#include <obs.h>
#include <sys/stat.h>
#include <util/platform.h>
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
/* gs_texture_get_width solo responde dentro del contexto gráfico. */
static uint32_t foto_w, foto_h;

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
	return foto_w;
}

static uint32_t foto_cy(void *p)
{
	(void)p;
	return foto_h;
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


/* Dibuja la fuente a su tamaño (reducida si no cabe) sobre transparente y devuelve los píxeles RGBA. */
static uint8_t px[CX * CY * 4];

static void capturar(obs_source_t *f, const char *ruta)
{
	obs_enter_graphics();
	gs_texrender_t *tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_stagesurf_t *st = gs_stagesurface_create(CX, CY, GS_RGBA);
	struct vec4 nada;
	vec4_zero(&nada);
	const float w = (float)obs_source_get_width(f), h = (float)obs_source_get_height(f);
	const float k = w > CX || h > CY ? (CX / w < CY / h ? CX / w : CY / h) : 1.0f;
	memset(px, 0, sizeof(px));
	if (gs_texrender_begin(tr, CX, CY)) {
		gs_clear(GS_CLEAR_COLOR, &nada, 0.0f, 0);
		gs_ortho(0.0f, CX, 0.0f, CY, -100.0f, 100.0f);
		gs_matrix_push();
		gs_matrix_scale3f(k, k, 1.0f);
		obs_source_video_render(f);
		gs_matrix_pop();
		gs_texrender_end(tr);
		gs_stage_texture(st, gs_texrender_get_texture(tr));
		uint8_t *datos;
		uint32_t paso;
		if (gs_stagesurface_map(st, &datos, &paso)) {
			for (int y = 0; y < CY; y++)
				memcpy(px + (size_t)y * CX * 4, datos + (size_t)y * paso, CX * 4);
			gs_stagesurface_unmap(st);
		}
	}
	gs_stagesurface_destroy(st);
	gs_texrender_destroy(tr);
	obs_leave_graphics();

	/* Para mirarla: sobre gris, en BMP. */
	FILE *a = fopen(ruta, "wb");
	if (!a)
		return;
	BITMAPINFOHEADER ih = {sizeof(ih), CX, -CY, 1, 24, BI_RGB, CX * CY * 3, 0, 0, 0, 0};
	BITMAPFILEHEADER fh = {0x4D42, sizeof(fh) + sizeof(ih) + CX * CY * 3, 0, 0, sizeof(fh) + sizeof(ih)};
	fwrite(&fh, sizeof(fh), 1, a);
	fwrite(&ih, sizeof(ih), 1, a);
	for (int i = 0; i < CX * CY; i++) {
		const uint8_t *p = px + (size_t)i * 4;
		const uint8_t c[3] = {p[2], p[1], p[0]};
		for (int n = 0; n < 3; n++) {
			const int v = c[n] + 90 * (255 - p[3]) / 255;
			fputc(v > 255 ? 255 : v, a);
		}
	}
	fclose(a);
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
		{
		gs_texrender_reset(tr);
		if (gs_texrender_begin(tr, CX, CY)) {
			gs_ortho(0.0f, CX, 0.0f, CY, -100.0f, 100.0f);
			obs_source_video_render(s);
			gs_texrender_end(tr);
		}
	}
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

static double coste(obs_source_t *s)
{
	obs_enter_graphics();
	gs_texrender_t *tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	const double ms = medir(tr, s);
	gs_texrender_destroy(tr);
	obs_leave_graphics();
	return ms;
}

static const uint8_t *en(int x, int y)
{
	return px + ((size_t)y * CX + x) * 4;
}


static void comprobar(bool bien, const char *que)
{
	printf("%s  %s\n", bien ? "ok   " : "FALLO", que);
	errores += !bien;
}

static void poner(obs_source_t *s, const char *clave, long long v)
{
	obs_data_t *a = obs_data_create();
	obs_data_set_int(a, clave, v);
	obs_source_update(s, a);
	obs_data_release(a);
	esperar_fotogramas(3);
}

int main(int argc, char **argv)
{
	if (argc != 5)
		return 2;
	setvbuf(stdout, NULL, _IONBF, 0);
	base_set_log_handler(registro, NULL);
	/* libobs busca sus DLL junto al ejecutable; aquí hay que señalarle la carpeta de OBS. */
	wchar_t carpeta[MAX_PATH];
	GetCurrentDirectoryW(MAX_PATH, carpeta);
	AddDllDirectory(carpeta);
	struct obs_video_info ovi = {.graphics_module = "libobs-d3d11", .fps_num = 60, .fps_den = 1,
				     .base_width = CX, .base_height = CY, .output_width = CX, .output_height = CY,
				     .output_format = VIDEO_FORMAT_NV12, .colorspace = VIDEO_CS_709,
				     .range = VIDEO_RANGE_PARTIAL, .scale_type = OBS_SCALE_BILINEAR};
	if (!obs_startup("es-ES", argv[4], NULL) || obs_reset_video(&ovi) != OBS_VIDEO_SUCCESS) {
		printf("FALLO: no arranca libobs\n");
		return 1;
	}
	obs_register_source(&info_foto);
	/* El banner usa las fuentes de texto e imagen de OBS. */
	if (!cargar("../../core/obs-text/obs-text.dll", "../../core/obs-text/data") ||
	    !cargar("../../core/image-source/image-source.dll", "../../core/image-source/data") ||
	    !cargar(argv[1], argv[2])) {
		printf("FALLO: no cargan los módulos\n");
		return 1;
	}
	obs_enter_graphics();
	foto = gs_texture_create_from_file(argv[3]);
	foto_w = gs_texture_get_width(foto);
	foto_h = gs_texture_get_height(foto);
	obs_leave_graphics();
	obs_source_t *imagen = obs_source_create("foto", "imagen", NULL, NULL);
	obs_source_t *marco = obs_source_create("neofx_marco", "marco", NULL, NULL);
	if (!foto || !imagen || !marco) {
		printf("FALLO: no se crea la imagen o el marco\n");
		return 1;
	}
	char ruta[MAX_PATH];
	obs_set_output_source(0, imagen);
	obs_source_filter_add(imagen, marco);
	esperar_fotogramas(3);

	const uint32_t W = foto_w, H = foto_h, lado = W < H ? W : H;
	snprintf(ruta, sizeof(ruta), "%s/marco-suave.bmp", argv[4]);
	capturar(imagen, ruta);
	comprobar(obs_source_get_width(imagen) > W && obs_source_get_height(imagen) > H,
		  "con borde y brillo, el resultado es mayor que la cámara");

	poner(marco, "forma", 1);
	snprintf(ruta, sizeof(ruta), "%s/marco-circulo.bmp", argv[4]);
	capturar(imagen, ruta);
	comprobar(obs_source_get_width(imagen) == obs_source_get_height(imagen), "el círculo sale cuadrado");

	poner(marco, "borde", 0);
	poner(marco, "brillo", 0);
	poner(marco, "sombra", 0);
	capturar(imagen, ruta);
	comprobar(obs_source_get_width(imagen) == lado, "sin adornos, mide lo que el lado corto de la cámara");
	comprobar(en(3, 3)[3] == 0, "la esquina del círculo es transparente");
	comprobar(en(lado / 2, lado / 2)[3] == 255, "el centro es opaco");

	poner(marco, "borde", 40);
	poner(marco, "color1", 0xFF0000FF); /* rojo */
	poner(marco, "color2", 0xFF0000FF);
	capturar(imagen, ruta);
	/* Con el borde ya no cabe en el lienzo y se dibuja reducido. */
	const uint32_t total = obs_source_get_width(imagen);
	const float k = total > CY ? (float)CY / total : 1.0f;
	const uint8_t *b = en((int)(total * k / 2), 8);
	comprobar(b[0] > 240 && b[1] < 20 && b[2] < 20 && b[3] == 255, "el borde sale del color elegido");

	/* Cada animación tiene que cambiar el borde o el brillo con el tiempo. */
	poner(marco, "forma", 0);
	poner(marco, "borde", 8);
	poner(marco, "brillo", 30);
	poner(marco, "sombra", 30);
	poner(marco, "color2", 0xFFFF0000);
	const char *const animaciones[] = {"ninguna", "giro", "destello", "respira"};
	static uint8_t antes[sizeof(px)];
	for (int i = 0; i < 4; i++) {
		poner(marco, "animacion", i);
		capturar(imagen, ruta);
		memcpy(antes, px, sizeof(px));
		esperar_fotogramas(45);
		capturar(imagen, ruta);
		const bool cambia = memcmp(antes, px, sizeof(px)) != 0;
		printf("       %s: %.4f ms por fotograma\n", animaciones[i], coste(imagen));
		comprobar(cambia == (i != 0), i ? "la animación se mueve" : "sin animación no cambia nada");
	}

	obs_source_filter_remove(imagen, marco);
	obs_source_release(marco);

	obs_source_t *banner = obs_source_create("neofx_banner", "banner", NULL, NULL);
	obs_set_output_source(0, banner);
	esperar_fotogramas(90);
	snprintf(ruta, sizeof(ruta), "%s/banner.bmp", argv[4]);
	capturar(banner, ruta);
	comprobar(en(3, 55)[3] == 255 && en(60, 55)[3] > 0, "el banner se dibuja, con su barra");
	poner(banner, "opacidad", 0);
	poner(banner, "opacidad_barra", 0);
	esperar_fotogramas(60);
	capturar(banner, ruta);
	comprobar(en(3, 55)[3] == 0, "con fondo y barra a 0 no queda la barra");

	obs_source_t *fondo = obs_source_create("neofx_fondo", "fondo", NULL, NULL);
	obs_set_output_source(0, fondo);
	const char *const fondos[] = {"degradado", "ondas", "particulas", "cuadricula", "hexagonos",
				      "aurora", "niebla", "circuito", "tramado"};
	static uint8_t previo[sizeof(px)];
	for (int i = 0; i < 9; i++) {
		obs_data_t *a = obs_data_create();
		obs_data_set_string(a, "estilo", fondos[i]);
		obs_source_update(fondo, a);
		obs_data_release(a);
		esperar_fotogramas(30);
		snprintf(ruta, sizeof(ruta), "%s/fondo-%s.bmp", argv[4], fondos[i]);
		capturar(fondo, ruta);
		memcpy(previo, px, sizeof(px));
		bool liso = true;
		for (size_t n = 4; n < sizeof(px) && liso; n += 4 * 977)
			liso = abs(px[n] - px[0]) < 4;
		comprobar(!liso && en(5, 5)[3] == 255, "el fondo dibuja algo y es opaco");
		esperar_fotogramas(45);
		capturar(fondo, ruta);
		comprobar(memcmp(previo, px, sizeof(px)) != 0, "el fondo se mueve");
		printf("       %s: %.4f ms por fotograma\n", fondos[i], coste(fondo));
	}
	/* El botón de Herramientas: tres escenas con fuentes normales, sin repetirlas si ya existen. */
	int (*crear)(int) = (int (*)(int))GetProcAddress(GetModuleHandleA("neofx-overlay.dll"), "neofx_crear_carteles");
	/* Como hace OBS: pide la ruta y la libera. Si no fuera una copia, aquí se cerraría. */
	int iconos = 0;
	for (int i = 0; i < 3; i++) {
		const char *icono = obs_source_get_dark_icon("neofx_fondo");
		iconos += icono && os_file_exists(icono);
		bfree((void *)icono);
	}
	comprobar(iconos == 3, "las fuentes traen su icono");
	comprobar(crear && crear(1) == 1, "crea solo el cartel pedido");
	comprobar(crear && crear(-1) == 2, "completa los otros dos");
	comprobar(crear && crear(-1) == 0, "no los repite");
	obs_source_t *inicio = obs_get_source_by_name("NeoFX - Inicio");
	obs_scene_t *escena = inicio ? obs_scene_from_source(inicio) : NULL;
	const char *const piezas[] = {"Fondo · Inicio", "Logo · Inicio", "Título · Inicio", "Frase · Inicio",
				      "Cuenta atrás · Inicio"};
	int hay = 0;
	for (int i = 0; i < 5; i++)
		hay += escena && obs_scene_find_source(escena, piezas[i]) != NULL;
	comprobar(hay == 5, "la escena de inicio tiene sus cinco fuentes");
	obs_set_output_source(0, inicio);
	esperar_fotogramas(30);
	snprintf(ruta, sizeof(ruta), "%s/cartel-inicio.bmp", argv[4]);
	capturar(inicio, ruta);
	comprobar(en(5, 5)[3] == 255, "el fondo llena el lienzo");
	memcpy(previo, px, sizeof(px));
	obs_source_t *cuenta = obs_get_source_by_name("Cuenta atrás · Inicio");
	const uint32_t ancho_cuenta = cuenta ? obs_source_get_width(cuenta) : 0;
	comprobar(ancho_cuenta > 100, "la cuenta atrás se dibuja");
	obs_source_release(cuenta);
	obs_data_t *quieto = obs_data_create();
	obs_data_set_int(quieto, "velocidad", 0);
	obs_source_t *fondo_inicio = obs_get_source_by_name("Fondo · Inicio");
	obs_source_update(fondo_inicio, quieto);
	obs_data_release(quieto);
	obs_source_release(fondo_inicio);
	esperar_fotogramas(10);
	capturar(inicio, ruta);
	memcpy(previo, px, sizeof(px));
	esperar_fotogramas(75);
	capturar(inicio, ruta);
	comprobar(memcmp(previo, px, sizeof(px)) != 0, "la cuenta atrás avanza");

	obs_set_output_source(0, NULL);
	obs_source_release(inicio);
	/* Las escenas y sus fuentes se quitan antes de cerrar, para que no cuenten como fugas. */
	const char *const escenas[] = {"NeoFX - Inicio", "NeoFX - Pausa", "NeoFX - Fin"};
	for (int i = 0; i < 3; i++) {
		obs_source_t *e = obs_get_source_by_name(escenas[i]);
		if (e)
			obs_source_remove(e);
		obs_source_release(e);
	}
	obs_source_release(fondo);
	obs_source_release(banner);
	obs_source_release(imagen);
	obs_enter_graphics();
	gs_texture_destroy(foto);
	obs_leave_graphics();
	obs_shutdown();
	printf("%d errores, %ld fugas\n", errores, bnum_allocs());
	return errores || bnum_allocs() ? 1 : 0;
}
