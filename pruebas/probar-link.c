/* Prueba NeoFX Link en el libobs instalado, enviando y recibiendo por 127.0.0.1.
 * Uso, desde <OBS>/bin/64bit: probar-link <dll> <carpeta data> <sin usar> <carpeta salida>
 * No abre OBS ni lee su configuracion. Necesita una NVIDIA y el puerto 47800 libre. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <obs.h>
#include <util/platform.h>
#include <math.h>
#include <stdio.h>
#include <windows.h>

#define comprobar aviso_comprobar /* aviso.c tiene una función con el mismo nombre */
#include "../neofx-link/aviso.c"
#include "../neofx-link/descubrir.c"
#undef comprobar

OBS_DECLARE_MODULE() /* aviso.c lo necesita */

#define CX 1920
#define CY 1080
#ifndef PUERTO
#define PUERTO 47800
#endif
#define BITS 16
#define BLOQUE 64
#define FOTOGRAMAS 600
#define CADA 60 /* un destello con pitido cada segundo */
#define DURA 6
/* El sonido se entrega 100 ms tarde, como en un PC con búfer de audio: así la imagen tiene que esperarlo. */
#define ATRASO 6

static int errores;
static uint64_t dibujado[1 << BITS]; /* a que hora se dibujo cada numero */
static volatile LONG contador;

static void registro(int nivel, const char *msg, va_list args, void *p)
{
	(void)p;
	const bool nuestro = strstr(msg, "neofx") != NULL;
	if (nivel <= LOG_WARNING || nuestro) {
		vprintf(msg, args);
		printf("\n");
	}
}

static void comprobar(bool bien, const char *que)
{
	printf("%-6s %s\n", bien ? "ok" : "FALLO", que);
	errores += !bien;
}

/* ---------- Escena de prueba: el numero de fotograma en bloques y tres colores puros ---------- */

static const char *patron_nombre(void *p)
{
	(void)p;
	return "patron";
}

static void *patron_crear(obs_data_t *a, obs_source_t *s)
{
	(void)a;
	return s;
}

static void patron_destruir(void *p)
{
	(void)p;
}

static uint32_t patron_cx(void *p)
{
	(void)p;
	return CX;
}

static uint32_t patron_cy(void *p)
{
	(void)p;
	return CY;
}

static void patron_tick(void *p, float s)
{
	(void)s;
	const LONG n = InterlockedIncrement(&contador) & 0xFFFF;
	dibujado[n] = os_gettime_ns();
	static int16_t pitido[800 * 2];
	for (int i = 0; i < 800; i++)
		pitido[i * 2] = pitido[i * 2 + 1] = (n - ATRASO) % CADA < DURA ? (i / 24 % 2 ? 12000 : -12000) : 0;
	struct obs_source_audio a = {.data = {(const uint8_t *)pitido},
				     .frames = 800,
				     .speakers = SPEAKERS_STEREO,
				     .format = AUDIO_FORMAT_16BIT,
				     .samples_per_sec = 48000,
				     .timestamp = obs_get_video_frame_time() - ATRASO * 16666667ULL};
	obs_source_output_audio(p, &a);
}

static void caja(int x, int y, int cx, int cy, uint32_t rgba)
{
	gs_effect_t *e = obs_get_base_effect(OBS_EFFECT_SOLID);
	struct vec4 c;
	vec4_from_rgba(&c, rgba);
	gs_effect_set_vec4(gs_effect_get_param_by_name(e, "color"), &c);
	gs_matrix_push();
	gs_matrix_translate3f((float)x, (float)y, 0.0f);
	while (gs_effect_loop(e, "Solid"))
		gs_draw_sprite(NULL, 0, cx, cy);
	gs_matrix_pop();
}

static void patron_dibujar(void *p, gs_effect_t *e)
{
	(void)p;
	(void)e;
	const LONG n = contador;
	for (int i = 0; i < BITS; i++)
		caja(i * BLOQUE, 0, BLOQUE, BLOQUE, n >> i & 1 ? 0xFFFFFFFF : 0xFF000000);
	caja(832, 200, 256, 256, n % CADA < DURA ? 0xFFFFFFFF : 0xFF000000);
	caja(0, 540, 640, 540, 0xFF0000FF);    /* rojo */
	caja(640, 540, 640, 540, 0xFF00FF00);  /* verde */
	caja(1280, 540, 640, 540, 0xFFFF0000); /* azul */
}

static struct obs_source_info info_patron = {
	.id = "patron",
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_AUDIO,
	.get_name = patron_nombre,
	.create = patron_crear,
	.destroy = patron_destruir,
	.get_width = patron_cx,
	.get_height = patron_cy,
	.video_tick = patron_tick,
	.video_render = patron_dibujar,
};

/* ---------- Lo que se recibe ---------- */

struct medida {
	int llegados, perdidos, desordenados, mal_tamano;
	int ultimo;
	double suma_ms, max_ms;
	double peor_color; /* mayor diferencia, de 0 a 255 */
};

static int formato_esperado = VIDEO_FORMAT_NV12; /* UYVY en el modo CPU */

static uint8_t luma(const struct obs_source_frame *f, int x, int y)
{
	const uint8_t *fila = f->data[0] + y * f->linesize[0];
	return f->format == VIDEO_FORMAT_UYVY ? fila[x * 2 + 1] : fila[x];
}

static double diferencia_color(const struct obs_source_frame *f, int x, int y, const double *rgb)
{
	double yuv[3], peor = 0;
	yuv[0] = luma(f, x, y) / 255.0;
	const bool junto = f->format == VIDEO_FORMAT_UYVY; /* U Y V Y */
	const uint8_t *uv = junto ? f->data[0] + y * f->linesize[0] + (x & ~1) * 2
				  : f->data[1] + y / 2 * f->linesize[1] + (x & ~1);
	yuv[1] = uv[0] / 255.0;
	yuv[2] = uv[junto ? 2 : 1] / 255.0;
	for (int i = 0; i < 3; i++) {
		const float *m = f->color_matrix + i * 4;
		const double v = 255.0 * (m[0] * yuv[0] + m[1] * yuv[1] + m[2] * yuv[2] + m[3]);
		peor = fmax(peor, fabs(v - rgb[i]));
	}
	return peor;
}

static void mirar(struct medida *m, const struct obs_source_frame *f)
{
	if (f->width != CX || f->height != CY || (int)f->format != formato_esperado) {
		m->mal_tamano++;
		return;
	}
	int n = 0;
	for (int i = 0; i < BITS; i++)
		n |= (luma(f, i * BLOQUE + BLOQUE / 2, BLOQUE / 2) > 128) << i;
	const double ms = (os_gettime_ns() - dibujado[n]) / 1e6;
	if (m->llegados) {
		const int salto = (n - m->ultimo) & 0xFFFF;
		if (!salto || salto > 1000)
			m->desordenados++;
		else
			m->perdidos += salto - 1;
	}
	m->ultimo = n;
	m->llegados++;
	m->suma_ms += ms;
	m->max_ms = fmax(m->max_ms, ms);
	const double colores[3][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
	for (int i = 0; i < 3; i++)
		m->peor_color = fmax(m->peor_color, diferencia_color(f, 320 + i * 640, 800, colores[i]));
}

/* Recoge fotogramas hasta tener `cuantos` o que pase `ms`. */
static struct medida recoger(obs_source_t *s, int cuantos, int ms)
{
	struct medida m = {0};
	const ULONGLONG fin = GetTickCount64() + ms;
	while (m.llegados < cuantos && GetTickCount64() < fin) {
		struct obs_source_frame *f = obs_source_get_frame(s);
		if (f) {
			mirar(&m, f);
			obs_source_release_frame(s, f);
		}
		Sleep(1);
	}
	return m;
}

static bool hay_codificador(void)
{
	obs_encoder_t *e = obs_get_encoder_by_name("neofx_link");
	obs_encoder_release(e);
	return e != NULL;
}

static bool esperar_codificador(bool quiero, int ms)
{
	const ULONGLONG fin = GetTickCount64() + ms;
	while (hay_codificador() != quiero && GetTickCount64() < fin)
		Sleep(10);
	return hay_codificador() == quiero;
}

static bool enviar(bool activar)
{
	calldata_t cd = {0};
	calldata_set_bool(&cd, "activar", activar);
	proc_handler_call(obs_get_proc_handler(), "neofx_link_enviar", &cd);
	const bool activo = calldata_bool(&cd, "activo");
	calldata_free(&cd);
	return activo;
}

static obs_source_t *crear_receptor(const char *ip)
{
	obs_data_t *a = obs_data_create();
	obs_data_set_string(a, "ip", ip);
	obs_source_t *s = obs_source_create("neofx_link_recibir", "receptor", a, NULL);
	obs_data_release(a);
	return s;
}

/* Milisegundos que tarda en destruirse del todo. */
static int soltar(obs_source_t *s)
{
	const ULONGLONG antes = GetTickCount64();
	obs_source_release(s);
	while (obs_wait_for_destroy_queue())
		;
	return (int)(GetTickCount64() - antes);
}

/* El modo CPU: sin codificador de la grafica, mismas exigencias de imagen. */
static void probar_cpu(void)
{
	calldata_t cd = {0};
	enviar(false);
	calldata_set_bool(&cd, "activar", true);
	calldata_set_bool(&cd, "cpu", true);
	proc_handler_call(obs_get_proc_handler(), "neofx_link_enviar", &cd);
	comprobar(calldata_bool(&cd, "activo"), "cpu: el envio se activa");
	formato_esperado = VIDEO_FORMAT_UYVY;
	obs_data_t *a = obs_data_create();
	obs_data_set_string(a, "ip", "127.0.0.1");
	obs_source_t *r = obs_source_create("neofx_link_recibir", "receptor", a, NULL);
	obs_data_release(a);
	comprobar(recoger(r, 30, 8000).llegados == 30, "cpu: llega imagen al conectar");
	const struct medida m = recoger(r, FOTOGRAMAS, 20000);
	printf("       cpu: %d recibidos, %d perdidos, retardo medio %.1f ms, maximo %.1f ms, color +-%.0f\n",
	       m.llegados, m.perdidos, m.llegados ? m.suma_ms / m.llegados : 0, m.max_ms, m.peor_color);
	comprobar(!hay_codificador(), "cpu: no usa el codificador de la grafica");
	comprobar(m.llegados == FOTOGRAMAS && !m.desordenados && !m.mal_tamano, "cpu: 600 fotogramas, en orden y en su formato");
	comprobar(m.perdidos <= FOTOGRAMAS / 100, "cpu: se pierde el 1 % como mucho");
	comprobar(m.peor_color <= 8, "cpu: los colores son correctos");
	comprobar(m.max_ms < 250, "cpu: el retardo no se acumula");
	soltar(r);
	enviar(false);
	calldata_set_bool(&cd, "activar", true);
	calldata_set_bool(&cd, "cpu", false);
	proc_handler_call(obs_get_proc_handler(), "neofx_link_enviar", &cd);
	calldata_free(&cd);
	formato_esperado = VIDEO_FORMAT_NV12;
	r = crear_receptor("127.0.0.1");
	comprobar(recoger(r, 30, 8000).llegados == 30, "al volver a GPU sigue funcionando");
	soltar(r);
	esperar_codificador(false, 3000);
}

/* ---------- Sincronía ----------
 * OBS coloca el sonido de una fuente según la hora de su imagen, así que lo que hay que comprobar es que el
 * destello y el pitido que se dibujaron a la vez lleguen con la misma hora. */

#define MARCAS 16
static uint64_t destellos[MARCAS], pitidos[MARCAS];
static volatile LONG n_pitidos;
static uint64_t oido[MARCAS], visto[MARCAS]; /* cuándo llegó cada uno a este OBS */

static void al_oir(void *p, obs_source_t *s, const struct audio_data *d, bool mudo)
{
	static uint64_t ultimo;
	(void)p;
	(void)s;
	(void)mudo;
	const float *m = (const float *)d->data[0];
	for (uint32_t i = 0; i < d->frames; i++) {
		if (fabsf(m[i]) < 0.1f)
			continue;
		const uint64_t t = d->timestamp + i * 1000000000ULL / 48000;
		if (t > ultimo + 500000000ULL && n_pitidos < MARCAS) {
			oido[n_pitidos] = os_gettime_ns();
			pitidos[n_pitidos++] = t;
		}
		ultimo = t;
	}
}

static void probar_sincronia(void)
{
	obs_source_t *r = crear_receptor("127.0.0.1");
	recoger(r, 60, 8000); /* que se asiente */
	n_pitidos = 0;
	obs_source_add_audio_capture_callback(r, al_oir, NULL);
	int n_destellos = 0;
	bool antes = true;
	const ULONGLONG fin = GetTickCount64() + 8000;
	while (GetTickCount64() < fin) {
		struct obs_source_frame *f = obs_source_get_frame(r);
		if (f) {
			const bool blanco = f->data[0][328 * f->linesize[0] + 960] > 128;
			if (blanco && !antes && n_destellos < MARCAS) {
				visto[n_destellos] = os_gettime_ns();
				destellos[n_destellos++] = f->timestamp;
			}
			antes = blanco;
			obs_source_release_frame(r, f);
		}
		Sleep(1);
	}
	obs_source_remove_audio_capture_callback(r, al_oir, NULL);

	int parejas = 0;
	double peor = 0, suma = 0, tarde = -1000;
	for (int i = 0; i < n_destellos; i++)
		for (int k = 0; k < n_pitidos; k++) {
			const double ms = ((double)pitidos[k] - (double)destellos[i]) / 1e6;
			if (fabs(ms) < 500) {
				parejas++;
				tarde = fmax(tarde, ((double)oido[k] - (double)visto[i]) / 1e6);
				suma += ms;
				if (fabs(ms) > fabs(peor))
					peor = ms;
			}
		}
	printf("       %d destellos, %ld pitidos; el audio va %.1f ms despues de media (peor %.1f)\n", n_destellos,
	       n_pitidos, parejas ? suma / parejas : 0, peor);
	comprobar(parejas >= 6, "llega el audio con la imagen");
	comprobar(parejas && fabs(peor) < 40, "audio e imagen a menos de 40 ms");
	printf("       el sonido llega como mucho %.1f ms despues que su imagen\n", tarde);
	comprobar(parejas && tarde < 25, "la imagen espera al sonido");
	soltar(r);
}

/* En OBS lo pone la interfaz; aquí se ejecuta en el acto. */
static void en_la_interfaz(obs_task_t tarea, void *param, bool esperar)
{
	(void)esperar;
	tarea(param);
}

/* Retraso manual y audio aparte. Lo grabado de verdad se mide con NFX_PAPEL (dos procesos). */
static void probar_opciones(void)
{
	obs_source_t *r = crear_receptor("127.0.0.1");
	obs_scene_t *escena = obs_scene_create("escena");
	obs_scene_add(escena, r);
	obs_data_t *a = obs_data_create();
	obs_data_set_int(a, "retraso", 300);
	obs_data_set_bool(a, "audio_aparte", true);
	obs_source_update(r, a);
	recoger(r, 90, 8000);
	obs_sceneitem_t *item = obs_scene_find_source(escena, "NeoFX: audio de otro PC");
	obs_source_t *audio = item ? obs_source_get_ref(obs_sceneitem_get_source(item)) : NULL;
	comprobar(audio && !obs_source_audio_active(r), "el interruptor crea la fuente de audio y calla la de video");
	if (!audio) {
		obs_data_release(a);
		soltar(r);
		obs_scene_release(escena);
		return;
	}
	n_pitidos = 0;
	obs_source_add_audio_capture_callback(audio, al_oir, NULL);
	int n = 0;
	bool antes = true;
	const ULONGLONG fin = GetTickCount64() + 5000;
	while (GetTickCount64() < fin) {
		struct obs_source_frame *f = obs_source_get_frame(r);
		if (f) {
			const bool blanco = f->data[0][328 * f->linesize[0] + 960] > 128;
			if (blanco && !antes && n < MARCAS)
				visto[n++] = os_gettime_ns();
			antes = blanco;
			obs_source_release_frame(r, f);
		}
		Sleep(1);
	}
	obs_source_remove_audio_capture_callback(audio, al_oir, NULL);
	double antelacion = 1e9;
	for (int i = 0; i < n; i++)
		for (int k = 0; k < n_pitidos; k++) {
			const double ms = ((double)visto[i] - (double)oido[k]) / 1e6;
			if (fabs(ms) < 500)
				antelacion = fmin(antelacion, ms);
		}
	printf("       %ld pitidos por la fuente aparte; con 300 ms de retraso la imagen llega %.0f ms despues\n",
	       n_pitidos, antelacion);
	comprobar(n_pitidos >= 3, "el audio sale por la fuente aparte");
	comprobar(antelacion > 260 && antelacion < 340, "el retraso manual retrasa la imagen y no el sonido");
	obs_data_set_bool(a, "audio_aparte", false);
	obs_source_update(r, a);
	obs_data_release(a);
	Sleep(300);
	comprobar(obs_source_removed(audio) && obs_source_audio_active(r), "al desmarcarlo se quita y vuelve el audio");
	obs_source_release(audio);
	obs_source_remove(obs_scene_get_source(escena));
	obs_scene_release(escena);
	soltar(r);
}

/* Lo que saldria grabado: hora de cada destello en el video de OBS y de cada pitido en su mezcla. */
static uint64_t g_destellos[64], g_pitidos[64];
static volatile LONG g_nd, g_np;

static void al_fotograma(void *p, struct video_data *f)
{
	static bool antes = true;
	(void)p;
	const bool blanco = f->data[0][328 * f->linesize[0] + 960] > 128;
	if (blanco && !antes && g_nd < 64)
		g_destellos[g_nd++] = f->timestamp;
	antes = blanco;
}

static void al_mezclar(void *p, size_t pista, struct audio_data *d)
{
	static uint64_t ultimo;
	(void)p;
	(void)pista;
	const float *m = (const float *)d->data[0];
	for (uint32_t i = 0; i < d->frames; i++) {
		if (fabsf(m[i]) < 0.1f)
			continue;
		const uint64_t t = d->timestamp + i * 1000000000ULL / 48000;
		if (t > ultimo + 500000000ULL && g_np < 64)
			g_pitidos[g_np++] = t;
		ultimo = t;
	}
}

static void medir_grabado(obs_source_t *r, int retraso, const char *que)
{
	obs_data_t *a = obs_data_create();
	obs_data_set_int(a, "retraso", retraso);
	obs_source_update(r, a);
	obs_data_release(a);
	Sleep(4000);
	g_nd = g_np = 0;
	Sleep(8000);
	double suma = 0;
	int n = 0;
	for (int i = 0; i < g_nd; i++)
		for (int k = 0; k < g_np; k++) {
			const double ms = ((double)g_pitidos[k] - (double)g_destellos[i]) / 1e6;
			if (fabs(ms) < 500) {
				suma += ms;
				n++;
			}
		}
	printf("GRABADO %s, retraso %d ms: el sonido va %.0f ms despues de la imagen (%d parejas)\n", que, retraso,
	       n ? suma / n : 0, n);
}

static void papel_receptor(void)
{
	obs_add_raw_video_callback(NULL, al_fotograma, NULL);
	audio_output_connect(obs_get_audio(), 0, NULL, al_mezclar, NULL);
	for (int aparte = 0; aparte < 2; aparte++) {
		obs_source_t *audio = aparte ? obs_source_create("neofx_link_audio", "audio", NULL, NULL) : NULL;
		obs_source_t *r = crear_receptor("127.0.0.1");
		obs_set_output_source(0, r);
		if (audio) {
			obs_data_t *a = obs_data_create();
			obs_data_set_bool(a, "audio_aparte", true);
			obs_source_update(r, a);
			obs_data_release(a);
			obs_set_output_source(1, audio);
		}
		const char *que = aparte ? "audio aparte" : "todo en una";
		medir_grabado(r, 0, que);
		medir_grabado(r, 300, que);
		obs_set_output_source(0, NULL);
		obs_set_output_source(1, NULL);
		soltar(r);
		if (audio)
			soltar(audio);
	}
}

/* ---------- Un emisor falso, que manda basura ---------- */

static SOCKET escuchar(void)
{
	struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PUERTO)};
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	for (int i = 0; i < 100; i++) {
		if (!bind(s, (struct sockaddr *)&a, sizeof(a)) && !listen(s, 4))
			return s;
		Sleep(100);
	}
	closesocket(s);
	return INVALID_SOCKET;
}

static SOCKET aceptar(SOCKET escucha, int ms)
{
	fd_set f;
	FD_ZERO(&f);
	FD_SET(escucha, &f);
	struct timeval t = {ms / 1000, ms % 1000 * 1000};
	return select(0, &f, NULL, NULL, &t) > 0 ? accept(escucha, NULL, NULL) : INVALID_SOCKET;
}

static bool mandar_falso(SOCKET escucha, const void *datos, int n)
{
	SOCKET s = aceptar(escucha, 5000);
	if (s == INVALID_SOCKET)
		return false;
	send(s, datos, n, 0);
	Sleep(300);
	closesocket(s);
	return true;
}

/* Baja de verdad la 0.2.0 publicada, con su ventana de progreso, y comprueba la huella. */
static void probar_actualizacion(void)
{
	static const char json[] = "{\"assets\": [{\"digest\": \"sha256:"
				   "0000000000000000000000000000000000000000000000000000000000000000\", "
				   "\"browser_download_url\": \"https://ejemplo.com/x-instalador.exe\"}]}";
	char url[512], sha[65];
	comprobar(!buscar_instalador(json, url, sizeof(url), sha), "actualizar: no acepta un instalador de otro sitio");
	comprobar(huella_coincide("abc", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") &&
			  !huella_coincide("abd", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"),
		  "actualizar: la huella distingue un archivo cambiado");
	/* La prueba se compila como 0.0.0: cualquier publicación es más nueva. */
	comprobar(aviso_buscar() == 1, "actualizar: la busqueda a mano encuentra la publicada");
	struct descarga d = {.etiqueta = "link-v0.2.0"};
	const bool bien = descargar_con_ventana(&d, NULL);
	comprobar(bien, "actualizar: descarga la 0.2.0 publicada y la huella coincide");
	if (bien) {
		CloseHandle(d.cerrojo);
		DeleteFileW(d.ruta);
	}
}

static void probar_aviso(void)
{
	const char *lista = "[{\"tag_name\": \"v0.9.1\"},{\"tag_name\":\"link-v0.2.0\",\"body\":\"\\\"tag_name\\\"\"},"
			    "{\"tag_name\": \"link-v0.10.0\"},{\"tag_name\": \"v9.0.0\"}]";
	comprobar(elegir(lista) && !strcmp(ultima, "link-v0.10.0"), "aviso: elige la version mas alta de Link");
	comprobar(!elegir("[{\"tag_name\": \"v0.9.1\"}]") && !elegir("{\"tag_name\": "), "aviso: sin versiones de Link no dice nada");
}

static void probar_basura(void)
{
	SOCKET escucha = escuchar();
	obs_source_t *r = crear_receptor("127.0.0.1");
	const char marca_mala[] = "HOLA\1\0\0\0";
	const char version_mala[] = "NFXL\x63\0\0\0";
	static uint8_t imposible[24] = "NFXL\2\0\0\0\xff\xff\xff\x7f\1";
	static uint8_t corrupto[8 + 3 * (16 + 4096)] = "NFXL\2\0\0\0";
	uint8_t *p = corrupto + 8;
	srand(1);
	for (int k = 0; k < 3; k++, p += 16 + 4096) {
		const uint32_t tam = 4096, completa = 1;
		memcpy(p, &tam, 4);
		memcpy(p + 4, &completa, 4);
		for (int i = 0; i < 4096; i++)
			p[16 + i] = (uint8_t)rand();
		memcpy(p + 16, "\0\0\0\1\x65", 5); /* parece una imagen completa */
	}
	/* Modo CPU: tamanos imposibles y datos al azar que parecen una imagen. */
	static uint8_t corrupto_cpu[8 + 3 * (16 + 4096)] = "NFXL\3\0\0\0";
	p = corrupto_cpu + 8;
	for (int k = 0; k < 3; k++, p += 16 + 4096) {
		const uint32_t tam = 4096, completa = 1;
		memcpy(p, &tam, 4);
		memcpy(p + 4, &completa, 4);
		for (int i = 0; i < 4096; i++)
			p[16 + i] = (uint8_t)rand();
		const uint16_t ancho = k ? 640 : 65535, alto = k ? 368 : 65535;
		memcpy(p + 16, &ancho, 2);
		memcpy(p + 18, &alto, 2);
		p[24] = 1;            /* progresiva */
		p[26] = 368 / 16;     /* las franjas que corresponden */
		if (k == 2)
			memset(p + 27, 0, 4 * 23); /* franjas vacias: llega a descomprimirse */
	}
	bool conecta = escucha != INVALID_SOCKET;
	conecta = conecta && mandar_falso(escucha, corrupto_cpu, sizeof(corrupto_cpu));
	conecta = conecta && mandar_falso(escucha, marca_mala, 8);
	conecta = conecta && mandar_falso(escucha, version_mala, 8);
	conecta = conecta && mandar_falso(escucha, imposible, sizeof(imposible));
	conecta = conecta && mandar_falso(escucha, corrupto, sizeof(corrupto));
	conecta = conecta && mandar_falso(escucha, "NFXL\2\0\0\0\x10", 9); /* cortado a media cabecera */
	SOCKET otra = aceptar(escucha, 5000);
	comprobar(conecta && otra != INVALID_SOCKET, "marca, version, tamano y datos falsos: reintenta y no se cae");
	/* El emisor se queda callado: hay que poder quitar la fuente en plena espera. */
	comprobar(soltar(r) < 1000, "quitar la fuente mientras espera datos tarda menos de 1 s");
	closesocket(otra);
	closesocket(escucha);
}

/* Un receptor que conecta y no lee nunca. */
static void probar_atasco(void)
{
	struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PUERTO)};
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	const int poco = 4096;
	setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char *)&poco, sizeof(poco));
	const bool conecta = !connect(s, (struct sockaddr *)&a, sizeof(a)) && esperar_codificador(true, 3000);
	Sleep(1500);
	const uint32_t antes = obs_get_lagged_frames();
	const ULONGLONG t = GetTickCount64();
	enviar(false);
	comprobar(conecta && GetTickCount64() - t < 1000, "con la red atascada, parar tarda menos de 1 s");
	comprobar(obs_get_lagged_frames() - antes < 30, "con la red atascada, OBS no se frena");
	closesocket(s);
}

int main(int argc, char **argv)
{
	if (argc != 5)
		return 2;
	setvbuf(stdout, NULL, _IONBF, 0);
	base_set_log_handler(registro, NULL);
	/* libobs busca sus DLL junto al ejecutable; aqui hay que senalarle la carpeta de OBS.
	 * El modulo de NVENC, ademas, ejecuta su comprobador desde la carpeta del ejecutable. */
	wchar_t carpeta[MAX_PATH], exe[MAX_PATH];
	GetCurrentDirectoryW(MAX_PATH, carpeta);
	AddDllDirectory(carpeta);
	GetModuleFileNameW(NULL, exe, MAX_PATH);
	wcscpy(wcsrchr(exe, L'\\') + 1, L"obs-nvenc-test.exe");
	CopyFileW(L"obs-nvenc-test.exe", exe, FALSE);
	WSADATA w;
	WSAStartup(MAKEWORD(2, 2), &w);
	struct obs_video_info ovi = {.graphics_module = "libobs-d3d11", .fps_num = 60, .fps_den = 1,
				     .base_width = CX, .base_height = CY, .output_width = CX, .output_height = CY,
				     .output_format = VIDEO_FORMAT_NV12, .colorspace = VIDEO_CS_709,
				     .range = VIDEO_RANGE_PARTIAL, .scale_type = OBS_SCALE_BILINEAR,
				     .gpu_conversion = true};
	struct obs_audio_info oai = {.samples_per_sec = 48000, .speakers = SPEAKERS_STEREO};
	obs_module_t *mod = NULL, *nvenc = NULL;
	if (!obs_startup("es-ES", argv[4], NULL) || obs_reset_video(&ovi) != OBS_VIDEO_SUCCESS || !obs_reset_audio(&oai) ||
	    obs_open_module(&nvenc, "../../core/obs-nvenc/obs-nvenc.dll", "../../core/obs-nvenc/data") != MODULE_SUCCESS ||
	    !obs_init_module(nvenc) || obs_open_module(&mod, argv[1], argv[2]) != MODULE_SUCCESS ||
	    !obs_init_module(mod)) {
		printf("FALLO: no arranca libobs o no carga el plugin\n");
		return 1;
	}
	obs_post_load_modules();
	obs_register_source(&info_patron);
	obs_set_ui_task_handler(en_la_interfaz);
	const char *papel = getenv("NFX_PAPEL");
	if (papel && !strcmp(papel, "receptor")) {
		papel_receptor();
		return 0;
	}
	obs_source_t *patron = obs_source_create("patron", "patron", NULL, NULL);
	obs_set_output_source(0, patron);
	if (papel && !strcmp(papel, "emisor")) {
		enviar(true);
		Sleep(70000);
		return 0;
	}

	comprobar(enviar(true), "el envio se activa");
	Sleep(500);
	comprobar(!hay_codificador(), "sin receptor no hay codificador en marcha");

	obs_source_t *r = crear_receptor("127.0.0.1");
	struct medida m = recoger(r, 30, 8000); /* arranque */
	comprobar(m.llegados == 30, "llega imagen al conectar");
	m = recoger(r, FOTOGRAMAS, 20000);
	printf("       %d recibidos, %d perdidos, retardo medio %.1f ms, maximo %.1f ms, color +-%.0f\n", m.llegados,
	       m.perdidos, m.llegados ? m.suma_ms / m.llegados : 0, m.max_ms, m.peor_color);
	comprobar(m.llegados == FOTOGRAMAS && !m.desordenados, "llegan 600 fotogramas y en orden");
	comprobar(m.perdidos <= FOTOGRAMAS / 100, "se pierde el 1 % como mucho");
	comprobar(!m.mal_tamano, "la resolucion y el formato son los correctos");
	comprobar(m.peor_color <= 8, "los colores son correctos");
	comprobar(m.max_ms < 250, "el retardo no se acumula");

	soltar(r);
	comprobar(esperar_codificador(false, 3000), "al irse el receptor se para el codificador");
	r = crear_receptor("127.0.0.1");
	comprobar(recoger(r, 30, 8000).llegados == 30, "al volver a conectar se recupera la imagen");

	/* Sin IP: la fuente encuentra este PC por su nombre. */
	{
		struct envio envios[MAX_ENVIOS];
		const int n = buscar_envios(envios, MAX_ENVIOS, 500);
		comprobar(n >= 1, "el envio activado se encuentra en la red");
		if (n >= 1) {
			obs_source_t *por_nombre = NULL;
			soltar(r);
			esperar_codificador(false, 3000);
			por_nombre = crear_receptor(envios[0].nombre);
			comprobar(recoger(por_nombre, 30, 8000).llegados == 30, "conecta eligiendo el nombre, sin IP");
			soltar(por_nombre);
			esperar_codificador(false, 3000);
			r = crear_receptor("127.0.0.1");
			recoger(r, 30, 8000);
		}
	}

	comprobar(!enviar(false), "el envio se para");
	const ULONGLONG fin = GetTickCount64() + 3000;
	while (obs_source_get_width(r) && GetTickCount64() < fin)
		Sleep(10);
	comprobar(!obs_source_get_width(r), "al cortarse se quita la imagen");
	comprobar(enviar(true) && recoger(r, 30, 8000).llegados == 30, "al reactivar el envio vuelve sola");
	soltar(r);
	esperar_codificador(false, 3000);

	probar_sincronia();
	esperar_codificador(false, 3000);
	probar_opciones();
	esperar_codificador(false, 3000);

	probar_cpu();

	probar_atasco();
	probar_basura();
	probar_aviso();
	probar_actualizacion();

	r = crear_receptor("10.255.255.1");
	Sleep(300);
	comprobar(soltar(r) < 1000, "con una IP erronea, quitar la fuente tarda menos de 1 s");

	comprobar(enviar(true), "se activa de nuevo");
	r = crear_receptor("127.0.0.1");
	comprobar(recoger(r, 30, 8000).llegados == 30, "despues de la basura sigue funcionando");
	soltar(r);
	enviar(false);

	obs_set_output_source(0, NULL);
	soltar(patron);
	obs_shutdown();
	comprobar(bnum_allocs() == 0, "sin fugas de memoria");
	WSACleanup();
	printf("%d errores\n", errores);
	return errores != 0;
}
