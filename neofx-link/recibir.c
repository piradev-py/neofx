/* El PC de directo: una fuente que conecta, recibe, descomprime y entrega la imagen.
 *
 * Hilos: cada fuente tiene el suyo. Para cambiar de IP o destruirla se le manda parar y se le espera;
 * por eso ninguna espera suya pasa de PASO_MS sin mirar `parar`. */
#include "../neofx-video/icono.h"
#include "red.h"
#include "vmx.h"
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <media-io/video-io.h>
#include <string.h>

struct receptor {
	obs_source_t *fuente;
	HANDLE hilo;
	volatile LONG parar;
	volatile LONG retraso_ms; /* el que pide la persona para la imagen */
	volatile LONG aparte;     /* el sonido sale por la fuente de audio, no por esta */
	char ip[64]; /* nombre del PC o su IP; solo cambia con el hilo parado */
	SRWLOCK cerrojo;
	const char *aviso; /* protegida por `cerrojo` */
};

/* Se suma a las horas del emisor. Sin esto, si los relojes de los dos PC coincidieran por menos de 2 s, OBS las
 * tomaría por horas de este PC y descuadraría el audio. */
#define DESPLAZA (1ULL << 60)
#define MAX_RETRASO 1000 /* ms, el manual */
#define MAX_AUTO 30      /* imágenes: medio segundo a 60 fps */
#define MAX_ESPERA 160   /* MAX_AUTO y, además, MAX_RETRASO a 120 fps */

/* La fuente de audio independiente, que se crea y se quita con el interruptor de la de vídeo.
 * shortcut: una sola para todos los receptores; con dos PC emisores a la vez haría falta una por receptor. */
static SRWLOCK audio_cerrojo = SRWLOCK_INIT;
static obs_source_t *audio_aparte;

/* OBS reproduce lo que se escucha en directo en cuanto llega, y el sonido llega más tarde que la imagen.
 * Así que la imagen espera: se guardan comprimidas tantas como haga falta, y entra una por cada una que sale,
 * para que no vayan a tirones. */
struct espera {
	AVPacket *cola[MAX_ESPERA];
	int primero, n, retener;
	int64_t ultima_imagen, intervalo, peor;
	int audios;
};

/* Con cada trozo de audio: cuánto va por detrás de la imagen. Se toma el peor de cada tanda, para no oscilar. */
static void medir_retraso(struct espera *e, int64_t hora_audio)
{
	if (!e->ultima_imagen || !e->intervalo)
		return;
	const int64_t retraso = e->ultima_imagen - hora_audio;
	if (retraso > e->peor)
		e->peor = retraso;
	if (++e->audios != 10 && e->audios < 100) /* pronto al empezar y luego cada 2 s */
		return;
	const int64_t n = (e->peor + e->intervalo / 2) / e->intervalo;
	e->retener = n < MAX_AUTO ? (int)n : MAX_AUTO - 1;
	e->peor = 0;
	e->audios = 10;
}

static uint64_t hora_obs(int64_t hora_us)
{
	return (uint64_t)hora_us * 1000 + DESPLAZA;
}

/* OBS junta imagen y sonido porque los dos llevan la hora del mismo reloj: el del emisor. */
static void entregar_audio(struct receptor *r, const uint8_t *datos, uint32_t tam, int64_t hora_us)
{
	struct obs_source_audio a = {.data = {datos},
				     .frames = tam / AUDIO_MUESTRA,
				     .speakers = SPEAKERS_STEREO,
				     .format = AUDIO_FORMAT_16BIT,
				     .samples_per_sec = AUDIO_HZ,
				     .timestamp = hora_obs(hora_us)};
	AcquireSRWLockShared(&audio_cerrojo);
	obs_source_t *destino = r->aparte ? audio_aparte : r->fuente;
	if (destino)
		obs_source_output_audio(destino, &a);
	ReleaseSRWLockShared(&audio_cerrojo);
}


/* Anota qué pasa, sin repetirlo en el registro a cada reintento. */
static void avisar(struct receptor *r, const char *aviso)
{
	AcquireSRWLockExclusive(&r->cerrojo);
	const bool nuevo = r->aviso != aviso;
	r->aviso = aviso;
	ReleaseSRWLockExclusive(&r->cerrojo);
	if (nuevo && aviso)
		blog(LOG_WARNING, "[neofx-link] %s", aviso);
}

static SOCKET conectar(struct receptor *r)
{
	struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(PUERTO)};
	if (inet_pton(AF_INET, r->ip, &a.sin_addr) != 1) {
		/* Es un nombre: se busca cada vez, así sigue valiendo aunque el router le cambie la IP. */
		struct envio envios[MAX_ENVIOS];
		const int n = buscar_envios(envios, MAX_ENVIOS, PASO_MS * 3);
		int i = 0;
		while (i < n && _stricmp(envios[i].nombre, r->ip))
			i++;
		if (i == n || inet_pton(AF_INET, envios[i].ip, &a.sin_addr) != 1)
			return INVALID_SOCKET;
	}
	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	sin_bloqueo(s);
	connect(s, (struct sockaddr *)&a, sizeof(a));
	for (int i = 0; i < 2000 / PASO_MS && !r->parar; i++) {
		fd_set bien, mal;
		FD_ZERO(&bien);
		FD_SET(s, &bien);
		mal = bien;
		struct timeval t = {0, PASO_MS * 1000};
		if (select(0, NULL, &bien, &mal, &t) > 0) {
			if (FD_ISSET(s, &bien))
				return s;
			break;
		}
	}
	closesocket(s);
	return INVALID_SOCKET;
}

/* Si la gráfica no puede, FFmpeg descomprime con la CPU. */
static AVCodecContext *abrir_descompresor(void)
{
	AVCodecContext *c = avcodec_alloc_context3(avcodec_find_decoder(AV_CODEC_ID_H264));
	if (!c)
		return NULL;
	c->flags |= AV_CODEC_FLAG_LOW_DELAY;
	c->thread_count = 1;
	if (av_hwdevice_ctx_create(&c->hw_device_ctx, AV_HWDEVICE_TYPE_D3D11VA, NULL, NULL, 0) < 0)
		blog(LOG_WARNING, "[neofx-link] sin D3D11VA: se descomprime con la CPU");
	if (avcodec_open2(c, NULL, NULL) < 0)
		avcodec_free_context(&c);
	return c;
}

static bool entregar(struct receptor *r, const AVFrame *f, int64_t hora_us, int64_t retraso_us)
{
	struct obs_source_frame o = {.width = (uint32_t)f->width,
				     .height = (uint32_t)f->height,
				     /* OBS coloca el sonido según esta hora: sin sumar el retraso manual,
				      * el sonido se iría con la imagen y no serviría de nada. */
				     .timestamp = hora_obs(hora_us + retraso_us),
				     .full_range = f->color_range == AVCOL_RANGE_JPEG};
	switch (f->format) {
	case AV_PIX_FMT_NV12:
		o.format = VIDEO_FORMAT_NV12;
		break;
	case AV_PIX_FMT_YUVJ420P:
		o.full_range = true; /* fall through */
	case AV_PIX_FMT_YUV420P:
		o.format = VIDEO_FORMAT_I420;
		break;
	case AV_PIX_FMT_YUVJ444P:
		o.full_range = true; /* fall through */
	case AV_PIX_FMT_YUV444P:
		o.format = VIDEO_FORMAT_I444;
		break;
	default:
		return false;
	}
	for (int i = 0; i < 3; i++) {
		o.data[i] = f->data[i];
		o.linesize[i] = (uint32_t)f->linesize[i];
	}
	const bool bt601 = f->colorspace == AVCOL_SPC_BT470BG || f->colorspace == AVCOL_SPC_SMPTE170M;
	video_format_get_parameters_for_format(bt601 ? VIDEO_CS_601 : VIDEO_CS_709,
					       o.full_range ? VIDEO_RANGE_FULL : VIDEO_RANGE_PARTIAL, o.format,
					       o.color_matrix, o.color_range_min, o.color_range_max);
	obs_source_output_video(r->fuente, &o);
	return true;
}

/* Lo necesario para descomprimir en el modo CPU; se rehace si cambia el tamaño. */
struct por_cpu {
	VMX_INSTANCE *vmx;
	uint8_t *uyvy;
	int ancho, alto;
};

static void cerrar_cpu(struct por_cpu *c)
{
	if (c->vmx)
		VMX_Destroy(c->vmx);
	_aligned_free(c->uyvy);
	memset(c, 0, sizeof(*c));
}

/* Los datos vienen de la red: el tamaño se comprueba antes de reservar. */
static bool entregar_cpu(struct receptor *r, struct por_cpu *c, const AVPacket *p, int64_t retraso_us)
{
	struct imagen_vmx i;
	if (p->size <= (int)sizeof(i))
		return false;
	memcpy(&i, p->data, sizeof(i));
	if (i.ancho < 32 || i.ancho > 4096 || i.ancho % 2 || i.alto < 32 || i.alto > 2160)
		return false;
	if (i.ancho != c->ancho || i.alto != c->alto) {
		cerrar_cpu(c);
		const VMX_SIZE tamano = {i.ancho, i.alto};
		c->vmx = VMX_Create(tamano, VMX_PERFIL, i.bt601 ? VMX_BT601 : VMX_BT709);
		c->uyvy = _aligned_malloc((size_t)i.ancho * 2 * (i.alto + 16), 64);
		if (!c->vmx || !c->uyvy) {
			cerrar_cpu(c);
			return false;
		}
		c->ancho = i.ancho;
		c->alto = i.alto;
	}
	if (VMX_LoadFrom(c->vmx, p->data + sizeof(i), p->size - (int)sizeof(i)) ||
	    VMX_DecodeUYVY(c->vmx, c->uyvy, c->ancho * 2))
		return false;
	struct obs_source_frame o = {.width = i.ancho,
				     .height = i.alto,
				     .format = VIDEO_FORMAT_UYVY,
				     .timestamp = hora_obs(p->pts + retraso_us),
				     .full_range = i.completo != 0,
				     .data = {c->uyvy},
				     .linesize = {(uint32_t)i.ancho * 2}};
	video_format_get_parameters_for_format(i.bt601 ? VIDEO_CS_601 : VIDEO_CS_709,
					       o.full_range ? VIDEO_RANGE_FULL : VIDEO_RANGE_PARTIAL, o.format,
					       o.color_matrix, o.color_range_min, o.color_range_max);
	obs_source_output_video(r->fuente, &o);
	return true;
}

/* Para el registro: si la imagen fue fluida. */
struct cuenta {
	int64_t primera, ultima, mayor;
	unsigned long total;
};

static void contar(struct cuenta *k, int64_t hora_us)
{
	if (!k->total++)
		k->primera = hora_us;
	else if (hora_us - k->ultima > k->mayor)
		k->mayor = hora_us - k->ultima;
	k->ultima = hora_us;
}

/* Recibe hasta que se corte, llegue algo que no vale o haya que parar. */
static void recibir(struct receptor *r, SOCKET s)
{
	struct saludo hola;
	if (!transferir(s, &hola, sizeof(hola), false, &r->parar))
		return;
	if (memcmp(hola.marca, "NFXL", 4)) {
		avisar(r, "En esa dirección no hay un envío de NeoFX Link.");
		return;
	}
	if (hola.version != VERSION_RED && hola.version != VERSION_CPU) {
		avisar(r, "Las versiones de NeoFX Link no coinciden: actualiza el PC más antiguo.");
		return;
	}

	const bool cpu = hola.version == VERSION_CPU;
	struct por_cpu vmx = {0};
	AVCodecContext *c = cpu ? NULL : abrir_descompresor();
	AVPacket *p = av_packet_alloc();
	AVFrame *f = av_frame_alloc(), *copia = av_frame_alloc();
	bool anotado = false;
	struct cuenta k = {0};
	struct espera e = {0};
	while ((cpu || c) && p && f && copia) {
		struct cabecera cab;
		if (!transferir(s, &cab, sizeof(cab), false, &r->parar))
			break;
		/* El tamaño viene de la red: se comprueba antes de reservar. */
		if (!cab.tam || cab.tam > MAX_FOTOGRAMA) {
			avisar(r, "Ha llegado un dato que no vale; se vuelve a conectar.");
			break;
		}
		if (av_new_packet(p, (int)cab.tam) < 0)
			break;
		if (!transferir(s, p->data, cab.tam, false, &r->parar))
			break;
		if (cab.tipo == AUDIO) {
			entregar_audio(r, p->data, cab.tam - cab.tam % AUDIO_MUESTRA, cab.hora_us);
			av_packet_unref(p);
			medir_retraso(&e, cab.hora_us);
			continue;
		}
		p->pts = cab.hora_us;
		if (cab.tipo == VIDEO_COMPLETO)
			p->flags |= AV_PKT_FLAG_KEY;
		const int64_t salto = cab.hora_us - e.ultima_imagen;
		if (salto > 0 && salto < 100000)
			e.intervalo = salto;
		e.ultima_imagen = cab.hora_us;
		AVPacket *guardado = av_packet_clone(p);
		av_packet_unref(p);
		if (!guardado)
			break;
		e.cola[(e.primero + e.n++) % MAX_ESPERA] = guardado;
		int manual = e.intervalo ? (int)((r->retraso_ms * 1000LL + e.intervalo / 2) / e.intervalo) : 0;
		if (manual > MAX_ESPERA - MAX_AUTO)
			manual = MAX_ESPERA - MAX_AUTO;
		while (e.n > e.retener + manual) {
			AVPacket **sale = &e.cola[e.primero];
			if (cpu) {
				if (entregar_cpu(r, &vmx, *sale, manual * e.intervalo)) {
					avisar(r, NULL);
					if (!anotado)
						blog(LOG_INFO, "[neofx-link] recibiendo %dx%d, descompresión por CPU (VMX)",
						     vmx.ancho, vmx.alto);
					anotado = true;
					contar(&k, (*sale)->pts);
				}
			} else {
				/* si viene dañado, se sigue hasta la siguiente imagen completa */
				avcodec_send_packet(c, *sale);
			}
			av_packet_free(sale);
			e.primero = (e.primero + 1) % MAX_ESPERA;
			e.n--;
			while (c && avcodec_receive_frame(c, f) >= 0) {
				const bool en_grafica = f->format == AV_PIX_FMT_D3D11;
				AVFrame *ver = f;
				if (en_grafica) {
					/* shortcut: copia a memoria, algo de CPU; evitarla si las mediciones lo piden. */
					av_frame_unref(copia);
					if (av_hwframe_transfer_data(copia, f, 0) < 0 || av_frame_copy_props(copia, f) < 0)
						continue;
					copia->width = f->width;
					copia->height = f->height;
					ver = copia;
				}
				if (!entregar(r, ver, f->pts, manual * e.intervalo)) {
					avisar(r, "El otro PC envía un formato de color que no se puede mostrar.");
					continue;
				}
				avisar(r, NULL);
				if (!anotado)
					blog(LOG_INFO, "[neofx-link] recibiendo %dx%d, descompresión por %s", f->width,
					     f->height, en_grafica ? "gráfica" : "CPU");
				anotado = true;
				contar(&k, f->pts);
			}
		}
	}
	for (int i = 0; i < MAX_ESPERA; i++)
		av_packet_free(&e.cola[i]);
	if (k.total)
		blog(LOG_INFO, "[neofx-link] %lu fotogramas en %.1f s; mayor hueco, %.0f ms", k.total,
		     (k.ultima - k.primera) / 1e6, k.mayor / 1e3);
	cerrar_cpu(&vmx);
	av_frame_free(&copia);
	av_frame_free(&f);
	av_packet_free(&p);
	avcodec_free_context(&c);
}

static DWORD WINAPI hilo_receptor(void *datos)
{
	struct receptor *r = datos;
	while (!r->parar) {
		SOCKET s = conectar(r);
		if (s != INVALID_SOCKET) {
			recibir(r, s);
			closesocket(s);
			obs_source_output_video(r->fuente, NULL); /* mejor sin imagen que congelada */
		} else if (!r->parar) {
			avisar(r, "No veo el otro PC: comprueba que tiene el envío activado.");
		}
		for (int i = 0; i < 1000 / PASO_MS && !r->parar; i++)
			Sleep(PASO_MS);
	}
	return 0;
}

static void detener(struct receptor *r)
{
	if (!r->hilo)
		return;
	InterlockedExchange(&r->parar, 1);
	WaitForSingleObject(r->hilo, INFINITE);
	CloseHandle(r->hilo);
	r->hilo = NULL;
}

/* La fuente de audio que haya, con una referencia que hay que soltar. */
static obs_source_t *tomar_audio(void)
{
	AcquireSRWLockShared(&audio_cerrojo);
	obs_source_t *a = audio_aparte ? obs_source_get_ref(audio_aparte) : NULL;
	ReleaseSRWLockShared(&audio_cerrojo);
	return a;
}

struct pareja {
	const char *video;
	obs_source_t *audio;
};

static bool poner_en_escena(void *p, obs_source_t *fuente)
{
	const struct pareja *par = p;
	obs_scene_t *escena = obs_scene_from_source(fuente);
	if (escena && obs_scene_find_source_recursive(escena, par->video) &&
	    !obs_scene_find_source_recursive(escena, obs_source_get_name(par->audio)))
		obs_scene_add(escena, par->audio);
	return true;
}

/* En el hilo de la interfaz: crea la fuente de audio y la pone en cada escena donde esté el vídeo. */
static void crear_audio(void *video)
{
	obs_source_t *a = tomar_audio();
	if (!a)
		a = obs_source_create("neofx_link_audio", "NeoFX: audio de otro PC", NULL, NULL);
	if (a) {
		struct pareja par = {obs_source_get_name(video), a};
		obs_enum_scenes(poner_en_escena, &par);
		obs_source_release(a);
	}
	obs_source_release(video);
}

static void quitar_audio(void *nada)
{
	(void)nada;
	obs_source_t *a = tomar_audio();
	if (a) {
		obs_source_remove(a);
		obs_source_release(a);
	}
}

static void fuente_actualizar(void *datos, obs_data_t *ajustes)
{
	struct receptor *r = datos;
	const char *ip = obs_data_get_string(ajustes, "ip");
	const LONG aparte = obs_data_get_bool(ajustes, "audio_aparte");
	/* Solo cuando cambia: al cargar OBS la fuente de audio ya viene en la colección de escenas. */
	if (InterlockedExchange(&r->aparte, aparte) != aparte) {
		obs_source_set_audio_active(r->fuente, !aparte);
		obs_source_t *video = aparte ? obs_source_get_ref(r->fuente) : NULL;
		if (video)
			obs_queue_task(OBS_TASK_UI, crear_audio, video, false);
		else if (!aparte)
			obs_queue_task(OBS_TASK_UI, quitar_audio, NULL, false);
	}
	const long long ms = obs_data_get_int(ajustes, "retraso");
	InterlockedExchange(&r->retraso_ms, ms < 0 ? 0 : ms > MAX_RETRASO ? MAX_RETRASO : (LONG)ms);
	if (!strncmp(r->ip, ip, sizeof(r->ip) - 1))
		return;
	detener(r);
	snprintf(r->ip, sizeof(r->ip), "%s", ip);
	r->aviso = NULL;
	if (!r->ip[0])
		return;
	r->parar = 0;
	r->hilo = CreateThread(NULL, 0, hilo_receptor, r, 0, NULL);
}

static const char *fuente_nombre(void *p)
{
	(void)p;
	return "NeoFX: recibir de otro PC";
}

static void *fuente_crear(obs_data_t *ajustes, obs_source_t *fuente)
{
	struct receptor *r = bzalloc(sizeof(*r));
	r->fuente = fuente;
	InitializeSRWLock(&r->cerrojo);
	obs_source_set_async_unbuffered(fuente, true);
	r->aparte = obs_data_get_bool(ajustes, "audio_aparte");
	obs_source_set_audio_active(fuente, !r->aparte);
	fuente_actualizar(r, ajustes);
	return r;
}

static void fuente_destruir(void *datos)
{
	detener(datos);
	bfree(datos);
}

/* Vuelve a preguntar por la red. Quien no salga en la lista puede escribir la IP a mano. */
static void llenar_lista(obs_property_t *lista)
{
	struct envio envios[MAX_ENVIOS];
	const int n = buscar_envios(envios, MAX_ENVIOS, 300);
	obs_property_list_clear(lista);
	for (int i = 0; i < n; i++) /* se guarda el texto que se ve: el nombre */
		obs_property_list_add_string(lista, envios[i].nombre, envios[i].nombre);
}

static bool al_actualizar_lista(obs_properties_t *props, obs_property_t *boton, void *datos)
{
	(void)boton;
	(void)datos;
	llenar_lista(obs_properties_get(props, "ip"));
	return true;
}

static obs_properties_t *fuente_propiedades(void *datos)
{
	struct receptor *r = datos;
	obs_properties_t *p = obs_properties_create();
	llenar_lista(obs_properties_add_list(p, "ip", "Señal (o IP del otro PC)", OBS_COMBO_TYPE_EDITABLE,
					     OBS_COMBO_FORMAT_STRING));
	obs_properties_add_button2(p, "buscar", "Actualizar la lista", al_actualizar_lista, NULL);
	obs_property_t *retraso = obs_properties_add_int_slider(p, "retraso", "Retraso del vídeo", 0, MAX_RETRASO, 5);
	obs_property_int_set_suffix(retraso, " ms");
	obs_properties_add_bool(p, "audio_aparte", "Fuente de audio independiente");
	if (r) {
		AcquireSRWLockShared(&r->cerrojo);
		if (r->aviso)
			obs_properties_add_text(p, "aviso", r->aviso, OBS_TEXT_INFO);
		ReleaseSRWLockShared(&r->cerrojo);
	}
	return p;
}

struct obs_source_info info_recibir = {
	.id = "neofx_link_recibir",
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE,
	.icon_type = OBS_ICON_TYPE_CUSTOM,
	.get_dark_icon = neofx_icono,
	.get_light_icon = neofx_icono,
	.get_name = fuente_nombre,
	.create = fuente_crear,
	.destroy = fuente_destruir,
	.update = fuente_actualizar,
	.get_properties = fuente_propiedades,
};

/* La fuente de audio no conecta con nada: solo presta su sitio en el mezclador. */
static const char *audio_nombre(void *p)
{
	(void)p;
	return "NeoFX: audio de otro PC";
}

static void *audio_crear(obs_data_t *ajustes, obs_source_t *fuente)
{
	(void)ajustes;
	AcquireSRWLockExclusive(&audio_cerrojo);
	audio_aparte = fuente;
	ReleaseSRWLockExclusive(&audio_cerrojo);
	return fuente;
}

static void audio_destruir(void *fuente)
{
	AcquireSRWLockExclusive(&audio_cerrojo);
	if (audio_aparte == fuente)
		audio_aparte = NULL;
	ReleaseSRWLockExclusive(&audio_cerrojo);
}

static obs_properties_t *audio_propiedades(void *datos)
{
	(void)datos;
	obs_properties_t *p = obs_properties_create();
	obs_properties_add_text(p, "info",
				"Aquí llega el sonido de «NeoFX: recibir de otro PC». Se quita desmarcando en ella "
				"«Fuente de audio independiente».",
				OBS_TEXT_INFO);
	return p;
}

struct obs_source_info info_audio = {
	.id = "neofx_link_audio",
	.type = OBS_SOURCE_TYPE_INPUT,
	/* CAP_DISABLED: no sale en «Fuentes → +»; solo la crea el interruptor. */
	.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE | OBS_SOURCE_CAP_DISABLED,
	.icon_type = OBS_ICON_TYPE_CUSTOM,
	.get_dark_icon = neofx_icono,
	.get_light_icon = neofx_icono,
	.get_name = audio_nombre,
	.create = audio_crear,
	.destroy = audio_destruir,
	.get_properties = audio_propiedades,
};
