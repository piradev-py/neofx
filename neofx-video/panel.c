/* Ventana de Herramientas: logo, versión, botones del plugin, ayuda y actualizaciones.
 * neofx-overlay y neofx-link incluyen este archivo, como hacen con aviso.c. */
#include <obs-module.h>
#include <stdio.h>
#include "panel.h" /* trae windows.h, que shellapi.h necesita antes */
#include <shellapi.h>

/* De aviso.c y de obs-frontend-api.h */
int aviso_buscar(void);
void aviso_ofrecer(void);
HANDLE estilos_poner(ULONG_PTR *activo);
void estilos_quitar(HANDLE ctx, ULONG_PTR activo);

#define OSCURO RGB(26, 24, 38)
enum { ID_ACTUALIZAR = 201, ID_WEB, ID_ESTADO, ID_ACCION = 210 };

struct abierto {
	const struct panel *p;
	HFONT normal, media, grande;
	HICON logo;
};

void panel_cabecera(HDC dc, HWND w, COLORREF acento)
{
	const int ppp = GetDeviceCaps(dc, LOGPIXELSY);
	RECT todo, r;
	GetClientRect(w, &todo);
	FillRect(dc, &todo, GetStockObject(WHITE_BRUSH));
	r = todo;
	r.bottom = MulDiv(106, ppp, 96);
	SetDCBrushColor(dc, OSCURO);
	FillRect(dc, &r, GetStockObject(DC_BRUSH));
	r.top = r.bottom;
	r.bottom += MulDiv(4, ppp, 96);
	SetDCBrushColor(dc, acento);
	FillRect(dc, &r, GetStockObject(DC_BRUSH));
}

INT_PTR panel_color_cabecera(HDC dc)
{
	SetBkMode(dc, TRANSPARENT);
	SetTextColor(dc, RGB(255, 255, 255));
	SetDCBrushColor(dc, OSCURO);
	return (INT_PTR)GetStockObject(DC_BRUSH);
}

static void montar(HWND w, struct abierto *a)
{
	const struct panel *p = a->p;
	HDC dc = GetDC(w);
	const int ppp = GetDeviceCaps(dc, LOGPIXELSY);
#define E(x) MulDiv((x), ppp, 96)
	a->normal = CreateFontW(-E(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
	a->media = CreateFontW(-E(16), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
	a->grande = CreateFontW(-E(26), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

	char *ruta = obs_module_file("neofx.ico");
	wchar_t ruta_w[MAX_PATH];
	if (ruta && MultiByteToWideChar(CP_UTF8, 0, ruta, -1, ruta_w, MAX_PATH))
		a->logo = LoadImageW(NULL, ruta_w, IMAGE_ICON, E(72), E(72), LR_LOADFROMFILE);
	bfree(ruta);

	/* Las piezas se colocan de arriba abajo, midiendo el alto de cada texto. */
#define PIEZA(clase, texto, estilo, x, y, cx, cy, id, fuente)                                                     \
	do {                                                                                                     \
		HWND h = CreateWindowExW(0, clase, texto, WS_CHILD | WS_VISIBLE | (estilo), E(x), E(y), E(cx),   \
					 E(cy), w, (HMENU)(INT_PTR)(id), NULL, NULL);                            \
		SendMessageW(h, WM_SETFONT, (WPARAM)(fuente), FALSE);                                            \
	} while (0)
#define PARRAFO(texto)                                                                                            \
	do {                                                                                                     \
		RECT m = {0, 0, E(432), 0};                                                                      \
		SelectObject(dc, a->normal);                                                                     \
		DrawTextW(dc, texto, -1, &m, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);                          \
		const int alto = MulDiv(m.bottom, 96, ppp) + 4;                                                  \
		PIEZA(L"STATIC", texto, SS_NOPREFIX, 24, y, 432, alto, 0, a->normal);                            \
		y += alto;                                                                                       \
	} while (0)

	wchar_t version[64];
	_snwprintf(version, 63, L"Versión %hs  ·  Pira Gaming", p->version);
	version[63] = 0;
	PIEZA(L"STATIC", L"", SS_ICON, 24, 18, 72, 72, PANEL_CABECERA, a->normal);
	SendDlgItemMessageW(w, PANEL_CABECERA, STM_SETICON, (WPARAM)a->logo, 0); /* el primero con ese id */
	PIEZA(L"STATIC", p->nombre, 0, 112, 24, 344, 36, PANEL_CABECERA, a->grande);
	PIEZA(L"STATIC", version, 0, 112, 64, 344, 22, PANEL_CABECERA, a->normal);

	int y = 126;
	PARRAFO(p->descripcion);
	y += 16;
	if (p->botones[0]) {
		PIEZA(L"BUTTON", p->botones[0], WS_TABSTOP, 24, y, 432, 40, ID_ACCION, a->media);
		y += 48;
		int n = 0;
		while (n < 3 && p->botones[n + 1])
			n++;
		for (int i = 0; i < n; i++)
			PIEZA(L"BUTTON", p->botones[i + 1], WS_TABSTOP, 24 + i * (440 / n), y, 440 / n - 8, 30,
			      ID_ACCION + 1 + i, a->normal);
		y += n ? 36 : 0;
		PIEZA(L"STATIC", L"", SS_NOPREFIX, 24, y, 432, 22, ID_ESTADO, a->normal);
		y += 30;
	}
	PIEZA(L"STATIC", L"Cómo se usa", 0, 24, y, 432, 22, 0, a->media);
	y += 28;
	PARRAFO(p->ayuda);
	y += 20;
	PIEZA(L"BUTTON", L"Buscar actualizaciones", WS_TABSTOP, 24, y, 170, 32, ID_ACTUALIZAR, a->normal);
	PIEZA(L"BUTTON", L"Abrir la web", WS_TABSTOP, 202, y, 120, 32, ID_WEB, a->normal);
	PIEZA(L"BUTTON", L"Cerrar", BS_DEFPUSHBUTTON | WS_TABSTOP, 362, y, 94, 32, IDCANCEL, a->normal);
	ReleaseDC(w, dc);

	RECT r = {0, 0, E(480), E(y + 50)}, padre;
	AdjustWindowRectEx(&r, (DWORD)GetWindowLongPtrW(w, GWL_STYLE), FALSE, (DWORD)GetWindowLongPtrW(w, GWL_EXSTYLE));
	const int cx = r.right - r.left, cy = r.bottom - r.top;
	HWND dueno = GetParent(w);
	if (!dueno || !GetWindowRect(dueno, &padre))
		SystemParametersInfoW(SPI_GETWORKAREA, 0, &padre, 0);
	SetWindowPos(w, NULL, (padre.left + padre.right - cx) / 2, (padre.top + padre.bottom - cy) / 2, cx, cy,
		     SWP_NOZORDER);
	SetWindowTextW(w, p->nombre);
#undef PARRAFO
#undef PIEZA
#undef E
}

static INT_PTR CALLBACK al_dialogo(HWND w, UINT aviso, WPARAM wp, LPARAM lp)
{
	struct abierto *a = (struct abierto *)GetWindowLongPtrW(w, DWLP_USER);
	switch (aviso) {
	case WM_INITDIALOG:
		SetWindowLongPtrW(w, DWLP_USER, (LONG_PTR)lp);
		montar(w, (struct abierto *)lp);
		return TRUE;
	case WM_ERASEBKGND:
		if (!a)
			return FALSE;
		panel_cabecera((HDC)wp, w, a->p->acento);
		return TRUE;
	case WM_CTLCOLORSTATIC:
		if (GetDlgCtrlID((HWND)lp) == PANEL_CABECERA)
			return panel_color_cabecera((HDC)wp);
		SetTextColor((HDC)wp, RGB(30, 30, 30));
		SetBkColor((HDC)wp, RGB(255, 255, 255));
		return (INT_PTR)GetStockObject(WHITE_BRUSH);
	case WM_COMMAND: {
		const int id = LOWORD(wp);
		if (id == IDCANCEL) {
			EndDialog(w, 0);
		} else if (id >= ID_ACCION && id < ID_ACCION + 4) {
			wchar_t estado[128] = L"";
			a->p->al_pulsar(id - ID_ACCION, estado, 128);
			SetDlgItemTextW(w, ID_ESTADO, estado);
		} else if (id == ID_WEB) {
			ShellExecuteW(NULL, L"open", L"https://neofxobs.com", NULL, NULL, SW_SHOWNORMAL);
		} else if (id == ID_ACTUALIZAR) {
			SetCursor(LoadCursor(NULL, IDC_WAIT));
			const int hay = aviso_buscar();
			SetCursor(LoadCursor(NULL, IDC_ARROW));
			if (hay > 0) {
				EndDialog(w, 1); /* se ofrece ya sin esta ventana, que impediría cerrar OBS */
			} else {
				wchar_t texto[128];
				_snwprintf(texto, 127, L"Tienes la última versión publicada: %hs.", a->p->version);
				texto[127] = 0;
				MessageBoxW(w, hay ? L"No se ha podido consultar. Comprueba la conexión a Internet." : texto,
					    a->p->nombre, MB_OK | (hay ? MB_ICONWARNING : MB_ICONINFORMATION));
			}
		}
		return TRUE;
	}
	}
	return FALSE;
}

void panel_abrir(const struct panel *p)
{
	/* Un diálogo vacío: las piezas se crean al abrirlo, a la escala de la pantalla. */
	static const struct {
		DLGTEMPLATE d;
		WORD menu, clase, titulo;
	} plantilla __attribute__((aligned(4))) = {
		{WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME, 0, 0, 0, 0, 100, 100}, 0, 0, 0};

	struct abierto a = {.p = p};
	ULONG_PTR activo = 0;
	HANDLE estilos = estilos_poner(&activo);
	const INT_PTR actualizar =
		DialogBoxIndirectParamW(NULL, &plantilla.d, GetActiveWindow(), al_dialogo, (LPARAM)&a);
	estilos_quitar(estilos, activo);
	DeleteObject(a.normal);
	DeleteObject(a.media);
	DeleteObject(a.grande);
	if (a.logo)
		DestroyIcon(a.logo);
	if (actualizar == 1)
		aviso_ofrecer();
}
