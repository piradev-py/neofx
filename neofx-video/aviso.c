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

#define DESCARGA L"https://github.com/piradev-py/neofx/releases/latest"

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

/* Lee la respuesta de la API de GitHub y deja "tag_name" en ultima. */
static bool consultar(void)
{
	bool ok = false;
	HINTERNET s = WinHttpOpen(L"NeoFX/" NEOFX_VERSION, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
				  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	HINTERNET c = s ? WinHttpConnect(s, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0) : NULL;
	HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", L"/repos/piradev-py/neofx/releases/latest", NULL,
					     WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
			: NULL;
	if (r) {
		WinHttpSetTimeouts(r, 4000, 4000, 4000, 4000);
		if (WinHttpSendRequest(r, L"Accept: application/vnd.github+json", (DWORD)-1L,
				       WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
		    WinHttpReceiveResponse(r, NULL)) {
			char texto[16384];
			DWORD total = 0, leido = 0;
			while (total < sizeof(texto) - 1 &&
			       WinHttpReadData(r, texto + total, (DWORD)(sizeof(texto) - 1 - total), &leido) && leido)
				total += leido;
			texto[total] = 0;
			const char *p = strstr(texto, "\"tag_name\"");
			p = p ? strchr(p + 10, '"') : NULL;
			const char *fin = p ? strchr(p + 1, '"') : NULL;
			if (fin && fin - p - 1 < (long long)sizeof(ultima)) {
				memcpy(ultima, p + 1, fin - p - 1);
				ultima[fin - p - 1] = 0;
				ok = true;
			}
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
	_snwprintf(texto, 255,
		   L"Hay una versión nueva de NeoFX: %hs (tienes la %hs).\n\n"
		   L"¿Quieres abrir la página de descarga?\n\n"
		   L"Para instalarla: cierra OBS y ejecuta el instalador nuevo. Tus ajustes se conservan.",
		   ultima, NEOFX_VERSION);
	texto[255] = 0;
	if (MessageBoxW(GetActiveWindow(), texto, L"NeoFX", MB_YESNO | MB_ICONINFORMATION) == IDYES)
		ShellExecuteW(NULL, L"open", DESCARGA, NULL, NULL, SW_SHOWNORMAL);
}

static DWORD WINAPI comprobar(void *nada)
{
	UNUSED_PARAMETER(nada);
	if (!consultar() || numero(ultima) <= numero(NEOFX_VERSION))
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
