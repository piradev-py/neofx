/* PROTOTIPO (no se publica): filtro que encuadra la cara usando el detector que trae Windows.
 * El detector corre en un hilo aparte, unas 10 veces por segundo, sobre una copia de 320 px de ancho. */
#include <obs-module.h>
#include <math.h>
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <windows.media.faceanalysis.h>

OBS_DECLARE_MODULE()

#define ANCHO_BUSQUEDA 320
#define CADA_S 0.1f     /* entre búsquedas */
#define SIN_CARA_S 5.0f /* antes de eso se queda donde estaba; después vuelve al plano completo */
#define SUAVIDAD_S 0.18f

typedef __x_ABI_CWindows_CMedia_CFaceAnalysis_CIFaceDetectorStatics Estaticos;
typedef __x_ABI_CWindows_CMedia_CFaceAnalysis_CIFaceDetector Detector;
typedef __x_ABI_CWindows_CMedia_CFaceAnalysis_CIDetectedFace Cara;
typedef __x_ABI_CWindows_CGraphics_CImaging_CISoftwareBitmapFactory Fabrica;
typedef __x_ABI_CWindows_CGraphics_CImaging_CISoftwareBitmap Mapa;
typedef __x_ABI_CWindows_CGraphics_CImaging_CIBitmapBuffer Bloqueo;

/* IMemoryBufferByteAccess no está en las cabeceras del compilador. */
typedef struct Bytes Bytes;
struct BytesVtbl {
	HRESULT(STDMETHODCALLTYPE *QueryInterface)(Bytes *, REFIID, void **);
	ULONG(STDMETHODCALLTYPE *AddRef)(Bytes *);
	ULONG(STDMETHODCALLTYPE *Release)(Bytes *);
	HRESULT(STDMETHODCALLTYPE *GetBuffer)(Bytes *, BYTE **, UINT32 *);
};
struct Bytes {
	const struct BytesVtbl *lpVtbl;
};
static const GUID IID_Bytes = {0x5b0d3235, 0x4dba, 0x4d44, {0x86, 0x5e, 0x8f, 0x1d, 0x0e, 0x4f, 0xd0, 0x4d}};

struct cara {
	obs_source_t *filtro;
	gs_texrender_t *entera, *pequena;
	gs_stagesurf_t *copia;
	bool copia_pendiente;
	float desde_busqueda, desde_cara;
	float zoom;
	bool siguiendo;

	/* Encuadre actual y el que se persigue, en píxeles de la cámara: centro y alto. */
	float cx, cy, ch, ox, oy, oh;
	uint32_t ancho, alto;

	HANDLE hilo, hay_imagen;
	volatile LONG ocupado, salir;
	uint8_t *gris;
	int gw, gh;

	CRITICAL_SECTION cerrojo;
	bool resultado, encontrada;
	float fx, fy, fw, fh; /* caja de la cara en la copia pequeña */
};

/* ---- detector (hilo aparte) ---- */

static HRESULT fabrica(const wchar_t *clase, const GUID *iid, void **salida)
{
	HSTRING nombre = NULL;
	HRESULT r = WindowsCreateString(clase, (UINT32)wcslen(clase), &nombre);
	if (SUCCEEDED(r))
		r = RoGetActivationFactory(nombre, iid, salida);
	WindowsDeleteString(nombre);
	return r;
}

/* Espera a que termine una operación asíncrona de Windows. */
static bool esperar(void *operacion)
{
	IAsyncInfo *info = NULL;
	if (FAILED(IUnknown_QueryInterface((IUnknown *)operacion, &IID_IAsyncInfo, (void **)&info)))
		return false;
	AsyncStatus estado = Started;
	for (int ms = 0; ms < 3000 && SUCCEEDED(IAsyncInfo_get_Status(info, &estado)) && estado == Started; ms++)
		Sleep(1);
	IAsyncInfo_Release(info);
	return estado == Completed;
}

static Mapa *crear_mapa(Fabrica *f, const uint8_t *gris, int w, int h)
{
	Mapa *mapa = NULL;
	Bloqueo *bloqueo = NULL;
	__x_ABI_CWindows_CFoundation_CIMemoryBuffer *memoria = NULL;
	__x_ABI_CWindows_CFoundation_CIMemoryBufferReference *ref = NULL;
	__x_ABI_CWindows_CFoundation_CIClosable *cerrar = NULL;
	Bytes *bytes = NULL;
	BYTE *datos = NULL;
	UINT32 largo = 0;
	bool bien = false;

	if (FAILED(f->lpVtbl->Create(f, BitmapPixelFormat_Gray8, w, h, &mapa)))
		return NULL;
	if (SUCCEEDED(mapa->lpVtbl->LockBuffer(mapa, BitmapBufferAccessMode_Write, &bloqueo)) &&
	    SUCCEEDED(IUnknown_QueryInterface((IUnknown *)bloqueo, &IID___x_ABI_CWindows_CFoundation_CIMemoryBuffer,
					      (void **)&memoria)) &&
	    SUCCEEDED(memoria->lpVtbl->CreateReference(memoria, &ref)) &&
	    SUCCEEDED(IUnknown_QueryInterface((IUnknown *)ref, &IID_Bytes, (void **)&bytes)) &&
	    SUCCEEDED(bytes->lpVtbl->GetBuffer(bytes, &datos, &largo)) && largo >= (UINT32)(w * h)) {
		/* shortcut: filas sin relleno; con 320 px de ancho (múltiplo de 8) es así. */
		memcpy(datos, gris, (size_t)w * h);
		bien = true;
	}
	if (bytes)
		bytes->lpVtbl->Release(bytes);
	if (ref)
		IUnknown_Release((IUnknown *)ref);
	if (memoria)
		IUnknown_Release((IUnknown *)memoria);
	if (bloqueo) {
		/* El detector no puede leer el mapa mientras siga bloqueado. */
		if (SUCCEEDED(IUnknown_QueryInterface((IUnknown *)bloqueo,
						      &IID___x_ABI_CWindows_CFoundation_CIClosable, (void **)&cerrar))) {
			cerrar->lpVtbl->Close(cerrar);
			IUnknown_Release((IUnknown *)cerrar);
		}
		IUnknown_Release((IUnknown *)bloqueo);
	}
	if (!bien) {
		IUnknown_Release((IUnknown *)mapa);
		return NULL;
	}
	return mapa;
}

/* La cara más grande de la imagen. */
static bool buscar(Detector *d, Fabrica *f, struct cara *c, float caja[4])
{
	Mapa *mapa = crear_mapa(f, c->gris, c->gw, c->gh);
	if (!mapa)
		return false;
	__FIAsyncOperation_1___FIVector_1_Windows__CMedia__CFaceAnalysis__CDetectedFace *op = NULL;
	__FIVector_1_Windows__CMedia__CFaceAnalysis__CDetectedFace *lista = NULL;
	unsigned int n = 0;
	float mayor = 0.0f;
	if (SUCCEEDED(d->lpVtbl->DetectFacesAsync(d, mapa, &op)) && esperar(op) &&
	    SUCCEEDED(op->lpVtbl->GetResults(op, &lista)))
		lista->lpVtbl->get_Size(lista, &n);
	for (unsigned int i = 0; i < n; i++) {
		Cara *una = NULL;
		__x_ABI_CWindows_CGraphics_CImaging_CBitmapBounds b;
		if (FAILED(lista->lpVtbl->GetAt(lista, i, &una)))
			continue;
		if (SUCCEEDED(una->lpVtbl->get_FaceBox(una, &b)) && (float)b.Width * b.Height > mayor) {
			mayor = (float)b.Width * b.Height;
			caja[0] = (float)b.X, caja[1] = (float)b.Y, caja[2] = (float)b.Width, caja[3] = (float)b.Height;
		}
		una->lpVtbl->Release(una);
	}
	if (lista)
		lista->lpVtbl->Release(lista);
	if (op)
		op->lpVtbl->Release(op);
	IUnknown_Release((IUnknown *)mapa);
	return mayor > 0.0f;
}

static DWORD WINAPI detectar(void *p)
{
	struct cara *c = p;
	const HRESULT ro = RoInitialize(RO_INIT_MULTITHREADED);
	Estaticos *estaticos = NULL;
	Fabrica *f = NULL;
	Detector *d = NULL;
	__FIAsyncOperation_1_Windows__CMedia__CFaceAnalysis__CFaceDetector *op = NULL;

	if (SUCCEEDED(fabrica(L"Windows.Media.FaceAnalysis.FaceDetector",
			      &IID___x_ABI_CWindows_CMedia_CFaceAnalysis_CIFaceDetectorStatics, (void **)&estaticos)) &&
	    SUCCEEDED(estaticos->lpVtbl->CreateAsync(estaticos, &op)) && esperar(op))
		op->lpVtbl->GetResults(op, &d);
	fabrica(L"Windows.Graphics.Imaging.SoftwareBitmap",
		&IID___x_ABI_CWindows_CGraphics_CImaging_CISoftwareBitmapFactory, (void **)&f);
	if (op)
		op->lpVtbl->Release(op);
	blog(d && f ? LOG_INFO : LOG_ERROR, "[neofx-cara] detector de Windows %s", d && f ? "listo" : "no disponible");

	double suma = 0.0;
	int veces = 0;
	LARGE_INTEGER hz, a, b;
	QueryPerformanceFrequency(&hz);
	while (WaitForSingleObject(c->hay_imagen, INFINITE) == WAIT_OBJECT_0 && !c->salir) {
		float caja[4] = {0};
		if (d && f) {
			QueryPerformanceCounter(&a);
			const bool hay = buscar(d, f, c, caja);
			QueryPerformanceCounter(&b);
			suma += (double)(b.QuadPart - a.QuadPart) * 1000.0 / hz.QuadPart;
			if (++veces % 50 == 0)
				blog(LOG_INFO, "[neofx-cara] búsqueda: %.1f ms de media", suma / veces);
			EnterCriticalSection(&c->cerrojo);
			c->resultado = true;
			c->encontrada = hay;
			c->fx = caja[0], c->fy = caja[1], c->fw = caja[2], c->fh = caja[3];
			LeaveCriticalSection(&c->cerrojo);
		}
		InterlockedExchange(&c->ocupado, 0);
	}
	if (d)
		d->lpVtbl->Release(d);
	if (f)
		f->lpVtbl->Release(f);
	if (estaticos)
		estaticos->lpVtbl->Release(estaticos);
	if (SUCCEEDED(ro))
		RoUninitialize();
	return 0;
}

/* ---- filtro ---- */

static const char *cara_nombre(void *u)
{
	UNUSED_PARAMETER(u);
	return "NeoFX: seguir mi cara (prototipo)";
}

static void cara_actualizar(void *datos, obs_data_t *a)
{
	((struct cara *)datos)->zoom = (float)obs_data_get_int(a, "zoom") / 100.0f;
}

static void *cara_crear(obs_data_t *ajustes, obs_source_t *filtro)
{
	struct cara *c = bzalloc(sizeof(*c));
	c->filtro = filtro;
	InitializeCriticalSection(&c->cerrojo);
	c->hay_imagen = CreateEventW(NULL, FALSE, FALSE, NULL);
	c->hilo = CreateThread(NULL, 0, detectar, c, 0, NULL);
	cara_actualizar(c, ajustes);
	return c;
}

static void cara_destruir(void *datos)
{
	struct cara *c = datos;
	InterlockedExchange(&c->salir, 1);
	SetEvent(c->hay_imagen);
	WaitForSingleObject(c->hilo, INFINITE);
	CloseHandle(c->hilo);
	CloseHandle(c->hay_imagen);
	obs_enter_graphics();
	gs_texrender_destroy(c->entera);
	gs_texrender_destroy(c->pequena);
	gs_stagesurface_destroy(c->copia);
	obs_leave_graphics();
	DeleteCriticalSection(&c->cerrojo);
	bfree(c->gris);
	bfree(c);
}

static void cara_defecto(obs_data_t *a)
{
	obs_data_set_default_int(a, "zoom", 135);
}

static obs_properties_t *cara_propiedades(void *u)
{
	UNUSED_PARAMETER(u);
	obs_properties_t *p = obs_properties_create();
	obs_property_t *z = obs_properties_add_int_slider(p, "zoom", "Zoom", 110, 250, 5);
	obs_property_int_set_suffix(z, " %");
	return p;
}

static float acotar(float v, float a, float b)
{
	return v < a ? a : v > b ? b : v;
}

/* Recoge lo último del detector y acerca el encuadre a su objetivo. */
static void cara_tick(void *datos, float s)
{
	struct cara *c = datos;
	c->desde_busqueda += s;
	c->desde_cara += s;
	if (!c->ancho || !c->alto)
		return;
	const float W = (float)c->ancho, H = (float)c->alto;

	EnterCriticalSection(&c->cerrojo);
	const bool nuevo = c->resultado && c->encontrada;
	c->resultado = false;
	const float k = W / (float)ANCHO_BUSQUEDA;
	const float fx = c->fx * k, fy = c->fy * k, fw = c->fw * k, fh = c->fh * k;
	LeaveCriticalSection(&c->cerrojo);

	if (nuevo) {
		/* Zoom fijo: que no acerque y aleje según cómo gires la cabeza. */
		const float alto = H / c->zoom, ancho = alto * W / H;
		/* El objetivo ya va recortado a los bordes, para que en una esquina no persiga un punto imposible. */
		const float x = acotar(fx + fw * 0.5f, ancho * 0.5f, W - ancho * 0.5f);
		const float y = acotar(fy + fh * 0.5f + alto * 0.05f, alto * 0.5f, H - alto * 0.5f);
		/* Empieza a moverse si te apartas y no para hasta centrarte; así no tiembla estando quieto. */
		const float lejos = fmaxf(fabsf(x - c->ox), fabsf(y - c->oy)) / alto;
		if (lejos > 0.05f || c->oh != alto)
			c->siguiendo = true;
		else if (lejos < 0.015f)
			c->siguiendo = false;
		if (c->siguiendo)
			c->ox = x, c->oy = y, c->oh = alto;
		c->desde_cara = 0.0f;
	} else if (c->desde_cara > SIN_CARA_S) {
		c->ox = W * 0.5f, c->oy = H * 0.5f, c->oh = H;
	}

	const float paso = 1.0f - expf(-s / SUAVIDAD_S);
	c->cx += (c->ox - c->cx) * paso;
	c->cy += (c->oy - c->cy) * paso;
	c->ch += (c->oh - c->ch) * paso;
}

/* Lee la copia pedida en el fotograma anterior (así no se espera a la gráfica) y avisa al detector. */
static void entregar(struct cara *c)
{
	uint8_t *datos;
	uint32_t paso;
	c->copia_pendiente = false;
	if (!gs_stagesurface_map(c->copia, &datos, &paso))
		return;
	for (int y = 0; y < c->gh; y++) {
		const uint8_t *o = datos + (size_t)y * paso;
		uint8_t *d = c->gris + (size_t)y * c->gw;
		for (int x = 0; x < c->gw; x++, o += 4)
			d[x] = (uint8_t)((o[0] * 29 + o[1] * 150 + o[2] * 77) >> 8); /* BGRA */
	}
	gs_stagesurface_unmap(c->copia);
	InterlockedExchange(&c->ocupado, 1);
	SetEvent(c->hay_imagen);
}

static void pintar(gs_texture_t *t, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
	gs_effect_t *e = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_effect_set_texture(gs_effect_get_param_by_name(e, "image"), t);
	while (gs_effect_loop(e, "Draw"))
		gs_draw_sprite_subregion(t, 0, x, y, w, h);
}

static bool capturar(struct cara *c, uint32_t w, uint32_t h)
{
	obs_source_t *destino = obs_filter_get_target(c->filtro);
	const uint32_t marcas = obs_source_get_output_flags(destino);
	struct vec4 nada;
	vec4_zero(&nada);
	gs_texrender_reset(c->entera);
	if (!gs_texrender_begin(c->entera, w, h))
		return false;
	gs_clear(GS_CLEAR_COLOR, &nada, 0.0f, 0);
	gs_ortho(0.0f, (float)w, 0.0f, (float)h, -100.0f, 100.0f);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
	if (destino == obs_filter_get_parent(c->filtro) && !(marcas & (OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_ASYNC)))
		obs_source_default_render(destino);
	else
		obs_source_video_render(destino);
	gs_blend_state_pop();
	gs_texrender_end(c->entera);
	return true;
}

static void cara_dibujar(void *datos, gs_effect_t *nada)
{
	UNUSED_PARAMETER(nada);
	struct cara *c = datos;
	obs_source_t *destino = obs_filter_get_target(c->filtro);
	const uint32_t w = destino ? obs_source_get_base_width(destino) : 0;
	const uint32_t h = destino ? obs_source_get_base_height(destino) : 0;
	if (!w || !h) {
		obs_source_skip_video_filter(c->filtro);
		return;
	}
	if (!c->entera) {
		c->entera = gs_texrender_create(GS_BGRA, GS_ZS_NONE);
		c->pequena = gs_texrender_create(GS_BGRA, GS_ZS_NONE);
	}
	if (w != c->ancho || h != c->alto) {
		c->ancho = w, c->alto = h;
		c->cx = c->ox = w * 0.5f, c->cy = c->oy = h * 0.5f, c->ch = c->oh = (float)h;
		/* La copia pequeña solo se rehace cuando el detector no la está leyendo. */
		if (!c->ocupado) {
			c->gw = ANCHO_BUSQUEDA;
			c->gh = (int)((uint64_t)ANCHO_BUSQUEDA * h / w);
			gs_stagesurface_destroy(c->copia);
			c->copia = gs_stagesurface_create(c->gw, c->gh, GS_BGRA);
			c->gris = brealloc(c->gris, (size_t)c->gw * c->gh);
			c->copia_pendiente = false;
		}
	}
	if (!capturar(c, w, h))
		return;
	gs_texture_t *t = gs_texrender_get_texture(c->entera);

	if (c->copia_pendiente) {
		entregar(c);
	} else if (c->copia && !c->ocupado && c->desde_busqueda >= CADA_S) {
		c->desde_busqueda = 0.0f;
		gs_texrender_reset(c->pequena);
		if (gs_texrender_begin(c->pequena, c->gw, c->gh)) {
			gs_ortho(0.0f, (float)w, 0.0f, (float)h, -100.0f, 100.0f);
			pintar(t, 0, 0, w, h);
			gs_texrender_end(c->pequena);
			gs_stage_texture(c->copia, gs_texrender_get_texture(c->pequena));
			c->copia_pendiente = true;
		}
	}

	const float alto = acotar(c->ch, 16.0f, (float)h), ancho = alto * w / h;
	const float x = acotar(c->cx - ancho * 0.5f, 0.0f, w - ancho);
	const float y = acotar(c->cy - alto * 0.5f, 0.0f, h - alto);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	gs_matrix_push();
	gs_matrix_scale3f(w / ancho, h / alto, 1.0f);
	pintar(t, (uint32_t)x, (uint32_t)y, (uint32_t)ancho, (uint32_t)alto);
	gs_matrix_pop();
	gs_blend_state_pop();
}

static struct obs_source_info info = {
	.id = "neofx_cara",
	.type = OBS_SOURCE_TYPE_FILTER,
	.output_flags = OBS_SOURCE_VIDEO,
	.get_name = cara_nombre,
	.create = cara_crear,
	.destroy = cara_destruir,
	.update = cara_actualizar,
	.get_defaults = cara_defecto,
	.get_properties = cara_propiedades,
	.video_tick = cara_tick,
	.video_render = cara_dibujar,
};

bool obs_module_load(void)
{
	obs_register_source(&info);
	return true;
}
