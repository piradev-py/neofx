/* Aviso de versión nueva: al abrir OBS pregunta a GitHub cuál es la última
   versión de NeoFX y, si es más nueva que la instalada, lo dice en cada arranque
   y ofrece descargarla e instalarla. */
#include <obs-module.h>
#include <util/bmem.h>
#include <windows.h>
#include <winhttp.h>
#include <commctrl.h>
#include <bcrypt.h>
#include <shellapi.h>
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
#define AVISO_NOMBRE "NeoFX Visual"
#define AVISO_PREFIJO ""
#define AVISO_CONSULTA L"/repos/piradev-py/neofx/releases/latest"
#endif
#define DESCARGA L"https://github.com/piradev-py/neofx/releases/tag/%hs"
#define API L"https://api.github.com"
/* De aquí, y de ningún otro sitio, se ejecuta un instalador. */
#define ORIGEN "https://github.com/piradev-py/neofx/releases/download/"

/* De obs-frontend-api.h */
__declspec(dllimport) void *obs_frontend_get_main_window_handle(void);
__declspec(dllimport) bool obs_frontend_streaming_active(void);
__declspec(dllimport) bool obs_frontend_recording_active(void);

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

/* Descarga una dirección https entera a memoria (con un 0 al final). NULL si no llega completa,
 * si pasa de `tope` o si se pide cancelar. `avance` va de 0 a 100. */
static char *bajar(const wchar_t *url, DWORD tope, DWORD *tam, volatile LONG *avance, volatile LONG *cancelar)
{
	wchar_t servidor[128], ruta[1024];
	URL_COMPONENTS u = {.dwStructSize = sizeof(u), .lpszHostName = servidor, .dwHostNameLength = 127,
			    .lpszUrlPath = ruta, .dwUrlPathLength = 1023};
	if (!WinHttpCrackUrl(url, 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS)
		return NULL;

	char *datos = NULL;
	HINTERNET s = WinHttpOpen(L"NeoFX/" NEOFX_VERSION, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
				  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	HINTERNET c = s ? WinHttpConnect(s, servidor, u.nPort, 0) : NULL;
	HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", ruta, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
					     WINHTTP_FLAG_SECURE)
			: NULL;
	DWORD estado = 0, largo = sizeof(estado);
	if (r)
		WinHttpSetTimeouts(r, 4000, 4000, 4000, 4000);
	if (r && WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
	    WinHttpReceiveResponse(r, NULL) &&
	    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &estado, &largo,
				NULL) &&
	    estado == 200) {
		DWORD esperado = 0, total = 0, leido = 0;
		largo = sizeof(esperado);
		WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, NULL, &esperado,
				    &largo, NULL);
		datos = bmalloc(tope);
		BOOL bien;
		while ((bien = WinHttpReadData(r, datos + total, tope - 1 - total, &leido)) && leido) {
			total += leido;
			if (avance && esperado)
				*avance = (LONG)((long long)total * 100 / esperado);
			if (cancelar && *cancelar)
				bien = FALSE;
			if (!bien || total >= tope - 1)
				break;
		}
		if (!bien || total >= tope - 1 || (esperado && total != esperado)) {
			bfree(datos);
			datos = NULL;
		} else {
			datos[total] = 0;
			if (tam)
				*tam = total;
		}
	}
	if (r)
		WinHttpCloseHandle(r);
	if (c)
		WinHttpCloseHandle(c);
	if (s)
		WinHttpCloseHandle(s);
	return datos;
}

/* Lee la respuesta de la API de GitHub y deja "tag_name" en ultima. */
static bool consultar(void)
{
	char *texto = bajar(API AVISO_CONSULTA, 512 * 1024, NULL, NULL, NULL); /* la lista ocupa bastante */
	/* En la lista puede no haber todavía nada de este plugin: entonces no hay nada nuevo. */
	const bool ok = texto && (elegir(texto) || AVISO_PREFIJO[0]);
	bfree(texto);
	return ok;
}

/* Saca de una publicación la dirección de su instalador y la huella SHA-256 que da GitHub. */
static bool buscar_instalador(const char *json, char *url, size_t tam, char sha[65])
{
	const char *desde = json;
	for (const char *p = json; (p = strstr(p, "\"browser_download_url\"")) != NULL; desde = p) {
		p = strchr(p + 22, '"');
		const char *fin = p ? strchr(p + 1, '"') : NULL;
		if (!fin)
			break;
		const size_t n = (size_t)(fin - p - 1);
		const char *valor = p + 1;
		p = fin + 1;
		if (n >= tam || n < 15 || strncmp(valor, ORIGEN, strlen(ORIGEN)) ||
		    strncmp(fin - 15, "-instalador.exe", 15))
			continue;
		/* La huella de este archivo es la última "digest" antes de su dirección. */
		const char *h = NULL;
		for (const char *d = desde; (d = strstr(d, "\"digest\"")) != NULL && d < valor; d++)
			h = d + 8;
		if (h)
			h += strspn(h, ": ");
		if (!h || strncmp(h, "\"sha256:", 8) || strspn(h + 8, "0123456789abcdef") != 64)
			return false;
		memcpy(sha, h + 8, 64);
		sha[64] = 0;
		memcpy(url, valor, n);
		url[n] = 0;
		return true;
	}
	return false;
}

static bool huella_coincide(const void *datos, DWORD tam, const char *sha)
{
	BCRYPT_ALG_HANDLE alg = NULL;
	BCRYPT_HASH_HANDLE h = NULL;
	unsigned char bin[32];
	char hex[65] = "";
	if (!BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) &&
	    !BCryptCreateHash(alg, &h, NULL, 0, NULL, 0, 0) && !BCryptHashData(h, (PUCHAR)datos, tam, 0) &&
	    !BCryptFinishHash(h, bin, sizeof(bin), 0))
		for (int i = 0; i < 32; i++)
			snprintf(hex + i * 2, 3, "%02x", bin[i]);
	if (h)
		BCryptDestroyHash(h);
	if (alg)
		BCryptCloseAlgorithmProvider(alg, 0);
	return strcmp(hex, sha) == 0;
}

struct descarga {
	const char *etiqueta;
	wchar_t ruta[MAX_PATH];
	HANDLE hilo, cerrojo; /* el cerrojo impide cambiar el archivo entre comprobarlo y ejecutarlo */
	volatile LONG avance, cancelar;
};

static DWORD WINAPI descargar(void *p)
{
	struct descarga *d = p;
	wchar_t api[256], direccion[512];
	char url[512], sha[65];
	_snwprintf(api, 255, API L"/repos/piradev-py/neofx/releases/tags/%hs", d->etiqueta);
	api[255] = 0;
	char *json = bajar(api, 512 * 1024, NULL, NULL, &d->cancelar);
	const bool hay = json && buscar_instalador(json, url, sizeof(url), sha);
	bfree(json);
	if (!hay || !MultiByteToWideChar(CP_UTF8, 0, url, -1, direccion, 512))
		return 0;

	DWORD tam = 0, hecho = 0;
	char *exe = bajar(direccion, 64 * 1024 * 1024, &tam, &d->avance, &d->cancelar);
	HANDLE f = exe && huella_coincide(exe, tam, sha)
			   ? CreateFileW(d->ruta, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL)
			   : INVALID_HANDLE_VALUE;
	if (f != INVALID_HANDLE_VALUE) {
		WriteFile(f, exe, tam, &hecho, NULL);
		CloseHandle(f);
		/* Se vuelve a abrir sin dejar escribir a nadie y se comprueba lo que quedó en disco. */
		f = CreateFileW(d->ruta, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
		DWORD leido = 0;
		if (f != INVALID_HANDLE_VALUE && ReadFile(f, exe, tam, &leido, NULL) && leido == tam &&
		    huella_coincide(exe, tam, sha))
			d->cerrojo = f;
		else if (f != INVALID_HANDLE_VALUE)
			CloseHandle(f);
	}
	bfree(exe);
	return 0;
}

/* obs64.exe no pide los controles comunes 6 (botones modernos y TaskDialog): se toman los de shell32. */
HANDLE estilos_poner(ULONG_PTR *activo)
{
	wchar_t shell[MAX_PATH];
	GetSystemDirectoryW(shell, MAX_PATH - 16);
	wcscat(shell, L"\\shell32.dll");
	ACTCTXW a = {.cbSize = sizeof(a), .dwFlags = ACTCTX_FLAG_RESOURCE_NAME_VALID, .lpSource = shell,
		     .lpResourceName = MAKEINTRESOURCEW(124)};
	HANDLE ctx = CreateActCtxW(&a);
	if (ctx != INVALID_HANDLE_VALUE && !ActivateActCtx(ctx, activo)) {
		ReleaseActCtx(ctx);
		ctx = INVALID_HANDLE_VALUE;
	}
	return ctx;
}

void estilos_quitar(HANDLE ctx, ULONG_PTR activo)
{
	if (ctx == INVALID_HANDLE_VALUE)
		return;
	DeactivateActCtx(0, activo);
	ReleaseActCtx(ctx);
}

static HRESULT dialogo(const TASKDIALOGCONFIG *cfg, int *boton)
{
	ULONG_PTR activo = 0;
	HANDLE ctx = estilos_poner(&activo);
	HRESULT r = E_FAIL;
	HMODULE comun = LoadLibraryW(L"comctl32.dll");
	HRESULT(WINAPI * mostrar_dialogo)(const TASKDIALOGCONFIG *, int *, int *, BOOL *) =
		comun ? (void *)GetProcAddress(comun, "TaskDialogIndirect") : NULL;
	if (mostrar_dialogo)
		r = mostrar_dialogo(cfg, boton, NULL, NULL);
	if (comun)
		FreeLibrary(comun);
	estilos_quitar(ctx, activo);
	return r;
}

static HRESULT CALLBACK al_descargar(HWND w, UINT aviso, WPARAM wp, LPARAM lp, LONG_PTR dato)
{
	struct descarga *d = (struct descarga *)dato;
	UNUSED_PARAMETER(wp);
	UNUSED_PARAMETER(lp);
	if (aviso == TDN_TIMER) {
		SendMessageW(w, TDM_SET_PROGRESS_BAR_POS, (WPARAM)d->avance, 0);
		if (WaitForSingleObject(d->hilo, 0) == WAIT_OBJECT_0)
			SendMessageW(w, TDM_CLICK_BUTTON, IDCANCEL, 0); /* terminado: se cierra solo */
	}
	return S_OK;
}

/* Descarga con una ventana de progreso. true si el instalador queda comprobado y bloqueado en d->ruta. */
static bool descargar_con_ventana(struct descarga *d, HWND padre)
{
	DWORD n = GetTempPathW(MAX_PATH - 40, d->ruta);
	if (!n || n > MAX_PATH - 40)
		return false;
	wcscat(d->ruta, L"NeoFX-actualizacion.exe");
	d->hilo = CreateThread(NULL, 0, descargar, d, 0, NULL);
	if (!d->hilo)
		return false;
	const TASKDIALOGCONFIG cfg = {.cbSize = sizeof(cfg), .hwndParent = padre,
				      .dwFlags = TDF_SHOW_PROGRESS_BAR | TDF_CALLBACK_TIMER |
						 TDF_ALLOW_DIALOG_CANCELLATION,
				      .dwCommonButtons = TDCBF_CANCEL_BUTTON, .pszWindowTitle = L"" AVISO_NOMBRE,
				      .pszMainInstruction = L"Descargando la actualización…",
				      .pfCallback = al_descargar, .lpCallbackData = (LONG_PTR)d};
	int boton = 0;
	const HRESULT r = dialogo(&cfg, &boton);
	if (FAILED(r) || WaitForSingleObject(d->hilo, 0) != WAIT_OBJECT_0)
		d->cancelar = 1;
	WaitForSingleObject(d->hilo, INFINITE);
	CloseHandle(d->hilo);
	if (d->cancelar && d->cerrojo) {
		CloseHandle(d->cerrojo);
		d->cerrojo = NULL;
	}
	return d->cerrojo != NULL;
}

/* Pide cerrar OBS, lanza el instalador (que espera a que se cierre) y cierra OBS. */
static void instalar(struct descarga *d, HWND obs)
{
	const bool en_marcha = obs_frontend_streaming_active() || obs_frontend_recording_active();
	const TASKDIALOG_BUTTON botones[] = {{100, L"Cerrar OBS e instalar"}, {101, L"Ahora no"}};
	const TASKDIALOGCONFIG cfg = {
		.cbSize = sizeof(cfg), .hwndParent = obs, .dwFlags = TDF_ALLOW_DIALOG_CANCELLATION,
		.pszWindowTitle = L"" AVISO_NOMBRE, .pszMainInstruction = L"Necesitas cerrar OBS para instalar",
		.pszContent = en_marcha ? L"Cuidado: estás emitiendo o grabando, y al cerrar OBS se cortará."
					: L"Tus ajustes se conservan. Cuando termine, vuelve a abrir OBS.",
		.pszMainIcon = en_marcha ? TD_WARNING_ICON : TD_INFORMATION_ICON,
		.cButtons = 2, .pButtons = botones, .nDefaultButton = en_marcha ? 101 : 100};
	int boton = 0;
	if (FAILED(dialogo(&cfg, &boton)) || boton != 100)
		return;
	/* "runas": el permiso de administrador se pide antes de cerrar nada; si se rechaza, OBS sigue abierto. */
	SHELLEXECUTEINFOW e = {.cbSize = sizeof(e), .fMask = SEE_MASK_NOASYNC, .hwnd = obs, .lpVerb = L"runas",
			       .lpFile = d->ruta, .lpParameters = L"/SILENT /NORESTART /ESPERAOBS",
			       .nShow = SW_SHOWNORMAL};
	if (ShellExecuteExW(&e))
		PostMessageW(obs, WM_CLOSE, 0, 0);
}

static void abrir_pagina(void)
{
	wchar_t pagina[128];
	_snwprintf(pagina, 127, DESCARGA, ultima);
	pagina[127] = 0;
	ShellExecuteW(NULL, L"open", pagina, NULL, NULL, SW_SHOWNORMAL);
}

/* Corre en el hilo de la interfaz de OBS. */
static void mostrar(void *nada)
{
	UNUSED_PARAMETER(nada);
	HWND obs = obs_frontend_get_main_window_handle();
	wchar_t texto[256];
	_snwprintf(texto, 255,
		   L"Hay una versión nueva de " AVISO_NOMBRE L": %hs (tienes la %hs).\n\n"
		   L"¿Quieres actualizar ahora?",
		   ultima + strlen(AVISO_PREFIJO), NEOFX_VERSION);
	texto[255] = 0;
	if (MessageBoxW(obs, texto, L"" AVISO_NOMBRE, MB_YESNO | MB_ICONINFORMATION) != IDYES)
		return;

	struct descarga d = {.etiqueta = ultima};
	if (descargar_con_ventana(&d, obs)) {
		instalar(&d, obs);
		CloseHandle(d.cerrojo);
	} else if (!d.cancelar &&
		   MessageBoxW(obs, L"No se ha podido descargar. ¿Abrir la página de descarga?", L"" AVISO_NOMBRE,
			       MB_YESNO | MB_ICONWARNING) == IDYES) {
		abrir_pagina();
	}
}

/* Se avisa en cada arranque mientras haya una versión más nueva: quien diga que no, se lo encuentra otra vez. */
static DWORD WINAPI comprobar(void *nada)
{
	UNUSED_PARAMETER(nada);
	if (!consultar() || numero(ultima + strlen(AVISO_PREFIJO)) <= numero(NEOFX_VERSION))
		return 0;
	blog(LOG_INFO, "[neofx] aviso: hay %s", ultima);
	obs_queue_task(OBS_TASK_UI, mostrar, NULL, false);
	return 0;
}

/* Para «Buscar actualizaciones»: 1 si hay una nueva, 0 si está al día y -1 si no se ha podido preguntar. */
int aviso_buscar(void)
{
	if (hilo)
		WaitForSingleObject(hilo, 20000); /* que no escriban los dos a la vez en `ultima` */
	if (!consultar())
		return -1;
	return numero(ultima + strlen(AVISO_PREFIJO)) > numero(NEOFX_VERSION);
}

/* Lo mismo que el aviso al arrancar; en el hilo de la interfaz y después de aviso_buscar. */
void aviso_ofrecer(void)
{
	mostrar(NULL);
}

/* Entrada del menú Herramientas; corre en el hilo de la interfaz. */
void aviso_menu(void *nada)
{
	UNUSED_PARAMETER(nada);
	SetCursor(LoadCursor(NULL, IDC_WAIT));
	const int hay = aviso_buscar();
	SetCursor(LoadCursor(NULL, IDC_ARROW));
	if (hay > 0) {
		aviso_ofrecer();
		return;
	}
	wchar_t texto[128];
	_snwprintf(texto, 127, L"Tienes la última versión publicada: %hs.", NEOFX_VERSION);
	texto[127] = 0;
	MessageBoxW(obs_frontend_get_main_window_handle(),
		    hay ? L"No se ha podido consultar. Comprueba la conexión a Internet." : texto, L"" AVISO_NOMBRE,
		    MB_OK | (hay ? MB_ICONWARNING : MB_ICONINFORMATION));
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
