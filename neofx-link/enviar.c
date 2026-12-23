/* El PC de juego: espera a un receptor, comprime con la gráfica y envía.
 *
 * Hilos: `servidor` atiende la red y crea y destruye el codificador; el codificador entrega los
 * paquetes en su propio hilo, que nunca espera a la red: solo los copia a una cola corta. */
#include "red.h"
#include <media-io/audio-io.h>
#include <stdio.h>

#define CODIFICADOR "obs_nvenc_h264_tex"
#define COLA 8
#define COLA_AUDIO 16 /* trozos de unos 21 ms */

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

static void salida_paquete(void *p, struct encoder_packet *paquete)
{
	(void)p;
	if (!paquete || paquete->size > MAX_FOTOGRAMA) {
		InterlockedExchange(&fallo, 1);
		return;
	}
	AcquireSRWLockExclusive(&cerrojo);
	if (pendientes == COLA) { /* solo el vídeo: el audio tiene su propia cola */
		for (; pendientes; pendientes--, primero = (primero + 1) % COLA)
			bfree(cola[primero].datos);
		saltando = true;
	}
	if (paquete->keyframe)
		saltando = false;
	if (!saltando) {
		struct paquete *n = &cola[(primero + pendientes++) % COLA];
		n->c = (struct cabecera){(uint32_t)paquete->size, paquete->keyframe ? VIDEO_COMPLETO : VIDEO,
					 paquete->sys_dts_usec};
		n->datos = bmemdup(paquete->data, paquete->size);
	}
	ReleaseSRWLockExclusive(&cerrojo);
	SetEvent(hay_paquete);
}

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
	struct saludo hola = {{'N', 'F', 'X', 'L'}, VERSION_RED};
	if (!transferir(s, &hola, sizeof(hola), true, &parar))
		return;

	AcquireSRWLockExclusive(&cerrojo);
	vaciar();
	saltando = false;
	ReleaseSRWLockExclusive(&cerrojo);
	InterlockedExchange(&fallo, 0);

	/* Nuevo en cada conexión: así lo primero que llega es siempre una imagen completa. */
	obs_encoder_t *codificador = crear_codificador();
	obs_output_t *salida = obs_output_create("neofx_link_salida", "neofx_link", NULL, NULL);
	obs_encoder_set_video(codificador, obs_get_video());
	obs_output_set_video_encoder(salida, codificador);
	if (!obs_output_start(salida)) {
		const char *error = obs_encoder_get_last_error(codificador);
		blog(LOG_ERROR, "[neofx-link] no arranca el codificador: %s", error ? error : "sin detalle");
		Sleep(1000); /* el receptor reintenta; que no sea sin pausa */
	}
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
	hilo = hay_paquete = NULL;
	escucha = INVALID_SOCKET;
}

/* NULL si queda a la espera; si no, por qué no se puede. */
static const wchar_t *enviar_activar(void)
{
	if (hilo)
		return NULL;
	if (!obs_encoder_get_display_name(CODIFICADOR))
		return L"Este PC no puede comprimir con la gráfica: hace falta una NVIDIA con NVENC.";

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
	return NULL;
}

/* Para las pruebas, que no tienen menú. */
void enviar_proc(void *p, calldata_t *cd)
{
	(void)p;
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

void enviar_menu(void *p)
{
	(void)p;
	const wchar_t *titulo = L"NeoFX: enviar a otro PC";
	HWND ventana = GetActiveWindow();
	wchar_t ips[512], estado[128], texto[1024];
	mis_ips(ips, 512);
	if (hilo) {
		AcquireSRWLockShared(&cerrojo);
		if (receptor[0])
			_snwprintf(estado, 128, L"Enviando a %hs", receptor);
		else
			wcscpy(estado, L"Esperando al otro PC");
		ReleaseSRWLockShared(&cerrojo);
	} else {
		wcscpy(estado, L"El envío está parado");
	}
	_snwprintf(texto, 1024, L"%ls.\n\nIP de este PC:\n%ls\n%ls", estado, ips,
		   hilo ? L"¿Parar el envío?" : L"¿Activar el envío?");
	texto[1023] = 0;
	if (MessageBoxW(ventana, texto, titulo, MB_YESNO | MB_ICONQUESTION) != IDYES)
		return;
	if (hilo) {
		enviar_parar();
		return;
	}
	const wchar_t *error = enviar_activar();
	if (error)
		MessageBoxW(ventana, error, titulo, MB_OK | MB_ICONWARNING);
}
