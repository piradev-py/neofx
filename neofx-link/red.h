/* Lo común a los dos lados: el formato en la red y el envío y la recepción por TCP.
 * Nada de esto sabe de vídeo, para poder cambiar el transporte en la fase 3. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <obs-module.h>

#ifndef PUERTO /* las pruebas usan otro para no chocar con un envío en marcha */
#define PUERTO 47800
#endif
/* Dice además cómo va la imagen. Un receptor antiguo rechaza el modo CPU y pide actualizar. */
#define VERSION_RED 2 /* GPU: H.264 */
#define VERSION_CPU 3 /* CPU: VMX, ver vmx.h */
/* La mezcla de audio viaja sin comprimir: 16 bits, estéreo, 48 kHz. */
#define AUDIO_HZ 48000
#define AUDIO_MUESTRA 4 /* bytes de una muestra con sus dos canales */
#define MAX_FOTOGRAMA (8 * 1024 * 1024)
#define PASO_MS 100    /* ninguna espera de red pasa de esto sin mirar si toca parar */
#define SILENCIO_MS 3000 /* sin avanzar nada en este tiempo, el otro PC se da por perdido */

/* Los dos PC son x64, así que viaja tal cual está en memoria. */
struct saludo {
	char marca[4]; /* "NFXL" */
	uint32_t version;
};

enum { VIDEO, VIDEO_COMPLETO /* se descomprime sin los anteriores */, AUDIO };

struct cabecera {
	uint32_t tam;
	uint32_t tipo;
	int64_t hora_us;   /* cuándo se capturó, en el reloj del emisor */
};

/* true si el socket está listo antes de que pasen PASO_MS. */
static inline int esperar_red(SOCKET s, bool escribir)
{
	fd_set f;
	FD_ZERO(&f);
	FD_SET(s, &f);
	struct timeval t = {0, PASO_MS * 1000};
	return select(0, escribir ? NULL : &f, escribir ? &f : NULL, NULL, &t);
}

/* Envía o recibe exactamente `n` bytes por un socket sin bloqueo. */
static inline bool transferir(SOCKET s, void *datos, size_t n, bool enviar, const volatile LONG *parar)
{
	char *p = datos;
	ULONGLONG avance = GetTickCount64();
	while (n) {
		if (*parar || GetTickCount64() - avance > SILENCIO_MS)
			return false;
		const int listo = esperar_red(s, enviar);
		if (listo < 0)
			return false;
		if (!listo)
			continue;
		const int hecho = enviar ? send(s, p, (int)n, 0) : recv(s, p, (int)n, 0);
		if (hecho > 0) {
			p += hecho;
			n -= (size_t)hecho;
			avance = GetTickCount64();
		} else if (!hecho || WSAGetLastError() != WSAEWOULDBLOCK) {
			return false;
		}
	}
	return true;
}

static inline void sin_bloqueo(SOCKET s)
{
	u_long si = 1;
	ioctlsocket(s, FIONBIO, &si);
}

/* En descubrir.c: encontrar en la red los PC con el envío activado. */
#define MAX_ENVIOS 16
struct envio {
	char nombre[64];
	char ip[INET_ADDRSTRLEN];
};
void anuncio_iniciar(void);
void anuncio_parar(void);
int buscar_envios(struct envio *lista, int tope, int ms);
