/* El PC de juego: espera a un receptor, comprime con la gráfica y envía.
 *
 * Hilos: `servidor` atiende la red y crea y destruye el codificador; el codificador entrega los
 * paquetes en su propio hilo, que nunca espera a la red: solo los copia a una cola corta. */
#include "red.h"
#include "../neofx-video/panel.h"
#include "vmx.h"
#include <media-io/audio-io.h>
#include <sys/stat.h>
#include <util/platform.h>
#include <stdio.h>

#define CODIFICADOR "obs_nvenc_h264_tex"
#define COLA 8
#define COLA_AUDIO 16 /* trozos de unos 21 ms */
#define CADENA2(x) #x
#define CADENA(x) CADENA2(x)

HANDLE estilos_poner(ULONG_PTR *activo); /* en aviso.c */
void estilos_quitar(HANDLE ctx, ULONG_PTR activo);
int aviso_buscar(void);
void aviso_ofrecer(void);

struct paquete {
	struct cabecera c;
	uint8_t *datos;
};

static struct paquete cola[COLA];
static size_t primero, pendientes;
static bool saltando; /* se descartó algo: nada vale hasta la siguiente imagen completa */
static struct paquete audios[COLA_AUDIO];
static size_t primer_audio, audios_pendientes;
static SRWLOCK cerrojo = SRWLOCK_INIT;
static HANDLE hay_paquete, hilo;
static SOCKET escucha = INVALID_SOCKET;
static volatile LONG parar, fallo;
static char receptor[INET_ADDRSTRLEN]; /* protegida por `cerrojo`; vacía si no hay nadie */
static const wchar_t *volatile ultimo_error; /* lo que la ventana enseña en rojo */
static bool por_cpu; /* solo cambia con el envío parado */

/* Con `cerrojo` tomado. */
static void vaciar(void)
{
	for (; pendientes; pendientes--, primero = (primero + 1) % COLA)
		bfree(cola[primero].datos);
	for (; audios_pendientes; audios_pendientes--, primer_audio = (primer_audio + 1) % COLA_AUDIO)
		bfree(audios[primer_audio].datos);
}

/* ---------- Salida de OBS: recibe lo que sale del codificador ---------- */

static const char *salida_nombre(void *p)
{
	(void)p;
	return "NeoFX: enviar a otro PC";
}

static void *salida_crear(obs_data_t *ajustes, obs_output_t *salida)
{
	(void)ajustes;
	return salida;
}

static void salida_destruir(void *p)
{
	(void)p;
}

static bool salida_arrancar(void *p)
{
	return obs_output_can_begin_data_capture(p, 0) && obs_output_initialize_encoders(p, 0) &&
	       obs_output_begin_data_capture(p, 0);
}

static void salida_parar(void *p, uint64_t ts)
{
	(void)ts;
	obs_output_end_data_capture(p);
}

/* Copia una imagen ya comprimida a la cola, o la descarta si la red va atrasada. */
static void encolar(const uint8_t *datos, size_t tam, bool completa, int64_t hora_us)
{
	AcquireSRWLockExclusive(&cerrojo);
	if (pendientes == COLA) { /* solo el vídeo: el audio tiene su propia cola */
		for (; pendientes; pendientes--, primero = (primero + 1) % COLA)
			bfree(cola[primero].datos);
		saltando = true;
	}
	if (completa)
		saltando = false;
	if (!saltando) {
		struct paquete *n = &cola[(primero + pendientes++) % COLA];
		n->c = (struct cabecera){(uint32_t)tam, completa ? VIDEO_COMPLETO : VIDEO, hora_us};
		n->datos = bmemdup(datos, tam);
	}
	ReleaseSRWLockExclusive(&cerrojo);
	SetEvent(hay_paquete);
}

static void salida_paquete(void *p, struct encoder_packet *paquete)
{
	(void)p;
	if (!paquete || paquete->size > MAX_FOTOGRAMA) {
		InterlockedExchange(&fallo, 1);
		return;
	}
	encolar(paquete->data, paquete->size, paquete->keyframe, paquete->sys_dts_usec);
}

/* ---------- La salida del modo CPU: recibe las imágenes sin comprimir ---------- */

struct salida_cpu {
	obs_output_t *salida;
	VMX_INSTANCE *vmx;
	struct imagen_vmx imagen;
	uint8_t *paquete; /* `imagen` seguida de lo comprimido */
};

static void *cpu_crear(obs_data_t *ajustes, obs_output_t *salida)
{
	(void)ajustes;
	struct salida_cpu *c = bzalloc(sizeof(*c));
	c->salida = salida;
	return c;
}

static void cpu_destruir(void *p)
{
	struct salida_cpu *c = p;
	if (c->vmx)
		VMX_Destroy(c->vmx);
	bfree(c->paquete);
	bfree(c);
}

static bool cpu_arrancar(void *p)
{
	struct salida_cpu *c = p;
	if (!obs_output_can_begin_data_capture(c->salida, 0))
		return false;
	const struct video_output_info *v = video_output_get_info(obs_output_video(c->salida));
	const bool bt601 = v->colorspace == VIDEO_CS_601, completo = v->range == VIDEO_RANGE_FULL;
	const VMX_SIZE tamano = {(int)v->width, (int)v->height};
	c->vmx = VMX_Create(tamano, VMX_PERFIL, bt601 ? VMX_BT601 : VMX_BT709);
	if (!c->vmx)
		return false;
	c->imagen = (struct imagen_vmx){(uint16_t)v->width, (uint16_t)v->height, bt601, completo, {0}};
	c->paquete = bmalloc(MAX_FOTOGRAMA);
	/* shortcut: NV12 como el lienzo habitual de OBS; con un lienzo en HDR los colores saldrían apagados. */
	const struct video_scale_info formato = {VIDEO_FORMAT_NV12, v->width, v->height, v->range, v->colorspace};
	obs_output_set_video_conversion(c->salida, &formato);
	return obs_output_begin_data_capture(c->salida, 0);
}

static void cpu_parar(void *p, uint64_t ts)
{
	(void)ts;
	obs_output_end_data_capture(((struct salida_cpu *)p)->salida);
}

/* En el hilo de vídeo de OBS: comprimir son 1-2 ms; a la red no se espera. */
static void cpu_imagen(void *p, struct video_data *d)
{
	struct salida_cpu *c = p;
	const size_t cab = sizeof(c->imagen);
	if (VMX_EncodeNV12(c->vmx, d->data[0], (int)d->linesize[0], d->data[1], (int)d->linesize[1], 0))
		return;
	const int n = VMX_SaveTo(c->vmx, c->paquete + cab, (int)(MAX_FOTOGRAMA - cab));
	if (n <= 0) {
		InterlockedExchange(&fallo, 1);
		return;
	}
	memcpy(c->paquete, &c->imagen, cab);
	encolar(c->paquete, cab + (size_t)n, true, (int64_t)(d->timestamp / 1000));
}

struct obs_output_info info_salida_cpu = {
	.id = "neofx_link_salida_cpu",
	.flags = OBS_OUTPUT_VIDEO,
	.get_name = salida_nombre,
	.create = cpu_crear,
	.destroy = cpu_destruir,
	.start = cpu_arrancar,
	.stop = cpu_parar,
	.raw_video = cpu_imagen,
};

/* En el hilo de audio de OBS: copiar y salir. */
static void al_audio(void *p, size_t mezcla, struct audio_data *d)
{
	(void)p;
	(void)mezcla;
	const uint32_t tam = d->frames * AUDIO_MUESTRA;
	AcquireSRWLockExclusive(&cerrojo);
	if (audios_pendientes == COLA_AUDIO) {
		bfree(audios[primer_audio].datos);
		primer_audio = (primer_audio + 1) % COLA_AUDIO;
		audios_pendientes--;
	}
	struct paquete *n = &audios[(primer_audio + audios_pendientes++) % COLA_AUDIO];
	n->c = (struct cabecera){tam, AUDIO, (int64_t)(d->timestamp / 1000)};
	n->datos = bmemdup(d->data[0], tam);
	ReleaseSRWLockExclusive(&cerrojo);
	SetEvent(hay_paquete);
}

struct obs_output_info info_salida = {
	.id = "neofx_link_salida",
	.flags = OBS_OUTPUT_VIDEO | OBS_OUTPUT_ENCODED,
	.encoded_video_codecs = "h264",
	.get_name = salida_nombre,
	.create = salida_crear,
	.destroy = salida_destruir,
	.start = salida_arrancar,
	.stop = salida_parar,
	.encoded_packet = salida_paquete,
};

/* ---------- Red ---------- */

static obs_encoder_t *crear_codificador(void)
{
	obs_data_t *a = obs_data_create();
	obs_data_set_string(a, "rate_control", "CBR");
	obs_data_set_int(a, "bitrate", 80000);
	obs_data_set_string(a, "preset", "p1");
	obs_data_set_string(a, "tune", "ull");
	obs_data_set_string(a, "multipass", "disabled");
	obs_data_set_int(a, "bf", 0);
	obs_data_set_bool(a, "lookahead", false);
	obs_data_set_bool(a, "repeat_headers", true);
	obs_data_set_int(a, "keyint_sec", 2);
	obs_encoder_t *c = obs_video_encoder_create(CODIFICADOR, "neofx_link", a, NULL);
	obs_data_release(a);
	return c;
}

/* Envía a un receptor ya conectado hasta que se vaya o haya que parar. */
static void atender(SOCKET s)
{
	struct saludo hola = {{'N', 'F', 'X', 'L'}, por_cpu ? VERSION_CPU : VERSION_RED};
	if (!transferir(s, &hola, sizeof(hola), true, &parar))
		return;

	AcquireSRWLockExclusive(&cerrojo);
	vaciar();
	saltando = false;
	ReleaseSRWLockExclusive(&cerrojo);
	InterlockedExchange(&fallo, 0);

	/* Nuevo en cada conexión: así lo primero que llega es siempre una imagen completa. */
	obs_encoder_t *codificador = por_cpu ? NULL : crear_codificador();
	obs_output_t *salida = obs_output_create(por_cpu ? "neofx_link_salida_cpu" : "neofx_link_salida",
						 "neofx_link", NULL, NULL);
	if (codificador) {
		obs_encoder_set_video(codificador, obs_get_video());
		obs_output_set_video_encoder(salida, codificador);
	}
	if (!obs_output_start(salida)) {
		const char *error = codificador ? obs_encoder_get_last_error(codificador) : NULL;
		blog(LOG_ERROR, "[neofx-link] no arranca el envío: %s", error ? error : "sin detalle");
		ultimo_error = por_cpu ? L"No arranca el envío por CPU. El registro de OBS dice por qué."
				       : L"No arranca el codificador de la gráfica. El registro de OBS dice por qué.";
		Sleep(1000); /* el receptor reintenta; que no sea sin pausa */
	}
	else
		ultimo_error = NULL;
	/* La pista 1: lo mismo que se oiría al emitir desde este PC. */
	const struct audio_convert_info formato = {AUDIO_HZ, AUDIO_FORMAT_16BIT, SPEAKERS_STEREO, false};
	const bool con_audio = obs_output_active(salida) &&
			       audio_output_connect(obs_get_audio(), 0, &formato, al_audio, NULL);

	while (!parar && !fallo && obs_output_active(salida)) {
		fd_set f;
		FD_ZERO(&f);
		FD_SET(s, &f);
		struct timeval ya = {0, 0};
		if (select(0, &f, NULL, NULL, &ya) > 0) /* el receptor no manda nada: se ha ido */
			break;

		struct paquete p = {0};
		AcquireSRWLockExclusive(&cerrojo);
		if (audios_pendientes) { /* el audio primero */
			p = audios[primer_audio];
			primer_audio = (primer_audio + 1) % COLA_AUDIO;
			audios_pendientes--;
		} else if (pendientes) {
			p = cola[primero];
			primero = (primero + 1) % COLA;
			pendientes--;
		}
		ReleaseSRWLockExclusive(&cerrojo);
		if (!p.datos) {
			WaitForSingleObject(hay_paquete, PASO_MS);
			continue;
		}
		const bool bien = transferir(s, &p.c, sizeof(p.c), true, &parar) &&
				  transferir(s, p.datos, p.c.tam, true, &parar);
		bfree(p.datos);
		if (!bien)
			break;
	}

	if (con_audio)
		audio_output_disconnect(obs_get_audio(), 0, al_audio, NULL);
	obs_output_stop(salida);
	obs_output_release(salida); /* espera a que el codificador suelte la salida */
	obs_encoder_release(codificador);
	AcquireSRWLockExclusive(&cerrojo);
	vaciar();
	ReleaseSRWLockExclusive(&cerrojo);
}

static DWORD WINAPI servidor(void *p)
{
	(void)p;
	while (!parar) {
		if (esperar_red(escucha, false) <= 0)
			continue;
		struct sockaddr_in quien;
		int largo = sizeof(quien);
		SOCKET s = accept(escucha, (struct sockaddr *)&quien, &largo);
		if (s == INVALID_SOCKET)
			continue;
		sin_bloqueo(s);
		const BOOL si = 1;
		setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&si, sizeof(si));
		AcquireSRWLockExclusive(&cerrojo);
		inet_ntop(AF_INET, &quien.sin_addr, receptor, sizeof(receptor));
		blog(LOG_INFO, "[neofx-link] conectado: %s", receptor);
		ReleaseSRWLockExclusive(&cerrojo);
		atender(s);
		closesocket(s);
		AcquireSRWLockExclusive(&cerrojo);
		receptor[0] = 0;
		ReleaseSRWLockExclusive(&cerrojo);
		blog(LOG_INFO, "[neofx-link] desconectado");
	}
	return 0;
}

void enviar_parar(void)
{
	if (!hilo)
		return;
	InterlockedExchange(&parar, 1);
	SetEvent(hay_paquete);
	WaitForSingleObject(hilo, INFINITE);
	CloseHandle(hilo);
	CloseHandle(hay_paquete);
	closesocket(escucha);
	anuncio_parar();
	hilo = hay_paquete = NULL;
	escucha = INVALID_SOCKET;
}

static const wchar_t *abrir_envio(void)
{
	if (hilo)
		return NULL;
	if (!por_cpu && !obs_encoder_get_display_name(CODIFICADOR))
		return L"Este PC no puede comprimir con la gráfica: elige CPU.";

	struct sockaddr_in aqui = {.sin_family = AF_INET, .sin_port = htons(PUERTO)};
	const BOOL si = 1;
	escucha = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	setsockopt(escucha, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&si, sizeof(si));
	if (bind(escucha, (struct sockaddr *)&aqui, sizeof(aqui)) || listen(escucha, 1)) {
		closesocket(escucha);
		escucha = INVALID_SOCKET;
		return L"No se puede abrir el envío: otro programa (¿otro OBS?) ya usa el puerto.";
	}
	sin_bloqueo(escucha);
	parar = 0;
	hay_paquete = CreateEventW(NULL, FALSE, FALSE, NULL);
	hilo = CreateThread(NULL, 0, servidor, NULL, 0, NULL);
	anuncio_iniciar();
	return NULL;
}

/* NULL si queda a la espera; si no, por qué no se puede. */
static const wchar_t *enviar_activar(void)
{
	ultimo_error = abrir_envio();
	return ultimo_error;
}

/* Como en NDI: lo que se activó en el menú sigue activado al volver a abrir OBS. */
static void recordar(bool activo)
{
	char *carpeta = obs_module_config_path("");
	char *ruta = obs_module_config_path("enviar.txt");
	if (carpeta && ruta) {
		os_mkdirs(carpeta);
		if (activo)
			os_quick_write_utf8_file(ruta, "1", 1, false);
		else
			os_unlink(ruta);
	}
	bfree(carpeta);
	bfree(ruta);
}

/* GPU o CPU: lo elegido la última vez; si nunca se eligió, GPU cuando se puede. */
static void leer_modo(void)
{
	char *ruta = obs_module_config_path("modo.txt");
	char *texto = ruta ? os_quick_read_utf8_file(ruta) : NULL;
	por_cpu = texto ? !strncmp(texto, "cpu", 3) : !obs_encoder_get_display_name(CODIFICADOR);
	bfree(texto);
	bfree(ruta);
}

static void elegir_modo(bool cpu)
{
	if (cpu == por_cpu)
		return;
	const bool enviando = hilo != NULL;
	enviar_parar(); /* el otro PC reconecta solo y detecta el modo */
	por_cpu = cpu;
	if (enviando)
		enviar_activar();
	else
		ultimo_error = NULL;
	char *carpeta = obs_module_config_path("");
	char *ruta = obs_module_config_path("modo.txt");
	if (carpeta && ruta) {
		os_mkdirs(carpeta);
		os_quick_write_utf8_file(ruta, cpu ? "cpu" : "gpu", 3, false);
	}
	bfree(carpeta);
	bfree(ruta);
}

void enviar_restaurar(void)
{
	leer_modo();
	char *ruta = obs_module_config_path("enviar.txt");
	if (ruta && os_file_exists(ruta)) {
		const wchar_t *error = enviar_activar(); /* sin ventanas al arrancar: queda en el registro */
		blog(error ? LOG_WARNING : LOG_INFO, "[neofx-link] envío %s",
		     error ? "no se ha podido reactivar" : "activado solo");
	}
	bfree(ruta);
}

/* Para las pruebas, que no tienen menú. */
void enviar_proc(void *p, calldata_t *cd)
{
	(void)p;
	bool cpu;
	if (calldata_get_bool(cd, "cpu", &cpu))
		por_cpu = cpu;
	if (calldata_bool(cd, "activar"))
		enviar_activar();
	else
		enviar_parar();
	calldata_set_bool(cd, "activo", hilo != NULL);
}

/* Las IPv4 de este PC, una por línea. */
static void mis_ips(wchar_t *texto, size_t n)
{
	char equipo[256];
	struct addrinfo pide = {.ai_family = AF_INET}, *lista = NULL;
	texto[0] = 0;
	if (gethostname(equipo, sizeof(equipo)) || getaddrinfo(equipo, NULL, &pide, &lista))
		return;
	for (struct addrinfo *a = lista; a; a = a->ai_next) {
		char ip[INET_ADDRSTRLEN];
		inet_ntop(AF_INET, &((struct sockaddr_in *)a->ai_addr)->sin_addr, ip, sizeof(ip));
		const size_t usado = wcslen(texto);
		_snwprintf(texto + usado, n - usado - 1, L"    %hs\n", ip);
		texto[n - 1] = 0;
	}
	freeaddrinfo(lista);
}

/* ---------- La ventana de Herramientas ---------- */

#define VERDE RGB(22, 140, 60)
#define NARANJA RGB(200, 110, 0)
#define ROJO RGB(200, 30, 30)
enum { ID_ESTADO = 101, ID_BOTON, ID_ACTUALIZAR, ID_GPU, ID_CPU };

struct ventana {
	HFONT normal, grande, media;
	HICON logo;
	COLORREF color;
	wchar_t estado[256];
};

/* Pone el estado, su color y el texto del botón; se llama al abrir y cada medio segundo. */
static void refrescar(HWND w, struct ventana *v)
{
	wchar_t estado[256];
	const wchar_t *error = ultimo_error;
	COLORREF color = NARANJA;
	AcquireSRWLockShared(&cerrojo);
	if (error) {
		_snwprintf(estado, 255, L"●  Error: %ls", error);
		color = ROJO;
	} else if (!hilo) {
		wcscpy(estado, L"●  Envío parado");
	} else if (receptor[0]) {
		_snwprintf(estado, 255, L"●  En línea: enviando a %hs", receptor);
		color = VERDE;
	} else {
		wcscpy(estado, L"●  Esperando al otro PC");
	}
	ReleaseSRWLockShared(&cerrojo);
	estado[255] = 0;
	if (color == v->color && !wcscmp(estado, v->estado))
		return; /* sin cambios no se repinta, para que no parpadee */
	v->color = color;
	wcscpy(v->estado, estado);
	SetDlgItemTextW(w, ID_ESTADO, estado);
	SetDlgItemTextW(w, ID_BOTON, hilo ? L"Parar el envío" : L"Activar el envío");
}

static void montar(HWND w, struct ventana *v)
{
	HDC dc = GetDC(w);
	const int ppp = GetDeviceCaps(dc, LOGPIXELSY);
	ReleaseDC(w, dc);
#define E(x) MulDiv((x), ppp, 96)
	v->normal = CreateFontW(-E(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
	v->media = CreateFontW(-E(16), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
	v->grande = CreateFontW(-E(24), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

	/* El logo va en la carpeta de datos del plugin. */
	char *ruta = obs_module_file("neofx.ico");
	wchar_t ruta_w[MAX_PATH];
	if (ruta && MultiByteToWideChar(CP_UTF8, 0, ruta, -1, ruta_w, MAX_PATH))
		v->logo = LoadImageW(NULL, ruta_w, IMAGE_ICON, E(72), E(72), LR_LOADFROMFILE);
	bfree(ruta);

	wchar_t ips[512], texto[768];
	mis_ips(ips, 512);
	_snwprintf(texto, 767, L"IP de este PC:\n%ls", ips);
	texto[767] = 0;
	int lineas = 1;
	for (const wchar_t *p = texto; *p; p++)
		lineas += *p == L'\n';
	const int alto_ips = lineas * 20;

	const struct {
		const wchar_t *clase, *texto;
		DWORD estilo;
		int x, y, cx, cy, id;
		HFONT fuente;
	} piezas[] = {
		{L"STATIC", L"", SS_ICON, 24, 18, 72, 72, PANEL_CABECERA, v->normal},
		{L"STATIC", L"NeoFX: Link", 0, 112, 26, 320, 34, PANEL_CABECERA, v->grande},
		{L"STATIC", L"Versión " CADENA(NEOFX_VER) L"  ·  Pira Gaming", 0, 112, 62, 320, 22, PANEL_CABECERA, v->normal},
		{L"STATIC", L"", 0, 24, 122, 412, 46, ID_ESTADO, v->media},
		{L"STATIC", L"Enviar por:", 0, 24, 176, 90, 22, 0, v->media},
		{L"BUTTON", L"GPU", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, 124, 176, 70, 22, ID_GPU, v->normal},
		{L"BUTTON", L"CPU", BS_AUTORADIOBUTTON, 204, 176, 70, 22, ID_CPU, v->normal},
		{L"STATIC",
		 obs_encoder_get_display_name(CODIFICADOR)
			 ? L"GPU: gasta menos procesador. Recomendado en este PC.\n"
			   L"CPU: deja libre el codificador de la gráfica."
			 : L"Este PC no tiene una NVIDIA con NVENC: se envía con el procesador.",
		 0, 24, 204, 412, 44, 0, v->normal},
		{L"STATIC", texto, WS_GROUP, 24, 256, 412, alto_ips, 0, v->normal},
		{L"STATIC", L"En el otro PC: Fuentes → + → «NeoFX: recibir de otro PC» y elige este PC en la lista.\n\n"
			    L"Una vez activado, el envío arranca solo cada vez que abras OBS.",
		 0, 24, 260 + alto_ips, 412, 80, 0, v->normal},
		{L"BUTTON", L"Buscar actualizaciones", WS_TABSTOP, 24, 352 + alto_ips, 160, 32, ID_ACTUALIZAR, v->normal},
		{L"BUTTON", L"", BS_DEFPUSHBUTTON | WS_TABSTOP, 192, 352 + alto_ips, 140, 32, ID_BOTON, v->normal},
		{L"BUTTON", L"Cerrar", WS_TABSTOP, 342, 352 + alto_ips, 94, 32, IDCANCEL, v->normal},
	};
	for (size_t i = 0; i < sizeof(piezas) / sizeof(piezas[0]); i++) {
		HWND h = CreateWindowExW(0, piezas[i].clase, piezas[i].texto, WS_CHILD | WS_VISIBLE | piezas[i].estilo,
					 E(piezas[i].x), E(piezas[i].y), E(piezas[i].cx), E(piezas[i].cy), w,
					 (HMENU)(INT_PTR)piezas[i].id, NULL, NULL);
		SendMessageW(h, WM_SETFONT, (WPARAM)piezas[i].fuente, FALSE);
		if (piezas[i].estilo == SS_ICON)
			SendMessageW(h, STM_SETICON, (WPARAM)v->logo, 0);
	}

	/* El tamaño es el del contenido; centrada sobre OBS. */
	CheckRadioButton(w, ID_GPU, ID_CPU, por_cpu ? ID_CPU : ID_GPU);
	EnableWindow(GetDlgItem(w, ID_GPU), obs_encoder_get_display_name(CODIFICADOR) != NULL);
	RECT r = {0, 0, E(460), E(402 + alto_ips)}, padre;
	AdjustWindowRectEx(&r, (DWORD)GetWindowLongPtrW(w, GWL_STYLE), FALSE, (DWORD)GetWindowLongPtrW(w, GWL_EXSTYLE));
	const int cx = r.right - r.left, cy = r.bottom - r.top;
	HWND dueno = GetParent(w);
	if (!dueno || !GetWindowRect(dueno, &padre))
		SystemParametersInfoW(SPI_GETWORKAREA, 0, &padre, 0);
	SetWindowPos(w, NULL, (padre.left + padre.right - cx) / 2, (padre.top + padre.bottom - cy) / 2, cx, cy,
		     SWP_NOZORDER);
#undef E
}

static INT_PTR CALLBACK al_dialogo(HWND w, UINT aviso, WPARAM wp, LPARAM lp)
{
	struct ventana *v = (struct ventana *)GetWindowLongPtrW(w, DWLP_USER);
	switch (aviso) {
	case WM_INITDIALOG:
		v = (struct ventana *)lp;
		SetWindowLongPtrW(w, DWLP_USER, (LONG_PTR)v);
		montar(w, v);
		refrescar(w, v);
		SetTimer(w, 1, 500, NULL);
		return TRUE;
	case WM_TIMER:
		refrescar(w, v);
		return TRUE;
	case WM_CTLCOLORDLG:
		return (INT_PTR)GetStockObject(WHITE_BRUSH);
	case WM_ERASEBKGND:
		panel_cabecera((HDC)wp, w, RGB(0, 150, 220));
		return TRUE;
	case WM_CTLCOLORSTATIC:
		if (GetDlgCtrlID((HWND)lp) == PANEL_CABECERA)
			return panel_color_cabecera((HDC)wp);
		SetBkMode((HDC)wp, TRANSPARENT);
		SetTextColor((HDC)wp, v && GetDlgCtrlID((HWND)lp) == ID_ESTADO ? v->color : RGB(30, 30, 30));
		return (INT_PTR)GetStockObject(WHITE_BRUSH);
	case WM_COMMAND:
		if (LOWORD(wp) == IDCANCEL) {
			EndDialog(w, 0);
		} else if (LOWORD(wp) == ID_GPU || LOWORD(wp) == ID_CPU) {
			elegir_modo(LOWORD(wp) == ID_CPU);
			refrescar(w, v);
		} else if (LOWORD(wp) == ID_BOTON) {
			if (hilo) {
				enviar_parar();
				ultimo_error = NULL;
				recordar(false);
			} else if (!enviar_activar()) {
				recordar(true);
			}
			refrescar(w, v);
		} else if (LOWORD(wp) == ID_ACTUALIZAR) {
			SetCursor(LoadCursor(NULL, IDC_WAIT));
			const int hay = aviso_buscar();
			SetCursor(LoadCursor(NULL, IDC_ARROW));
			if (hay > 0)
				EndDialog(w, 1); /* se ofrece ya sin esta ventana, que impediría cerrar OBS */
			else
				MessageBoxW(w,
					    hay ? L"No se ha podido consultar. Comprueba la conexión a Internet."
						: L"Tienes la última versión publicada: " CADENA(NEOFX_VER) L".",
					    L"NeoFX: Link", MB_OK | (hay ? MB_ICONWARNING : MB_ICONINFORMATION));
		}
		return TRUE;
	}
	return FALSE;
}

void enviar_menu(void *p)
{
	(void)p;
	/* Un diálogo vacío: las piezas se crean al abrirlo, a la escala de la pantalla. */
	static const struct {
		DLGTEMPLATE d;
		WORD menu, clase;
		wchar_t titulo[12];
	} plantilla __attribute__((aligned(4))) = {
		{WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0, 0, 0, 0, 100, 100}, 0, 0, L"NeoFX: Link"};

	struct ventana v = {0};
	ULONG_PTR activo = 0;
	HANDLE estilos = estilos_poner(&activo);
	const INT_PTR actualizar = DialogBoxIndirectParamW(NULL, &plantilla.d, GetActiveWindow(), al_dialogo, (LPARAM)&v);
	estilos_quitar(estilos, activo);
	DeleteObject(v.normal);
	DeleteObject(v.media);
	DeleteObject(v.grande);
	if (v.logo)
		DestroyIcon(v.logo);
	if (actualizar == 1)
		aviso_ofrecer();
}
