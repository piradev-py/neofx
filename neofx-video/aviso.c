/* Aviso de versión nueva: al abrir OBS pregunta a GitHub cuál es la última
   versión de NeoFX y, si es más nueva que la instalada, lo dice una sola vez. */
#include <obs-module.h>
#include <sys/stat.h>
#include <util/platform.h>
#include <util/bmem.h>
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <string.h>

/* compilar.ps1 pasa -DNEOFX_VER=1.2.3 sin comillas: PowerShell 5 se las come. */
#define CADENA2(x) #x
#define CADENA(x) CADENA2(x)
#ifdef NEOFX_VER
#define NEOFX_VERSION CADENA(NEOFX_VER)
#else
#define NEOFX_VERSION "0.0.0"
#endif

/* neofx-link\/aviso.c incluye este archivo con sus propios valores: sus etiquetas son link-v1.2.3. */
#ifndef AVISO_NOMBRE
#define AVISO_NOMBRE "NeoFX"
#define AVISO_PREFIJO ""
#define AVISO_CONSULTA L"/repos/piradev-py/neofx/releases/latest"
#endif
#define DESCARGA L"https://github.com/piradev-py/neofx/releases/tag/%hs"

static HANDLE hilo;
static char ultima[32];

/* Pasa "v1.2.3" o "1.2.3" a un número comparable; 0 si no se entiende. */
static long long numero(const char *v)
{
	int a = 0, b = 0, c = 0;
	if (*v == 'v' || *v == 'V')
		v++;
	if (sscanf(v, "%d.%d.%d", &a, &b, &c) < 2)
		return 0;
	return (long long)a * 1000000 + b * 1000 + c;
}

/* Deja en `ultima` la etiqueta con la versión más alta de las que empiezan por AVISO_PREFIJO.
 * shortcut: en una lista no distingue las preliminares; mirar "prerelease" si algún día se publican. */
static bool elegir(const char *json)
{
	const size_t n = strlen(AVISO_PREFIJO);
	long long mayor = 0;
	for (const char *p = json; (p = strstr(p, "\"tag_name\"")) != NULL;) {
		p = strchr(p + 10, '"');
		const char *fin = p ? strchr(p + 1, '"') : NULL;
		if (!fin)
			break;
		char etiqueta[sizeof(ultima)];
		const size_t largo = (size_t)(fin - p - 1);
		if (largo < sizeof(etiqueta)) {
			memcpy(etiqueta, p + 1, largo);
			etiqueta[largo] = 0;
			if (!strncmp(etiqueta, AVISO_PREFIJO, n) && numero(etiqueta + n) > mayor) {
				mayor = numero(etiqueta + n);
				strcpy(ultima, etiqueta);
			}
		}
		p = fin + 1;
	}
	return mayor > 0;
}

/* Lee la respuesta de la API de GitHub y deja "tag_name" en ultima. */
static bool consultar(void)
{
	bool ok = false;
	HINTERNET s = WinHttpOpen(L"NeoFX/" NEOFX_VERSION, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
				  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	HINTERNET c = s ? WinHttpConnect(s, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0) : NULL;
	HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", AVISO_CONSULTA, NULL,
					     WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
			: NULL;
	if (r) {
		WinHttpSetTimeouts(r, 4000, 4000, 4000, 4000);
		if (WinHttpSendRequest(r, L"Accept: application/vnd.github+json", (DWORD)-1L,
				       WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
		    WinHttpReceiveResponse(r, NULL)) {
			const DWORD tope = 512 * 1024; /* la lista de publicaciones ocupa bastante */
			char *texto = bmalloc(tope);
			DWORD total = 0, leido = 0;
			while (total < tope - 1 &&
			       WinHttpReadData(r, texto + total, (DWORD)(tope - 1 - total), &leido) && leido)
				total += leido;
			texto[total] = 0;
			ok = elegir(texto);
			bfree(texto);
		}
		WinHttpCloseHandle(r);
	}
	if (c)
		WinHttpCloseHandle(c);
	if (s)
		WinHttpCloseHandle(s);
	return ok;
}

/* Corre en el hilo de la interfaz de OBS. */
static void mostrar(void *nada)
{
	UNUSED_PARAMETER(nada);
	wchar_t texto[256];
	wchar_t pagina[128];
	_snwprintf(texto, 255,
		   L"Hay una versión nueva de " AVISO_NOMBRE L": %hs (tienes la %hs).\n\n"
		   L"¿Quieres abrir la página de descarga?\n\n"
		   L"Para instalarla: cierra OBS y ejecuta el instalador nuevo. Tus ajustes se conservan.",
		   ultima + strlen(AVISO_PREFIJO), NEOFX_VERSION);
	texto[255] = 0;
	if (MessageBoxW(GetActiveWindow(), texto, L"" AVISO_NOMBRE, MB_YESNO | MB_ICONINFORMATION) == IDYES) {
		_snwprintf(pagina, 127, DESCARGA, ultima);
		pagina[127] = 0;
		ShellExecuteW(NULL, L"open", pagina, NULL, NULL, SW_SHOWNORMAL);
	}
}

static DWORD WINAPI comprobar(void *nada)
{
	UNUSED_PARAMETER(nada);
	if (!consultar() || numero(ultima + strlen(AVISO_PREFIJO)) <= numero(NEOFX_VERSION))
		return 0;

	/* Solo una vez por versión: se apunta la última que ya se avisó. */
	char *ruta = obs_module_config_path("aviso.txt");
	char *avisada = ruta ? os_quick_read_utf8_file(ruta) : NULL;
	bool repetida = avisada && strcmp(avisada, ultima) == 0;
	bfree(avisada);
	if (!repetida && ruta) {
		char *carpeta = obs_module_config_path("");
		os_mkdirs(carpeta);
		bfree(carpeta);
		os_quick_write_utf8_file(ruta, ultima, strlen(ultima), false);
		blog(LOG_INFO, "[neofx] aviso: hay %s", ultima);
		obs_queue_task(OBS_TASK_UI, mostrar, NULL, false);
	}
	bfree(ruta);
	return 0;
}

void aviso_iniciar(void)
{
	hilo = CreateThread(NULL, 0, comprobar, NULL, 0, NULL);
}

void aviso_terminar(void)
{
	/* Los tiempos de espera de WinHTTP hacen que esto no tarde más de unos segundos. */
	if (hilo) {
		WaitForSingleObject(hilo, 20000);
		CloseHandle(hilo);
		hilo = NULL;
	}
}
