/* Prueba los modos de escena en el libobs instalado, con una escena de mentira.
 * Uso, desde <OBS>/bin/64bit: probar-escenas <dll> <carpeta data> <imagen> <carpeta salida>
 * No abre OBS ni lee su configuración. */
#include <obs.h>
#include "../neofx-escenas/telon.h"
#include <sys/stat.h>
#include <util/platform.h>
#include <math.h>
#include <stdio.h>
#include <windows.h>

#define CX 1920
#define CY 1080

static int errores;

static void registro(int nivel, const char *msg, va_list args, void *p)
{
	(void)p;
	if (strstr(msg, "with no callbacks")) /* aqui no hay interfaz de OBS */
		return;
	if (nivel <= LOG_WARNING) {
		vprintf(msg, args);
		printf("\n");
		errores += nivel <= LOG_ERROR;
	}
}

static void comprobar(bool bien, const char *que)
{
	printf("%-6s %s\n", bien ? "ok" : "FALLO", que);
	errores += !bien;
}

/* ---------- Fuentes de prueba: un color liso, o la foto si el color es 0 ---------- */

static gs_texture_t *foto;

struct lamina {
	uint32_t color, cx, cy;
};

static const char *lamina_nombre(void *p)
{
	(void)p;
	return "lamina";
}

static void *lamina_crear(obs_data_t *a, obs_source_t *s)
{
	(void)s;
	struct lamina *l = bzalloc(sizeof(*l));
	l->color = (uint32_t)obs_data_get_int(a, "color");
	l->cx = (uint32_t)obs_data_get_int(a, "cx");
	l->cy = (uint32_t)obs_data_get_int(a, "cy");
	return l;
}

static void lamina_destruir(void *p)
{
	bfree(p);
}

static uint32_t lamina_cx(void *p)
{
	return ((struct lamina *)p)->cx;
}

static uint32_t lamina_cy(void *p)
{
	return ((struct lamina *)p)->cy;
}

static void lamina_dibujar(void *p, gs_effect_t *e)
{
	struct lamina *l = p;
	struct vec4 c;
	if (!l->color) {
		e = obs_get_base_effect(OBS_EFFECT_DEFAULT);
		gs_effect_set_texture(gs_effect_get_param_by_name(e, "image"), foto);
		while (gs_effect_loop(e, "Draw"))
			gs_draw_sprite(foto, 0, l->cx, l->cy);
		return;
	}
	e = obs_get_base_effect(OBS_EFFECT_SOLID);
	vec4_from_rgba(&c, l->color);
	gs_effect_set_vec4(gs_effect_get_param_by_name(e, "color"), &c);
	while (gs_effect_loop(e, "Solid"))
		gs_draw_sprite(NULL, 0, l->cx, l->cy);
}

static struct obs_source_info info_lamina = {
	.id = "lamina",
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW,
	.get_name = lamina_nombre,
	.create = lamina_crear,
	.destroy = lamina_destruir,
	.get_width = lamina_cx,
	.get_height = lamina_cy,
	.video_render = lamina_dibujar,
};

static obs_source_t *crear_lamina(const char *nombre, uint32_t color, int cx, int cy)
{
	obs_data_t *a = obs_data_create();
	obs_data_set_int(a, "color", color);
	obs_data_set_int(a, "cx", cx);
	obs_data_set_int(a, "cy", cy);
	obs_source_t *s = obs_source_create("lamina", nombre, a, NULL);
	obs_data_release(a);
	return s;
}

/* ---------- Utilidades ---------- */

static bool fotogramas(uint32_t n)
{
	const uint32_t meta = obs_get_total_frames() + n;
	for (int i = 0; i < 10000 && obs_get_total_frames() < meta; i++)
		Sleep(1);
	return obs_get_total_frames() >= meta;
}

static const char *nombre_escena = "escena"; /* la que se mira: "escena" (Game) o "lol" */

static obs_source_t *escena_actual(void)
{
	return obs_get_source_by_name(nombre_escena);
}

/* La escena conserva su referencia, así que el puntero sigue vivo durante la prueba. */
static obs_sceneitem_t *item(const char *nombre)
{
	obs_source_t *e = escena_actual();
	obs_sceneitem_t *i = obs_scene_find_source(obs_scene_from_source(e), nombre);
	obs_source_release(e);
	return i;
}

/* Rectángulo visible: izquierda, arriba, ancho, alto. */
static struct vec4 rect(const char *nombre)
{
	obs_sceneitem_t *i = item(nombre);
	obs_source_t *s = obs_sceneitem_get_source(i);
	struct obs_sceneitem_crop r;
	struct matrix4 m;
	struct vec4 v;
	obs_sceneitem_get_crop(i, &r);
	obs_sceneitem_get_draw_transform(i, &m);
	const float w = (float)((int)obs_source_get_width(s) - r.left - r.right);
	const float h = (float)((int)obs_source_get_height(s) - r.top - r.bottom);
	const float x1 = m.t.x + m.x.x * w, y1 = m.t.y + m.y.y * h;
	vec4_set(&v, fminf(m.t.x, x1), fminf(m.t.y, y1), fabsf(x1 - m.t.x), fabsf(y1 - m.t.y));
	return v;
}

/* Centro de lo que se ve de la fuente, aunque este girada o en espejo. */
static struct vec2 centro(const char *nombre)
{
	obs_sceneitem_t *i = item(nombre);
	obs_source_t *s = obs_sceneitem_get_source(i);
	struct obs_sceneitem_crop r;
	struct matrix4 m;
	obs_sceneitem_get_crop(i, &r);
	obs_sceneitem_get_draw_transform(i, &m);
	const float w = (float)((int)obs_source_get_width(s) - r.left - r.right);
	const float h = (float)((int)obs_source_get_height(s) - r.top - r.bottom);
	struct vec2 c;
	vec2_set(&c, m.t.x + (m.x.x * w + m.y.x * h) * 0.5f, m.t.y + (m.x.y * w + m.y.y * h) * 0.5f);
	return c;
}

static bool cerca(struct vec4 v, float x, float y, float w, float h)
{
	const bool bien = fabsf(v.x - x) < 1.0f && fabsf(v.y - y) < 1.0f && fabsf(v.z - w) < 1.0f && fabsf(v.w - h) < 1.0f;
	if (!bien)
		printf("       es %.1f,%.1f %.1fx%.1f; debe ser %.1f,%.1f %.1fx%.1f\n", v.x, v.y, v.z, v.w, x, y, w, h);
	return bien;
}

static const char *const NOMBRES[] = {"captura", "webcam", "chat", "alerta"};
#define N_FUENTES 4

struct estado {
	struct obs_transform_info info[N_FUENTES];
	struct obs_sceneitem_crop recorte[N_FUENTES];
	bool visible[N_FUENTES];
	int orden[N_FUENTES];
};

static struct estado leer_estado(void)
{
	struct estado e;
	memset(&e, 0, sizeof(e));
	for (int k = 0; k < N_FUENTES; k++) {
		obs_sceneitem_t *i = item(NOMBRES[k]);
		obs_sceneitem_get_info2(i, &e.info[k]);
		obs_sceneitem_get_crop(i, &e.recorte[k]);
		e.visible[k] = obs_sceneitem_visible(i);
		e.orden[k] = obs_sceneitem_get_order_position(i);
	}
	return e;
}

static bool mismo_numero(float a, float b)
{
	return fabsf(a - b) < 0.01f;
}

static bool mismo_estado(const struct estado *a, const struct estado *b)
{
	bool bien = true;
	for (int k = 0; k < N_FUENTES; k++) {
		const struct obs_transform_info *x = &a->info[k], *y = &b->info[k];
		bien &= mismo_numero(x->pos.x, y->pos.x) && mismo_numero(x->pos.y, y->pos.y) &&
			fabsf(x->scale.x - y->scale.x) < 0.0001f && fabsf(x->scale.y - y->scale.y) < 0.0001f &&
			mismo_numero(x->rot, y->rot) && x->alignment == y->alignment &&
			x->bounds_type == y->bounds_type && x->bounds_alignment == y->bounds_alignment &&
			mismo_numero(x->bounds.x, y->bounds.x) && mismo_numero(x->bounds.y, y->bounds.y) &&
			x->crop_to_bounds == y->crop_to_bounds && a->visible[k] == b->visible[k] &&
			a->orden[k] == b->orden[k] && !memcmp(&a->recorte[k], &b->recorte[k], sizeof(a->recorte[k]));
	}
	return bien;
}

static const struct telon *telon(void)
{
	obs_sceneitem_t *i = item("NeoFX: fondo");
	return i ? obs_obj_get_data(obs_sceneitem_get_source(i)) : NULL;
}

/* La copia de la captura viaja o el marco se esta dibujando. */
static bool animando(void)
{
	static float antes;
	const struct telon *t = telon();
	const float trazo = t ? t->trazo : 0.0f;
	const bool si = (t && t->vuelo) || trazo != antes;
	antes = trazo;
	return si;
}

/* Espera a que nada se mueva durante 8 fotogramas. */
static bool esperar_quieto(void)
{
	struct estado antes = leer_estado();
	for (int i = 0, iguales = 0; i < 300; i++) {
		if (!fotogramas(1))
			return false;
		const struct estado ahora = leer_estado();
		iguales = mismo_estado(&antes, &ahora) && !animando() ? iguales + 1 : 0;
		if (iguales == 8)
			return true;
		antes = ahora;
	}
	return false;
}

/* Espera a que la webcam empiece a moverse. */
static bool esperar_movimiento(void)
{
	const struct vec4 v = rect("webcam");
	for (int i = 0; i < 300; i++) {
		const struct vec4 a = rect("webcam");
		if (fabsf(a.x - v.x) + fabsf(a.z - v.z) > 20.0f)
			return true;
		fotogramas(1);
	}
	return false;
}

static obs_source_t *webcam(void)
{
	return obs_get_source_by_name("webcam");
}

static obs_source_t *filtro(const char *nombre)
{
	obs_source_t *w = webcam();
	obs_source_t *f = obs_source_get_filter_by_name(w, nombre);
	obs_source_release(w);
	return f;
}

static void encender(const char *nombre, bool si)
{
	obs_source_t *f = filtro(nombre);
	obs_source_set_enabled(f, si);
	obs_source_release(f);
}

static bool encendido(const char *nombre)
{
	obs_source_t *f = filtro(nombre);
	const bool si = obs_source_enabled(f);
	obs_source_release(f);
	return si;
}

static bool pulsar(const char *nombre, const char *boton)
{
	obs_source_t *f = filtro(nombre);
	obs_properties_t *props = obs_source_properties(f);
	obs_property_t *p = obs_properties_get(props, boton);
	if (p)
		obs_property_button_clicked(p, f);
	obs_properties_destroy(props);
	obs_source_release(f);
	return p && fotogramas(3);
}

static void ajustar(const char *nombre, const char *modo, bool con_chat)
{
	obs_source_t *f = filtro(nombre), *c = obs_get_source_by_name("captura"), *h = obs_get_source_by_name("chat");
	obs_data_t *a = obs_data_create();
	obs_data_set_string(a, "modo", modo);
	obs_data_set_string(a, "captura", obs_source_get_uuid(c));
	obs_data_set_string(a, "frente", con_chat ? obs_source_get_uuid(h) : "");
	obs_source_update(f, a);
	obs_data_release(a);
	obs_source_release(h);
	obs_source_release(c);
	obs_source_release(f);
}

static void crear_filtro(const char *nombre, const char *modo, bool con_chat)
{
	obs_source_t *w = webcam();
	obs_source_t *f = obs_source_create_private("neofx_modo", nombre, NULL);
	obs_source_set_enabled(f, false);
	obs_source_filter_add(w, f);
	obs_source_release(f);
	obs_source_release(w);
	ajustar(nombre, modo, con_chat);
	fotogramas(3);
}

static bool hay_telon(void)
{
	return item("NeoFX: fondo") != NULL;
}

static int capa(const char *nombre)
{
	return obs_sceneitem_get_order_position(item(nombre));
}

/* Ultima imagen que tomo fotografiar(). */
static uint8_t imagen[CY][CX * 4];

static const uint8_t *pixel(int x, int y)
{
	return &imagen[y][x * 4];
}

static bool iguales(const uint8_t *a, const uint8_t *b)
{
	return abs(a[0] - b[0]) < 4 && abs(a[1] - b[1]) < 4 && abs(a[2] - b[2]) < 4;
}

/* Cada bloque de la zona es de un solo color, y no todos son iguales. */
static int bloque = 24;

static bool pixelada(int x0, int y0, int x1, int y1)
{
	const int b = bloque, m = b / 2;
	bool lisos = true, variada = false;
	x0 = (x0 + b - 1) / b * b;
	y0 = (y0 + b - 1) / b * b;
	for (int y = y0; y + b <= y1; y += b)
		for (int x = x0; x + b <= x1; x += b) {
			const uint8_t *c = pixel(x + m, y + m);
			lisos &= iguales(c, pixel(x + 1, y + 1)) && iguales(c, pixel(x + b - 2, y + b - 2)) &&
				 iguales(c, pixel(x + b - 2, y + 1));
			variada |= !iguales(c, pixel(x0 + m, y0 + m));
		}
	return lisos && variada;
}

static bool es_verde(const uint8_t *p) /* el chat: RGB 80,160,80; la imagen esta en BGR */
{
	return abs(p[0] - 80) < 8 && abs(p[1] - 160) < 8 && abs(p[2] - 80) < 8;
}

static void poner_fondo_colores(const char *nombre, bool si)
{
	obs_source_t *f = filtro(nombre);
	obs_data_t *a = obs_data_create();
	obs_data_set_string(a, "fondo", si ? "colores" : "captura");
	obs_data_set_int(a, "color1", 0xFF0000FF);
	obs_data_set_int(a, "color2", 0xFFFF0000);
	obs_data_set_int(a, "color_marco", 0xFF00FFFF);
	obs_data_set_bool(a, "marco", si);
	obs_source_update(f, a);
	obs_data_release(a);
	obs_source_release(f);
	fotogramas(3);
}

static void fotografiar(const char *carpeta, const char *nombre)
{
	char ruta[MAX_PATH] = "NUL"; /* sin nombre: solo se queda en memoria */
	if (nombre)
		snprintf(ruta, sizeof(ruta), "%s/%s.bmp", carpeta, nombre);
	obs_source_t *e = escena_actual();
	obs_enter_graphics();
	gs_texrender_t *tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_stagesurf_t *st = gs_stagesurface_create(CX, CY, GS_RGBA);
	struct vec4 negro;
	vec4_zero(&negro);
	if (gs_texrender_begin(tr, CX, CY)) {
		gs_clear(GS_CLEAR_COLOR, &negro, 0.0f, 0);
		gs_ortho(0.0f, CX, 0.0f, CY, -100.0f, 100.0f);
		obs_source_video_render(e);
		gs_texrender_end(tr);
	}
	gs_stage_texture(st, gs_texrender_get_texture(tr));
	uint8_t *px = NULL;
	uint32_t ancho = 0;
	FILE *f = fopen(ruta, "wb");
	if (f && gs_stagesurface_map(st, &px, &ancho)) {
		BITMAPINFOHEADER ih = {sizeof(ih), CX, -CY, 1, 32, BI_RGB, CX * CY * 4, 0, 0, 0, 0};
		BITMAPFILEHEADER fh = {0x4D42, sizeof(fh) + sizeof(ih) + CX * CY * 4, 0, 0, sizeof(fh) + sizeof(ih)};
		static uint8_t fila[CX * 4];
		fwrite(&fh, sizeof(fh), 1, f);
		fwrite(&ih, sizeof(ih), 1, f);
		for (int y = 0; y < CY; y++) {
			for (int x = 0; x < CX; x++) {
				const uint8_t *p = px + y * ancho + x * 4;
				fila[x * 4] = p[2];
				fila[x * 4 + 1] = p[1];
				fila[x * 4 + 2] = p[0];
				fila[x * 4 + 3] = 255;
			}
			fwrite(fila, sizeof(fila), 1, f);
			memcpy(imagen[y], fila, sizeof(fila));
		}
		gs_stagesurface_unmap(st);
	}
	if (f)
		fclose(f);
	gs_stagesurface_destroy(st);
	gs_texrender_destroy(tr);
	obs_leave_graphics();
	obs_source_release(e);
}

static bool apuntar(void *p, obs_source_t *s)
{
	obs_source_t ***fin = p;
	*(*fin)++ = obs_source_get_ref(s);
	return true;
}

/* Suelta todas las fuentes, como al cerrar OBS o cambiar de colección. */
static void vaciar(void)
{
	obs_source_t *todas[32], **fin = todas;
	obs_set_output_source(0, NULL);
	obs_enum_scenes(apuntar, &fin);
	obs_enum_sources(apuntar, &fin);
	for (obs_source_t **s = todas; s < fin; s++)
		obs_source_remove(*s);
	for (obs_source_t **s = todas; s < fin; s++)
		obs_source_release(*s);
	while (obs_wait_for_destroy_queue())
		;
}

/* Las llama OBS al guardar y cargar la coleccion; aqui no hay interfaz que lo haga. */
typedef void (*aviso_coleccion)(obs_data_t *, bool, void *);
static aviso_coleccion al_guardar, al_precargar;

#include "copia.h"
#include "concurrencia.h"

/* Sigue un punto durante la animacion: si algo aparece de golpe, no hay valores intermedios. */
static bool cambia_poco_a_poco(const char *nombre, bool encendido_final, int x, int y)
{
	int camino[200][3], n = 0;
	encender(nombre, encendido_final);
	for (uint32_t fin = obs_get_total_frames() + 50; obs_get_total_frames() < fin && n < 200; n++) {
		fotografiar(NULL, NULL);
		for (int k = 0; k < 3; k++)
			camino[n][k] = pixel(x, y)[k];
		fotogramas(1);
	}
	int intermedios = 0;
	for (int i = 1; i < n - 1; i++) {
		int a = 0, b = 0;
		for (int k = 0; k < 3; k++) {
			a += abs(camino[i][k] - camino[0][k]);
			b += abs(camino[i][k] - camino[n - 1][k]);
		}
		intermedios += a > 12 && b > 12;
	}
	printf("       %d muestras, %d intermedias\n", n, intermedios);
	return intermedios >= 5 && esperar_quieto();
}

/* Coste en GPU de dibujar la escena entera. El telon calcula su fondo una vez por fotograma, asi que aqui se
 * le obliga a repetirlo en cada pasada: si no, saldria mas barato de lo que es. */
static double medir_escena(void)
{
	enum { VECES = 200 };
	uint64_t ticks = 0, frecuencia = 0;
	bool separado = true;
	obs_source_t *e = escena_actual();
	struct telon *t = (struct telon *)telon();
	struct vec4 negro;
	vec4_zero(&negro);
	obs_enter_graphics();
	gs_texrender_t *tr = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_timer_range_t *rango = gs_timer_range_create();
	gs_timer_t *reloj = gs_timer_create();
	gs_timer_range_begin(rango);
	gs_timer_begin(reloj);
	for (int i = 0; i < VECES; i++) {
		if (t)
			t->listo = t->copia_lista = t->sombra_lista = false;
		gs_texrender_reset(tr);
		if (gs_texrender_begin(tr, CX, CY)) {
			gs_clear(GS_CLEAR_COLOR, &negro, 0.0f, 0);
			gs_ortho(0.0f, CX, 0.0f, CY, -100.0f, 100.0f);
			obs_source_video_render(e);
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
	gs_texrender_destroy(tr);
	obs_leave_graphics();
	obs_source_release(e);
	return separado || !frecuencia ? -1.0 : ticks * 1000.0 / frecuencia / VECES;
}

static void medir_modo(const char *filtro_modo, const char *nombre)
{
	encender(filtro_modo, true);
	esperar_movimiento();
	esperar_quieto();
	printf("coste  %-12s %.4f ms\n", nombre, medir_escena());
	encender(filtro_modo, false);
	esperar_movimiento();
	esperar_quieto();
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
	obs_module_t *mod = NULL;
	if (!obs_startup("es-ES", argv[4], NULL) || obs_reset_video(&ovi) != OBS_VIDEO_SUCCESS ||
	    obs_open_module(&mod, argv[1], argv[2]) != MODULE_SUCCESS || !obs_init_module(mod)) {
		printf("FALLO: no arranca libobs o no carga el plugin\n");
		return 1;
	}
	HMODULE dll = GetModuleHandleA("neofx-escenas.dll");
	al_guardar = (aviso_coleccion)(void *)GetProcAddress(dll, "neofx_al_guardar");
	al_precargar = (aviso_coleccion)(void *)GetProcAddress(dll, "neofx_al_precargar");
	if (!al_guardar || !al_precargar) {
		printf("FALLO: el plugin no guarda su estado en la coleccion\n");
		return 1;
	}
	obs_register_source(&info_lamina);
	obs_enter_graphics();
	foto = gs_texture_create_from_file(argv[3]);
	obs_leave_graphics();

	/* Escena: captura con límite, webcam en espejo, recortada y girada; chat; alerta por encima de todo. */
	obs_scene_t *escena = obs_scene_create("escena");
	obs_source_t *fuentes[N_FUENTES] = {crear_lamina("captura", 0, 2560, 1440),
					    crear_lamina("webcam", 0xFF3C8CE6, 1280, 720),
					    crear_lamina("chat", 0xFF50A050, 400, 600),
					    crear_lamina("alerta", 0xFF2828DC, 500, 120)};
	for (int k = 0; k < N_FUENTES; k++)
		obs_scene_add(escena, fuentes[k]);
	struct obs_transform_info info = {.scale = {{{1, 1}}}, .alignment = 5, .bounds_type = OBS_BOUNDS_SCALE_INNER,
					  .bounds = {{{CX, CY}}}};
	obs_sceneitem_set_info2(item("captura"), &info);
	info = (struct obs_transform_info){.pos = {{{1600, 850}}}, .scale = {{{-0.4f, 0.4f}}}, .rot = 8.0f,
					   .alignment = OBS_ALIGN_CENTER};
	struct obs_sceneitem_crop recorte = {.left = 80, .right = 80, .top = 45, .bottom = 45};
	obs_sceneitem_set_crop(item("webcam"), &recorte);
	obs_sceneitem_set_info2(item("webcam"), &info);
	struct vec2 pos;
	vec2_set(&pos, 20, 40);
	obs_sceneitem_set_pos(item("chat"), &pos);
	struct obs_sceneitem_crop recorte_chat = {.left = 300};
	obs_sceneitem_set_crop(item("chat"), &recorte_chat);
	obs_sceneitem_set_order_position(item("chat"), 1);
	vec2_set(&pos, 710, 60);
	obs_sceneitem_set_pos(item("alerta"), &pos);
	obs_set_output_source(0, obs_scene_get_source(escena));
	for (int k = 0; k < N_FUENTES; k++)
		obs_source_release(fuentes[k]);
	obs_scene_release(escena);
	fotogramas(3);

	const struct estado A = leer_estado();
	struct estado e;
	fotografiar(argv[4], "20-inicial");
	crear_filtro("F charlar", "charlar", false);
	crear_filtro("F reaccionar", "reaccionar", true);
	e = leer_estado();
	comprobar(mismo_estado(&A, &e), "anadir los filtros apagados no mueve nada");

	encender("F charlar", true);
	comprobar(esperar_movimiento() && esperar_quieto(), "Charlar: se anima y se detiene");
	comprobar(cerca(rect("webcam"), 192, 108, 1536, 864), "Charlar: camara centrada a 4/5");
	comprobar(cerca(rect("captura"), 0, 0, 1920, 1080), "Charlar: la captura no se mueve");
	comprobar(capa("captura") == 0 && capa("chat") == 1 && capa("NeoFX: fondo") == 2 && capa("webcam") == 3 && capa("alerta") == 4,
		  "Charlar: el fondo va justo debajo de la camara y la alerta sigue encima");
	e = leer_estado();
	comprobar(e.info[1].scale.x < 0, "Charlar: la camara sigue en espejo");
	fotografiar(argv[4], "21-charlar");
	comprobar(pixelada(1776, 120, 1920, 960), "Charlar: la captura se ve pixelada");
	comprobar(es_verde(pixel(60, 300)) && !es_verde(pixel(156, 300)), "Charlar: el chat de debajo tambien, con su recorte");

	encender("F charlar", false);
	comprobar(esperar_movimiento() && esperar_quieto(), "Charlar: vuelve");
	e = leer_estado();
	comprobar(mismo_estado(&A, &e), "Charlar: todo queda exactamente como estaba");
	comprobar(!hay_telon(), "Charlar: el fondo desaparece");

	ajustar("F charlar", "charlar", true);
	fotogramas(3);
	encender("F charlar", true);
	esperar_movimiento();
	esperar_quieto();
	comprobar(capa("captura") == 0 && capa("NeoFX: fondo") == 1 && capa("webcam") == 2 && capa("chat") == 3 && capa("alerta") == 4,
		  "Charlar con chat: pasa al frente, justo sobre la camara");
	fotografiar(argv[4], "23-charlar-chat");
	ajustar("F charlar", "charlar", false);
	fotogramas(3);
	esperar_quieto();
	comprobar(capa("chat") == 1 && capa("NeoFX: fondo") == 2, "Charlar: al desmarcar el chat vuelve detras");
	ajustar("F charlar", "charlar", true);
	encender("F charlar", false);
	esperar_movimiento();
	esperar_quieto();
	e = leer_estado();
	comprobar(mismo_estado(&A, &e) && !hay_telon(), "Charlar con chat: las capas vuelven a su orden");

	encender("F reaccionar", true);
	comprobar(esperar_movimiento() && esperar_quieto(), "Reaccionar: se anima y se detiene");
	comprobar(cerca(rect("captura"), 32.4f, 148.7f, 1391.4f, 782.7f), "Reaccionar: captura a 3/4 a la izquierda");
	comprobar(cerca(rect("webcam"), 1456.2f, 688.7f, 431.4f, 242.7f), "Reaccionar: camara a la derecha, alineada abajo");
	comprobar(cerca(rect("chat"), 20, 40, 100, 600), "Reaccionar: la fuente anadida espera en su sitio");
	fotografiar(argv[4], "22-reaccionar");
	comprobar(capa("NeoFX: fondo") == 0 && capa("chat") > capa("webcam") && capa("chat") < capa("alerta"),
		  "Reaccionar: fondo detras de todo y chat al frente");
	comprobar(pixelada(1464, 144, 1920, 672), "Reaccionar: el fondo es lo de detras, pixelado");
	poner_fondo_colores("F reaccionar", true);
	esperar_quieto();
	fotografiar(argv[4], "24-reaccionar-colores");
	comprobar(pixel(1700, 4)[2] > 240 && pixel(1700, 4)[0] < 30 && pixel(1700, 1075)[0] > 240 && pixel(1700, 1075)[2] < 30,
		  "Reaccionar: fondo de dos colores");
	/* Bajo la camara (acaba en y=931) frente a un punto de la misma fila ya fuera de la sombra. */
	const uint8_t *bajo = pixel(1670, 938), *lejos = pixel(1917, 938);
	const int con_sombra = bajo[0] + bajo[1] + bajo[2], sin_sombra = lejos[0] + lejos[1] + lejos[2];
	obs_source_t *w_sombra = webcam();
	struct lamina *lam = obs_obj_get_data(w_sombra);
	const uint32_t color_camara = lam->color;
	lam->color &= 0x00FFFFFF; /* camara del todo transparente: no debe quedar una sombra flotando */
	fotogramas(3);
	fotografiar(NULL, NULL);
	const int transparente = bajo[0] + bajo[1] + bajo[2], fila = lejos[0] + lejos[1] + lejos[2];
	lam->color = color_camara;
	obs_source_release(w_sombra);
	fotogramas(3);
	fotografiar(argv[4], "31-sombra-camara");
	printf("       con sombra %d de %d; camara transparente %d de %d\n", con_sombra, sin_sombra, transparente, fila);
	comprobar(con_sombra < sin_sombra * 85 / 100, "sombra de la camara: se nota alrededor");
	comprobar(abs(transparente - fila) < 12, "sombra de la camara: sigue la silueta, no el rectangulo");

	const uint8_t *b = pixel(1427, 540);
	comprobar(b[0] < 30 && b[1] > 225 && b[2] > 225, "Reaccionar: marco del color elegido");
	poner_fondo_colores("F reaccionar", false);
	esperar_quieto();

	/* Sin elegir ninguna, el chat (entre la captura y la camara) debe quedar tapado. */
	ajustar("F reaccionar", "reaccionar", false);
	fotogramas(3);
	esperar_quieto();
	fotografiar(argv[4], "25-reaccionar-sin-chat");
	comprobar(capa("chat") < capa("NeoFX: fondo") && capa("NeoFX: fondo") < capa("captura") && capa("captura") < capa("webcam"),
		  "Reaccionar sin chat: queda detras del fondo");
	comprobar(!es_verde(pixel(60, 300)) && iguales(pixel(2, 60), pixel(21, 60)) && es_verde(pixel(60, 60)),
		  "Reaccionar sin chat: forma parte del fondo, pixelado");
	b = pixel(1427, 540);
	comprobar(!(b[0] < 30 && b[1] > 225 && b[2] > 225), "Reaccionar: el marco se puede quitar");
	ajustar("F reaccionar", "reaccionar", true);
	fotogramas(3);
	esperar_quieto();
	comprobar(capa("chat") > capa("webcam"), "Reaccionar: al elegirlo vuelve al frente");

	/* Los tres tamanos de pixelado. En cada uno, los bloques del siguiente no deben salir lisos. */
	const char *const tamanos[] = {"fino", "grueso", "medio"};
	const int lados[] = {12, 48, 24};
	for (int i = 0; i < 3; i++) {
		char nombre[40];
		obs_source_t *f_pixel = filtro("F reaccionar");
		obs_data_t *p = obs_data_create();
		obs_data_set_string(p, "pixelado", tamanos[i]);
		obs_source_update(f_pixel, p);
		obs_data_release(p);
		obs_source_release(f_pixel);
		fotogramas(3);
		esperar_quieto();
		snprintf(nombre, sizeof(nombre), "32-pixelado-%s", tamanos[i]);
		fotografiar(argv[4], nombre);
		bloque = lados[i];
		const bool bien = pixelada(1464, 144, 1920, 660);
		bloque = lados[i] * 2;
		const bool mayor = pixelada(1464, 144, 1920, 660);
		bloque = 24;
		comprobar(bien && !mayor, tamanos[i]);
	}

	/* El marco es una segunda animacion: nada durante el viaje, y despues poco a poco. */
	obs_source_t *f_marco = filtro("F reaccionar");
	obs_data_t *con_marco = obs_data_create();
	obs_data_set_bool(con_marco, "marco", true);
	obs_source_update(f_marco, con_marco);
	obs_data_release(con_marco);
	obs_source_release(f_marco);
	encender("F reaccionar", false);
	esperar_movimiento();
	esperar_quieto();
	encender("F reaccionar", true);
	float en_viaje = 0, anterior = 0;
	int pasos = 0;
	bool a_medias = false;
	for (int i = 0; i < 80; i++) {
		fotogramas(1);
		const struct telon *t = telon();
		if (!t)
			continue;
		const float trazo = t->trazo;
		if (t->vuelo)
			en_viaje = fmaxf(en_viaje, trazo);
		pasos += trazo > anterior;
		anterior = trazo;
		if (!a_medias && trazo > 0.45f && trazo < 0.6f) {
			fotografiar(argv[4], "28-marco-a-medias");
			a_medias = true;
		}
	}
	printf("       en viaje %.2f, %d pasos, final %.2f, fotogramas perdidos %u\n", en_viaje, pasos, anterior, obs_get_lagged_frames());
	comprobar(en_viaje == 0 && pasos >= 10 && anterior == 1.0f, "marco: empieza al llegar la captura y se dibuja poco a poco");
	obs_source_t *f_color = filtro("F reaccionar");
	obs_data_t *cambio = obs_data_create();
	obs_data_set_bool(cambio, "marco", true);
	obs_data_set_int(cambio, "color_marco", 0xFF00FF00);
	obs_source_update(f_color, cambio);
	obs_data_release(cambio);
	obs_source_release(f_color);
	float minimo = 1;
	for (int i = 0; i < 40; i++) {
		fotogramas(1);
		minimo = fminf(minimo, telon()->trazo);
	}
	fotografiar(argv[4], "29-marco-entero");
	bool cerrado = true;
	const int puntos[4][2] = {{400, 146}, {400, 934}, {29, 800}, {1427, 800}};
	for (int i = 0; i < 4; i++) {
		const uint8_t *p = pixel(puntos[i][0], puntos[i][1]);
		cerrado &= p[1] > 225 && p[0] < 30 && p[2] < 30;
	}
	const bool fino = pixel(16, 800)[1] < 200;
	comprobar(minimo == 1.0f && cerrado, "marco: cambiar el color no lo redibuja, y cierra los cuatro lados");

	for (int grosor = 20; grosor >= 6; grosor -= 14) {
		f_color = filtro("F reaccionar");
		cambio = obs_data_create();
		obs_data_set_int(cambio, "grosor", grosor);
		obs_source_update(f_color, cambio);
		obs_data_release(cambio);
		obs_source_release(f_color);
		fotogramas(3);
		esperar_quieto();
		if (grosor == 20)
			fotografiar(argv[4], "30-marco-grueso");
	}
	const uint8_t *g = pixel(16, 800);
	comprobar(fino && g[1] > 225 && g[0] < 30 && g[2] < 30, "marco: el grosor se puede cambiar");

	/* Si alguien borra la fuente temporal, basta con apagar y encender, como dice el aviso. */
	obs_sceneitem_remove(item("NeoFX: fondo"));
	fotogramas(30);
	comprobar(!hay_telon() && cerca(rect("webcam"), 1456.2f, 688.7f, 431.4f, 242.7f), "borrar el fondo: se pierde, pero nada se mueve");
	encender("F reaccionar", false);
	esperar_movimiento();
	esperar_quieto();
	e = leer_estado();
	comprobar(mismo_estado(&A, &e), "borrar el fondo: al apagar, todo vuelve a su sitio");
	encender("F reaccionar", true);
	esperar_movimiento();
	esperar_quieto();
	fotografiar(argv[4], "26-fondo-recuperado");
	comprobar(hay_telon() && pixelada(1464, 144, 1920, 672), "borrar el fondo: al encender, vuelve");

	/* Media vuelta: se mide el mayor salto entre fotogramas. */
	encender("F charlar", true);
	for (int i = 0; i < 300 && rect("webcam").z < 700.0f; i++)
		fotogramas(1);
	float salto = 0;
	struct vec4 v = rect("webcam");
	const float partida = v.z;
	encender("F reaccionar", true);
	for (int i = 0; i < 45; i++) {
		const uint32_t antes = obs_get_total_frames();
		fotogramas(1);
		const struct vec4 w = rect("webcam");
		const float pasados = (float)(obs_get_total_frames() - antes);
		salto = fmaxf(salto, fabsf(w.z - v.z) / fmaxf(pasados, 1.0f));
		v = w;
	}
	printf("       desde %.0f px de ancho, mayor salto: %.1f px por fotograma\n", partida, salto);
	comprobar(partida < 1500.0f && salto > 0.5f && salto < 90.0f && esperar_quieto() &&
			  cerca(rect("webcam"), 1456.2f, 688.7f, 431.4f, 242.7f) &&
			  cerca(rect("captura"), 32.4f, 148.7f, 1391.4f, 782.7f),
		  "media vuelta entre modos sin saltos y acaba en B");

	encender("F charlar", true);
	comprobar(esperar_movimiento() && esperar_quieto(), "cambio directo de Reaccionar a Charlar");
	comprobar(!encendido("F reaccionar") && cerca(rect("webcam"), 192, 108, 1536, 864) &&
			  cerca(rect("captura"), 0, 0, 1920, 1080),
		  "cambio directo: apaga el otro modo y coloca este");
	encender("F charlar", false);
	esperar_quieto();
	e = leer_estado();
	comprobar(mismo_estado(&A, &e), "tras cambiar de modo, vuelve a la posicion inicial");
	comprobar(!hay_telon(), "tras cambiar de modo, no queda fondo");

	/* Personalizar: mover la camara, ocultar el chat y guardar. */
	encender("F reaccionar", true);
	esperar_movimiento();
	esperar_quieto();
	vec2_set(&pos, 1920, 100); /* en espejo: el ancla es el borde derecho */
	obs_sceneitem_set_pos(item("webcam"), &pos);
	obs_sceneitem_set_visible(item("chat"), false);
	comprobar(pulsar("F reaccionar", "guardar"), "boton Guardar esta posicion");
	encender("F reaccionar", false);
	esperar_movimiento();
	esperar_quieto();
	e = leer_estado();
	comprobar(mismo_estado(&A, &e), "personalizado: al salir, el chat reaparece y todo vuelve");
	encender("F reaccionar", true);
	esperar_movimiento();
	esperar_quieto();
	comprobar(cerca(rect("webcam"), 1488.6f, 100, 431.4f, 242.7f) && !obs_sceneitem_visible(item("chat")),
		  "personalizado: recuerda la posicion y el chat oculto");

	/* Otra escena con la misma camara (como Game y LOL): cada una recuerda su propia colocacion. */
	encender("F reaccionar", false);
	esperar_movimiento();
	esperar_quieto();
	obs_scene_t *lol = obs_scene_create("lol");
	for (int k = 0; k < N_FUENTES; k++) {
		obs_source_t *f = obs_get_source_by_name(NOMBRES[k]);
		obs_scene_add(lol, f);
		obs_source_release(f);
	}
	obs_set_output_source(0, obs_scene_get_source(lol));
	nombre_escena = "lol";
	fotogramas(3);
	const struct estado A_lol = leer_estado();
	encender("F reaccionar", true);
	esperar_movimiento();
	esperar_quieto();
	comprobar(obs_sceneitem_visible(item("chat")), "LOL: no usa lo guardado en la otra escena");
	vec2_set(&pos, 300, 500);
	obs_sceneitem_set_pos(item("webcam"), &pos);
	const struct vec4 cam_lol = rect("webcam");
	comprobar(pulsar("F reaccionar", "guardar"), "LOL: guardar su posicion");
	encender("F reaccionar", false);
	esperar_movimiento();
	esperar_quieto();
	e = leer_estado();
	comprobar(mismo_estado(&A_lol, &e), "LOL: al salir vuelve todo");
	encender("F reaccionar", true);
	esperar_movimiento();
	esperar_quieto();
	comprobar(cerca(rect("webcam"), cam_lol.x, cam_lol.y, cam_lol.z, cam_lol.w), "LOL: recuerda su posicion");
	encender("F reaccionar", false);
	esperar_movimiento();
	esperar_quieto();

	nombre_escena = "escena";
	obs_source_t *game = escena_actual();
	obs_set_output_source(0, game);
	obs_source_release(game);
	fotogramas(3);
	encender("F reaccionar", true);
	esperar_movimiento();
	esperar_quieto();
	comprobar(cerca(rect("webcam"), 1488.6f, 100, 431.4f, 242.7f) && !obs_sceneitem_visible(item("chat")),
		  "Game: sigue recordando la suya");

	/* Cerrar OBS con el modo puesto y volver a abrir. */
	obs_data_array_t *guardado = obs_save_sources();
	obs_scene_release(lol);
	obs_data_t *apartados = obs_data_create();
	al_guardar(apartados, true, NULL);
	vaciar();
	comprobar(!escena_actual(), "cierre: las fuentes se han descargado");
	al_precargar(apartados, false, NULL);
	obs_data_release(apartados);
	obs_load_sources(guardado, NULL, NULL);
	obs_data_array_release(guardado);
	obs_source_t *s = escena_actual();
	obs_set_output_source(0, s);
	obs_source_release(s);
	fotogramas(60);
	esperar_quieto();
	comprobar(cerca(rect("webcam"), 1488.6f, 100, 431.4f, 242.7f) && hay_telon(), "reapertura: sigue en el modo, con su fondo");
	comprobar(pulsar("F reaccionar", "original"), "boton Volver al diseno original");
	esperar_quieto();
	comprobar(cerca(rect("webcam"), 1456.2f, 688.7f, 431.4f, 242.7f) && obs_sceneitem_visible(item("chat")),
		  "vuelve al diseno original del modo");
	encender("F reaccionar", false);
	esperar_movimiento();
	esperar_quieto();
	e = leer_estado();
	comprobar(mismo_estado(&A, &e), "reapertura: recupera la posicion inicial");

	nombre_escena = "lol";
	s = escena_actual();
	obs_set_output_source(0, s);
	obs_source_release(s);
	fotogramas(3);
	encender("F reaccionar", true);
	esperar_movimiento();
	esperar_quieto();
	comprobar(cerca(rect("webcam"), cam_lol.x, cam_lol.y, cam_lol.z, cam_lol.w),
		  "reapertura: LOL sigue recordando su posicion");
	encender("F reaccionar", false);
	esperar_movimiento();
	esperar_quieto();
	nombre_escena = "escena";
	s = escena_actual();
	obs_set_output_source(0, s);
	obs_source_release(s);
	fotogramas(3);

	/* Mover: solo la camara cambia de sitio, sin fondo, con una curva que frena al final. */
	crear_filtro("F mover", "mover", true); /* con el chat vinculado */
	const int capa_chat = capa("chat");
	const struct vec4 cam_a = rect("webcam"), chat_a = rect("chat"), captura_a = rect("captura");
	const struct vec2 c_a = centro("webcam");
	const float destino_x = CX - c_a.x;
	encender("F mover", true);
	int pronto = 0, tarde = 0;
	for (int i = 0; i < 300; i++) {
		fotogramas(1);
		const float avance = (centro("webcam").x - c_a.x) / (destino_x - c_a.x);
		if (avance > 0.01f && avance < 0.99f)
			*(avance < 0.5f ? &pronto : &tarde) += 1;
		if (avance >= 0.999f)
			break;
	}
	printf("       %d fotogramas antes de la mitad, %d despues\n", pronto, tarde);
	comprobar(pronto > 0 && pronto * 2 < tarde, "Mover: sale rapido y frena al llegar");
	esperar_quieto();
	const struct vec2 c_b = centro("webcam");
	comprobar(fabsf(c_b.x - destino_x) < 1.0f && fabsf(c_b.y - c_a.y) < 1.0f && cerca(rect("webcam"), rect("webcam").x, rect("webcam").y, cam_a.z, cam_a.w),
		  "Mover: sin posicion guardada, al lado contrario");
	comprobar(!hay_telon(), "Mover: sin fondo pixelado");
	comprobar(cerca(rect("chat"), chat_a.x + c_b.x - c_a.x, chat_a.y, chat_a.z, chat_a.w) && capa("chat") == capa_chat,
		  "Mover: la fuente vinculada se mueve lo mismo, sin cambiar de capa");
	comprobar(cerca(rect("captura"), captura_a.x, captura_a.y, captura_a.z, captura_a.w), "Mover: lo demas no se mueve");
	vec2_set(&pos, 900, 300);
	obs_sceneitem_set_pos(item("webcam"), &pos);
	const struct vec4 cam_mover = rect("webcam");
	comprobar(pulsar("F mover", "guardar"), "Mover: guardar su posicion");
	encender("F mover", false);
	esperar_movimiento();
	esperar_quieto();
	e = leer_estado();
	comprobar(mismo_estado(&A, &e), "Mover: al apagar vuelve todo");
	encender("F mover", true);
	esperar_movimiento();
	esperar_quieto();
	comprobar(cerca(rect("webcam"), cam_mover.x, cam_mover.y, cam_mover.z, cam_mover.w), "Mover: recuerda su posicion");
	encender("F mover", false);
	esperar_movimiento();
	esperar_quieto();

	encender("F charlar", true);
	esperar_movimiento();
	esperar_quieto();
	encender("F mover", true);
	esperar_movimiento();
	esperar_quieto();
	comprobar(!encendido("F charlar") && cerca(rect("webcam"), cam_mover.x, cam_mover.y, cam_mover.z, cam_mover.w),
		  "de Charlar a Mover: apaga Charlar y coloca la camara");
	encender("F mover", false);
	esperar_movimiento();
	esperar_quieto();
	e = leer_estado();
	comprobar(mismo_estado(&A, &e) && !hay_telon(), "de Charlar a Mover: al apagar no queda nada");

	printf("coste  %-12s %.4f ms\n", "sin modo", medir_escena());
	medir_modo("F charlar", "Charlar");
	medir_modo("F reaccionar", "Reaccionar");

	probar_concurrencia("F reaccionar");
	e = leer_estado();
	comprobar(mismo_estado(&A, &e), "y despues todo sigue en su sitio");

	/* La captura debajo de otra fuente que la tapa, como un juego a pantalla completa. */
	ajustar("F reaccionar", "reaccionar", false);
	obs_source_t *donde = escena_actual(), *lamina_juego = crear_lamina("juego", 0xFFC86464, CX, CY);
	obs_sceneitem_t *juego = obs_scene_add(obs_scene_from_source(donde), lamina_juego);
	obs_source_release(lamina_juego);
	obs_source_release(donde);
	obs_sceneitem_set_order_position(juego, 1);
	fotogramas(3);
	const struct estado con_juego = leer_estado();
	comprobar(cambia_poco_a_poco("F reaccionar", true, 700, 400), "captura bajo el juego: aparece con fundido");
	fotografiar(argv[4], "27-captura-sobre-juego");
	comprobar(capa("juego") < capa("NeoFX: fondo") && capa("NeoFX: fondo") < capa("captura") && capa("captura") < capa("webcam"),
		  "captura bajo el juego: al llegar queda delante");
	comprobar(cambia_poco_a_poco("F reaccionar", false, 700, 400), "captura bajo el juego: desaparece con fundido");
	e = leer_estado();
	comprobar(mismo_estado(&con_juego, &e) && !hay_telon(), "captura bajo el juego: todo vuelve a su capa");
	obs_sceneitem_remove(juego);
	fotogramas(2);

	/* Borrar el filtro con el modo puesto. */
	encender("F charlar", true);
	esperar_movimiento();
	esperar_quieto();
	obs_source_t *w = webcam(), *f = filtro("F charlar");
	obs_source_filter_remove(w, f);
	obs_source_release(f);
	obs_source_release(w);
	while (obs_wait_for_destroy_queue())
		;
	fotogramas(3);
	e = leer_estado();
	comprobar(mismo_estado(&A, &e) && !hay_telon(), "borrar el filtro en pleno modo lo deja todo como estaba");

	probar_copia();

	vaciar();
	obs_enter_graphics();
	gs_texture_destroy(foto);
	obs_leave_graphics();
	obs_shutdown();
	comprobar(bnum_allocs() == 0, "sin fugas de memoria");
	printf("%d errores\n", errores);
	return errores != 0;
}
