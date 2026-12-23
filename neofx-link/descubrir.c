/* Cómo se encuentran los dos PC sin escribir la IP: el que recibe pregunta por la red «¿quién envía?»
 * (UDP, mismo número de puerto) y cada PC con el envío activado contesta con su nombre. */
#include "red.h"
#include <obs-module.h>
#include <stdio.h>
#include <string.h>

#define PREGUNTA "NFXQ"

struct respuesta {
	char marca[4]; /* "NFXR" */
	char nombre[64];
};

static HANDLE hilo_anuncio;
static SOCKET oido_anuncio = INVALID_SOCKET;
static volatile LONG parar_anuncio;

static void mi_nombre(char *texto, int n)
{
	wchar_t w[MAX_COMPUTERNAME_LENGTH + 1];
	DWORD largo = MAX_COMPUTERNAME_LENGTH + 1;
	if (!GetComputerNameW(w, &largo) || !WideCharToMultiByte(CP_UTF8, 0, w, -1, texto, n, NULL, NULL))
		snprintf(texto, n, "PC");
}

static DWORD WINAPI contestar(void *p)
{
	(void)p;
	struct respuesta yo = {{'N', 'F', 'X', 'R'}, ""};
	mi_nombre(yo.nombre, sizeof(yo.nombre));
	while (!parar_anuncio) {
		if (esperar_red(oido_anuncio, false) <= 0)
			continue;
		char pregunta[8];
		struct sockaddr_in quien;
		int largo = sizeof(quien);
		if (recvfrom(oido_anuncio, pregunta, sizeof(pregunta), 0, (struct sockaddr *)&quien, &largo) == 4 &&
		    !memcmp(pregunta, PREGUNTA, 4))
			sendto(oido_anuncio, (const char *)&yo, sizeof(yo), 0, (struct sockaddr *)&quien, largo);
	}
	return 0;
}

/* Mientras el envío está activado. Si no se puede, sigue valiendo escribir la IP. */
void anuncio_iniciar(void)
{
	if (hilo_anuncio)
		return;
	struct sockaddr_in aqui = {.sin_family = AF_INET, .sin_port = htons(PUERTO)};
	oido_anuncio = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (bind(oido_anuncio, (struct sockaddr *)&aqui, sizeof(aqui))) {
		blog(LOG_WARNING, "[neofx-link] no se puede anunciar el envío en la red");
		closesocket(oido_anuncio);
		oido_anuncio = INVALID_SOCKET;
		return;
	}
	parar_anuncio = 0;
	hilo_anuncio = CreateThread(NULL, 0, contestar, NULL, 0, NULL);
}

void anuncio_parar(void)
{
	if (!hilo_anuncio)
		return;
	InterlockedExchange(&parar_anuncio, 1);
	WaitForSingleObject(hilo_anuncio, INFINITE);
	CloseHandle(hilo_anuncio);
	closesocket(oido_anuncio);
	hilo_anuncio = NULL;
	oido_anuncio = INVALID_SOCKET;
}

/* Pregunta por la red y espera `ms`. Devuelve cuántos PC han contestado, sin repetir nombres. */
int buscar_envios(struct envio *lista, int tope, int ms)
{
	/* La pregunta sale por cada tarjeta de red: a 255.255.255.255 Windows solo usaría una. */
	SOCKET s[8];
	int n_s = 0;
	char equipo[256];
	struct addrinfo pide = {.ai_family = AF_INET}, *mias = NULL;
	if (gethostname(equipo, sizeof(equipo)) || getaddrinfo(equipo, NULL, &pide, &mias))
		return 0;
	struct sockaddr_in todos = {.sin_family = AF_INET, .sin_port = htons(PUERTO)};
	todos.sin_addr.s_addr = INADDR_BROADCAST;
	for (struct addrinfo *a = mias; a && n_s < 8; a = a->ai_next) {
		SOCKET u = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		const BOOL si = 1;
		setsockopt(u, SOL_SOCKET, SO_BROADCAST, (const char *)&si, sizeof(si));
		if (bind(u, a->ai_addr, (int)a->ai_addrlen) ||
		    sendto(u, PREGUNTA, 4, 0, (struct sockaddr *)&todos, sizeof(todos)) != 4)
			closesocket(u);
		else
			s[n_s++] = u;
	}
	freeaddrinfo(mias);

	int n = 0;
	const ULONGLONG fin = GetTickCount64() + ms;
	while (n_s && GetTickCount64() < fin) {
		fd_set f;
		FD_ZERO(&f);
		for (int i = 0; i < n_s; i++)
			FD_SET(s[i], &f);
		struct timeval t = {0, 50000};
		if (select(0, &f, NULL, NULL, &t) <= 0)
			continue;
		for (int i = 0; i < n_s; i++) {
			if (!FD_ISSET(s[i], &f))
				continue;
			struct respuesta r;
			struct sockaddr_in quien;
			int largo = sizeof(quien);
			/* Viene de la red: tamaño exacto, marca y texto terminado. */
			if (recvfrom(s[i], (char *)&r, sizeof(r), 0, (struct sockaddr *)&quien, &largo) != sizeof(r) ||
			    memcmp(r.marca, "NFXR", 4))
				continue;
			r.nombre[sizeof(r.nombre) - 1] = 0;
			int k = 0;
			while (k < n && _stricmp(lista[k].nombre, r.nombre))
				k++;
			if (!r.nombre[0] || k < n || n >= tope)
				continue;
			memcpy(lista[n].nombre, r.nombre, sizeof(r.nombre));
			inet_ntop(AF_INET, &quien.sin_addr, lista[n].ip, sizeof(lista[n].ip));
			n++;
		}
	}
	for (int i = 0; i < n_s; i++)
		closesocket(s[i]);
	return n;
}
