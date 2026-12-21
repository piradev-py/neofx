/* Modos de escena: un filtro para la webcam que recoloca fuentes con una animación.
 * Activar el filtro lleva de A (como estaba todo) a B (el modo); desactivarlo, de B a A.
 *
 * Hilos: todo el estado vive en el hilo gráfico (video_tick). La interfaz solo levanta avisos
 * atómicos y lee la foto del estado que publica el tick. No hay que consultar fuentes con
 * `cerrojo` tomado: OBS puede tener bloqueada su lista de fuentes al llamarnos.
 *
 * El estado NO se guarda en los ajustes del filtro: otros complementos los leen desde sus hilos y
 * escribir en ellos al guardar corrompe la memoria. Va en el apartado propio de la colección. */
#include "telon.h"
#include <graphics/matrix4.h>
#include <math.h>
#include <stdio.h>
#include <windows.h>

OBS_DECLARE_MODULE()

#define ID_MODO "neofx_modo"
#define DURACION 0.8f
#define DIBUJAR_MARCO 0.45f /* cuando la captura ya ha llegado */
#define RECOGER_MARCO 0.2f  /* mientras se va */
#define MARGEN 0.03f /* del alto de la pantalla, alrededor de la captura y la cámara al reaccionar */
#define MAX_PIEZAS 32
#define MAX_ESCENAS 128
#define MAX_ORDEN 256
#define ESPERA_CARGA 10.0f
#define LARGO_UUID 40
#define MAX_ESCENAS_PROPIAS 16

/* De obs-frontend-api.h */
typedef void (*al_guardar_coleccion)(obs_data_t *datos, bool guardando, void *param);
__declspec(dllimport) void obs_frontend_add_save_callback(al_guardar_coleccion f, void *param);
__declspec(dllimport) void obs_frontend_add_preload_callback(al_guardar_coleccion f, void *param);

#define APARTADO "neofx-escenas"

static SRWLOCK cerrojo = SRWLOCK_INIT;
static struct modo_escena *vivos; /* protegida por `cerrojo` */
static obs_data_t *cargado;       /* estados por recoger, por uuid del filtro; protegido por `cerrojo` */
static volatile LONG carga;       /* sube con cada colección que se carga */

/* ---------- Geometría ---------- */

/* Lo que se ve de una fuente, sin importar cómo esté anclada o ajustada en OBS. */
struct caja {
	struct vec2 centro, tam;
	float rot;
};

struct pieza {
	int64_t id;
	struct caja caja_a, de, a;
	struct obs_transform_info info_a; /* para volver exactamente a como estaba */
	struct obs_sceneitem_crop recorte_a;
	bool visible_a, visible_b;
};

/* Posición B colocada a mano, en fracciones de la pantalla. */
struct guardada {
	int64_t id;
	struct caja caja;
	bool visible;
};

/* Las de una escena: cada escena (Game, LOL...) recuerda su propia colocación. */
struct propias {
	char escena[LARGO_UUID];
	size_t n;
	struct guardada g[MAX_PIEZAS];
};

static bool tam_fuente(obs_sceneitem_t *item, struct vec2 *tam)
{
	obs_source_t *s = obs_sceneitem_get_source(item);
	struct obs_sceneitem_crop r;
	obs_sceneitem_get_crop(item, &r);
	vec2_set(tam, (float)((int)obs_source_get_width(s) - r.left - r.right),
		 (float)((int)obs_source_get_height(s) - r.top - r.bottom));
	return tam->x >= 1.0f && tam->y >= 1.0f;
}

/* shortcut: no cuenta lo que quita «recortar al límite»; si alguien lo usa, la fuente dará un salto al arrancar. */
static bool leer_caja(obs_sceneitem_t *item, struct caja *c)
{
	struct matrix4 m;
	struct vec2 t;
	struct obs_transform_info info;
	if (!tam_fuente(item, &t))
		return false;
	obs_sceneitem_get_draw_transform(item, &m);
	obs_sceneitem_get_info2(item, &info);
	vec2_set(&c->centro, m.t.x + (m.x.x * t.x + m.y.x * t.y) * 0.5f, m.t.y + (m.x.y * t.x + m.y.y * t.y) * 0.5f);
	vec2_set(&c->tam, hypotf(m.x.x, m.x.y) * t.x, hypotf(m.y.x, m.y.y) * t.y);
	c->rot = info.rot;
	return true;
}

static void poner_caja(obs_sceneitem_t *item, const struct caja *c, const struct obs_transform_info *original)
{
	struct vec2 t;
	if (!tam_fuente(item, &t))
		return;
	/* Ancla arriba a la izquierda: con el centro, OBS redondea a píxeles y la animación tiembla. */
	struct obs_transform_info info = {.alignment = OBS_ALIGN_LEFT | OBS_ALIGN_TOP,
					  .bounds_type = OBS_BOUNDS_NONE,
					  .bounds_alignment = original->bounds_alignment,
					  .bounds = original->bounds,
					  .rot = c->rot};
	const float w = copysignf(c->tam.x, original->scale.x), h = copysignf(c->tam.y, original->scale.y);
	const float s = sinf(RAD(c->rot)), k = cosf(RAD(c->rot));
	vec2_set(&info.scale, w / t.x, h / t.y);
	vec2_set(&info.pos, c->centro.x - (w * k - h * s) * 0.5f, c->centro.y - (w * s + h * k) * 0.5f);
	obs_sceneitem_set_info2(item, &info);
}

/* Matriz con la que OBS dibujaba la fuente en esa caja. */
static void matriz_de_caja(obs_sceneitem_t *item, const struct caja *c, const struct obs_transform_info *original,
			   struct matrix4 *m)
{
	struct vec2 t;
	matrix4_identity(m);
	if (!tam_fuente(item, &t))
		return;
	const float w = copysignf(c->tam.x, original->scale.x), h = copysignf(c->tam.y, original->scale.y);
	matrix4_scale3f(m, m, w / t.x, h / t.y, 1.0f);
	matrix4_translate3f(m, m, -w * 0.5f, -h * 0.5f, 0.0f);
	matrix4_rotate_aa4f(m, m, 0.0f, 0.0f, 1.0f, RAD(c->rot));
	matrix4_translate3f(m, m, c->centro.x, c->centro.y, 0.0f);
}

static float mezclar(float a, float b, float t)
{
	return a + (b - a) * t;
}

static struct caja mezclar_cajas(const struct caja *a, const struct caja *b, float t)
{
	struct caja c;
	vec2_set(&c.centro, mezclar(a->centro.x, b->centro.x, t), mezclar(a->centro.y, b->centro.y, t));
	vec2_set(&c.tam, mezclar(a->tam.x, b->tam.x, t), mezclar(a->tam.y, b->tam.y, t));
	c.rot = a->rot + remainderf(b->rot - a->rot, 360.0f) * t; /* por el camino corto */
	return c;
}

/* Tamaño máximo con las proporciones de `t` que cabe en w x h. */
static struct vec2 encajar(struct vec2 t, float w, float h)
{
	vec2_mulf(&t, &t, fminf(w / t.x, h / t.y));
	return t;
}

/* ---------- Estado del filtro ---------- */

enum modo { CHARLAR, REACCIONAR, MOVER, N_MODOS };
static const struct {
	const char *id, *texto, *atajo;
} MODOS[N_MODOS] = {
	{"charlar", "Charlar: cámara grande y todo lo de detrás pixelado", "NeoFX: Charlar (activar o desactivar)"},
	{"reaccionar", "Reaccionar: captura con marco y cámara al lado", "NeoFX: Reaccionar (activar o desactivar)"},
	{"mover", "Mover: solo cambia la fuente de sitio, sin fondo ni marco", "NeoFX: Mover (activar o desactivar)"},
};

/* Bloques de 12, 24 y 48 píxeles en una pantalla de 1080. */
static const struct {
	const char *id, *texto;
	uint32_t lineas;
} PIXELADOS[] = {{"fino", "Fino", 360}, {"medio", "Medio", 180}, {"grueso", "Grueso", 90}};
#define N_PIXELADOS (sizeof(PIXELADOS) / sizeof(PIXELADOS[0]))
#define MEDIO 1

enum fase { QUIETO, IDA, VUELTA };

struct modo_escena {
	obs_source_t *filtro;
	obs_hotkey_id atajo;

	/* ajustes */
	enum modo modo;
	char captura[LARGO_UUID], frente[LARGO_UUID];
	bool fondo_colores, marco;
	uint32_t lineas;
	float grosor;
	uint32_t color1, color2, color_marco;

	/* estado, solo en el hilo gráfico */
	bool activo;  /* hay posiciones A guardadas */
	bool en_modo; /* ya se ha atendido la activación */
	enum fase fase;
	float t, espera;
	char webcam[LARGO_UUID], escena[LARGO_UUID];
	struct pieza piezas[MAX_PIEZAS];
	size_t n;
	int64_t orden[MAX_ORDEN]; /* capas de la escena en A, de abajo arriba */
	size_t n_orden;
	obs_source_t *telon;
	float opacidad_de, opacidad_a;

	/* La captura puede estar debajo del juego: cambiarla de capa de golpe se vería como un salto. Por eso
	 * viaja una copia con fundido que dibuja el telón, y la fuente de verdad solo cambia al llegar. */
	int viajera;      /* su pieza, o -1 */
	bool en_vuelo;    /* se ve la copia; la fuente está en A */
	bool posada;      /* la fuente está en B, delante del telón */
	bool fija;        /* ya estaba por encima de la cámara: no viaja como copia */
	bool aterrizar;   /* el viaje acaba en B */
	struct caja vuelo;
	float copia_de, copia_a;

	/* posiciones B colocadas a mano, por modo y escena */
	struct propias propias[N_MODOS][MAX_ESCENAS_PROPIAS];
	size_t n_escenas[N_MODOS];

	/* avisos de la interfaz */
	volatile LONG recolocar, guardar, original;

	/* protegidos por `cerrojo` */
	obs_data_t *foto;
	struct modo_escena *siguiente;

	LONG carga; /* a cuál pertenece este filtro */
};

static void copiar(char *destino, const char *origen)
{
	snprintf(destino, LARGO_UUID, "%s", origen ? origen : "");
}

/* Las posiciones propias de una escena en un modo; con `crear`, hace sitio si no las hay. */
static struct propias *buscar_propias(struct modo_escena *m, enum modo modo, const char *escena, bool crear)
{
	for (size_t i = 0; i < m->n_escenas[modo]; i++)
		if (strcmp(m->propias[modo][i].escena, escena) == 0)
			return &m->propias[modo][i];
	if (!crear)
		return NULL;
	/* shortcut: con más de 16 escenas se pisa la última, sube MAX_ESCENAS_PROPIAS si alguien las usa. */
	if (m->n_escenas[modo] < MAX_ESCENAS_PROPIAS)
		m->n_escenas[modo]++;
	struct propias *p = &m->propias[modo][m->n_escenas[modo] - 1];
	copiar(p->escena, escena);
	p->n = 0;
	return p;
}

/* Olvida las de una escena: vuelve a las posiciones por defecto. */
static void borrar_propias(struct modo_escena *m, enum modo modo, const char *escena)
{
	struct propias *p = buscar_propias(m, modo, escena, false);
	if (p)
		*p = m->propias[modo][--m->n_escenas[modo]];
}

/* ---------- Guardar y recuperar el estado ---------- */

static void caja_a_datos(obs_data_t *d, const struct caja *c)
{
	obs_data_set_vec2(d, "centro", &c->centro);
	obs_data_set_vec2(d, "tam", &c->tam);
	obs_data_set_double(d, "rot_caja", c->rot);
}

static void datos_a_caja(obs_data_t *d, struct caja *c)
{
	obs_data_get_vec2(d, "centro", &c->centro);
	obs_data_get_vec2(d, "tam", &c->tam);
	c->rot = (float)obs_data_get_double(d, "rot_caja");
}

/* Publica una copia del estado; desde ese momento nadie la modifica. */
static void publicar(struct modo_escena *m)
{
	obs_data_t *foto = obs_data_create();
	obs_data_set_bool(foto, "activo", m->activo);
	obs_data_set_string(foto, "webcam", m->webcam);
	obs_data_set_string(foto, "escena", m->escena);

	obs_data_array_t *lista = obs_data_array_create();
	for (size_t i = 0; i < m->n; i++) {
		const struct pieza *p = &m->piezas[i];
		obs_data_t *d = obs_data_create();
		obs_data_set_int(d, "id", p->id);
		caja_a_datos(d, &p->caja_a);
		obs_data_set_vec2(d, "pos", &p->info_a.pos);
		obs_data_set_double(d, "rot", p->info_a.rot);
		obs_data_set_vec2(d, "escala", &p->info_a.scale);
		obs_data_set_int(d, "ancla", p->info_a.alignment);
		obs_data_set_int(d, "limite", p->info_a.bounds_type);
		obs_data_set_int(d, "ancla_limite", p->info_a.bounds_alignment);
		obs_data_set_vec2(d, "tam_limite", &p->info_a.bounds);
		obs_data_set_bool(d, "recortar_limite", p->info_a.crop_to_bounds);
		obs_data_set_int(d, "izq", p->recorte_a.left);
		obs_data_set_int(d, "arr", p->recorte_a.top);
		obs_data_set_int(d, "der", p->recorte_a.right);
		obs_data_set_int(d, "aba", p->recorte_a.bottom);
		obs_data_set_bool(d, "visible", p->visible_a);
		obs_data_array_push_back(lista, d);
		obs_data_release(d);
	}
	obs_data_set_array(foto, "piezas", lista);
	obs_data_array_release(lista);

	lista = obs_data_array_create();
	for (size_t i = 0; i < m->n_orden; i++) {
		obs_data_t *d = obs_data_create();
		obs_data_set_int(d, "id", m->orden[i]);
		obs_data_array_push_back(lista, d);
		obs_data_release(d);
	}
	obs_data_set_array(foto, "orden", lista);
	obs_data_array_release(lista);

	for (int k = 0; k < N_MODOS; k++) {
		obs_data_array_t *escenas = obs_data_array_create();
		for (size_t e = 0; e < m->n_escenas[k]; e++) {
			const struct propias *pr = &m->propias[k][e];
			obs_data_t *propia = obs_data_create();
			obs_data_set_string(propia, "escena", pr->escena);
			lista = obs_data_array_create();
			for (size_t i = 0; i < pr->n; i++) {
				const struct guardada *g = &pr->g[i];
				obs_data_t *d = obs_data_create();
				obs_data_set_int(d, "id", g->id);
				caja_a_datos(d, &g->caja);
				obs_data_set_bool(d, "visible", g->visible);
				obs_data_array_push_back(lista, d);
				obs_data_release(d);
			}
			obs_data_set_array(propia, "piezas", lista);
			obs_data_array_release(lista);
			obs_data_array_push_back(escenas, propia);
			obs_data_release(propia);
		}
		char clave[64];
		snprintf(clave, sizeof(clave), "%s_escenas", MODOS[k].id);
		obs_data_set_array(foto, clave, escenas);
		obs_data_array_release(escenas);
	}

	AcquireSRWLockExclusive(&cerrojo);
	obs_data_t *vieja = m->foto;
	m->foto = foto;
	ReleaseSRWLockExclusive(&cerrojo);
	obs_data_release(vieja);
}

static void recuperar_propias(struct modo_escena *m, int modo, obs_data_t *propia)
{
	const char *escena = obs_data_get_string(propia, "escena");
	obs_data_array_t *lista = obs_data_get_array(propia, "piezas");
	if (*escena && obs_data_array_count(lista)) {
		struct propias *pr = buscar_propias(m, (enum modo)modo, escena, true);
		pr->n = 0;
		for (size_t i = 0; i < obs_data_array_count(lista) && pr->n < MAX_PIEZAS; i++) {
			struct guardada *g = &pr->g[pr->n++];
			obs_data_t *d = obs_data_array_item(lista, i);
			g->id = obs_data_get_int(d, "id");
			datos_a_caja(d, &g->caja);
			g->visible = obs_data_get_bool(d, "visible");
			obs_data_release(d);
		}
	}
	obs_data_array_release(lista);
}

static void recuperar(struct modo_escena *m, obs_data_t *foto)
{
	m->activo = obs_data_get_bool(foto, "activo");
	copiar(m->webcam, obs_data_get_string(foto, "webcam"));
	copiar(m->escena, obs_data_get_string(foto, "escena"));

	obs_data_array_t *lista = obs_data_get_array(foto, "piezas");
	for (size_t i = 0; i < obs_data_array_count(lista) && m->n < MAX_PIEZAS; i++) {
		struct pieza *p = &m->piezas[m->n++];
		obs_data_t *d = obs_data_array_item(lista, i);
		p->id = obs_data_get_int(d, "id");
		datos_a_caja(d, &p->caja_a);
		obs_data_get_vec2(d, "pos", &p->info_a.pos);
		p->info_a.rot = (float)obs_data_get_double(d, "rot");
		obs_data_get_vec2(d, "escala", &p->info_a.scale);
		p->info_a.alignment = (uint32_t)obs_data_get_int(d, "ancla");
		p->info_a.bounds_type = (enum obs_bounds_type)obs_data_get_int(d, "limite");
		p->info_a.bounds_alignment = (uint32_t)obs_data_get_int(d, "ancla_limite");
		obs_data_get_vec2(d, "tam_limite", &p->info_a.bounds);
		p->info_a.crop_to_bounds = obs_data_get_bool(d, "recortar_limite");
		p->recorte_a.left = (int)obs_data_get_int(d, "izq");
		p->recorte_a.top = (int)obs_data_get_int(d, "arr");
		p->recorte_a.right = (int)obs_data_get_int(d, "der");
		p->recorte_a.bottom = (int)obs_data_get_int(d, "aba");
		p->visible_a = obs_data_get_bool(d, "visible");
		obs_data_release(d);
	}
	obs_data_array_release(lista);

	lista = obs_data_get_array(foto, "orden");
	for (size_t i = 0; i < obs_data_array_count(lista) && m->n_orden < MAX_ORDEN; i++) {
		obs_data_t *d = obs_data_array_item(lista, i);
		m->orden[m->n_orden++] = obs_data_get_int(d, "id");
		obs_data_release(d);
	}
	obs_data_array_release(lista);

	for (int k = 0; k < N_MODOS; k++) {
		char clave[64];
		snprintf(clave, sizeof(clave), "%s_escenas", MODOS[k].id);
		obs_data_array_t *escenas = obs_data_get_array(foto, clave);
		if (escenas) {
			for (size_t e = 0; e < obs_data_array_count(escenas); e++) {
				obs_data_t *propia = obs_data_array_item(escenas, e);
				recuperar_propias(m, k, propia);
				obs_data_release(propia);
			}
			obs_data_array_release(escenas);
		} else {
			/* Hasta la 0.9.0 había una sola escena por modo. */
			obs_data_t *propia = obs_data_get_obj(foto, MODOS[k].id);
			if (propia)
				recuperar_propias(m, k, propia);
			obs_data_release(propia);
		}
	}
}

/* ---------- Escenas y fuentes ---------- */

/* Busca por fuente (uuid) o, si uuid es NULL, por número de elemento. */
struct busqueda {
	const char *uuid;
	int64_t id;
	obs_sceneitem_t *item;
};

static bool comparar_item(obs_scene_t *escena, obs_sceneitem_t *item, void *p)
{
	UNUSED_PARAMETER(escena);
	struct busqueda *b = p;
	const bool es = b->uuid ? strcmp(obs_source_get_uuid(obs_sceneitem_get_source(item)), b->uuid) == 0
				: obs_sceneitem_get_id(item) == b->id;
	if (!es)
		return true;
	obs_sceneitem_addref(item);
	b->item = item;
	return false;
}

/* Las dos búsquedas devuelven una referencia: la interfaz puede borrar la fuente en cualquier momento.
 * shortcut: no entran en grupos; hará falta si alguien agrupa la webcam. */
static obs_sceneitem_t *item_por_fuente(obs_source_t *escena, const char *uuid)
{
	struct busqueda b = {.uuid = uuid};
	if (*uuid)
		obs_scene_enum_items(obs_scene_from_source(escena), comparar_item, &b);
	return b.item;
}

static obs_sceneitem_t *item_por_id(obs_source_t *escena, int64_t id)
{
	struct busqueda b = {.id = id};
	obs_scene_enum_items(obs_scene_from_source(escena), comparar_item, &b);
	return b.item;
}

static void poner_visible(obs_sceneitem_t *item, bool visible)
{
	if (obs_sceneitem_visible(item) != visible)
		obs_sceneitem_set_visible(item, visible);
}

struct lista_escenas {
	obs_source_t *escena[MAX_ESCENAS];
	size_t n;
};

static bool apuntar_escena(void *p, obs_source_t *escena)
{
	struct lista_escenas *l = p;
	if (l->n < MAX_ESCENAS && (l->escena[l->n] = obs_source_get_ref(escena)))
		l->n++;
	return true;
}

/* Escena con la webcam; si hay varias, la que se está emitiendo. Devuelve una referencia. */
static obs_source_t *buscar_escena(const char *webcam)
{
	struct lista_escenas l = {.n = 0};
	obs_source_t *elegida = NULL;
	obs_enum_scenes(apuntar_escena, &l);
	for (size_t i = 0; i < l.n; i++) {
		obs_sceneitem_t *item = item_por_fuente(l.escena[i], webcam);
		if (item && (!elegida || (obs_source_active(l.escena[i]) && !obs_source_active(elegida)))) {
			obs_source_release(elegida);
			elegida = obs_source_get_ref(l.escena[i]);
		}
		obs_sceneitem_release(item);
	}
	for (size_t i = 0; i < l.n; i++)
		obs_source_release(l.escena[i]);
	return elegida;
}

/* ---------- Capas y telón ---------- */

static bool apuntar_orden(obs_scene_t *escena, obs_sceneitem_t *item, void *p)
{
	UNUSED_PARAMETER(escena);
	struct modo_escena *m = p;
	if (m->n_orden == MAX_ORDEN)
		return false;
	m->orden[m->n_orden++] = obs_sceneitem_get_id(item);
	return true;
}

static void poner_capa(obs_sceneitem_t *item, int capa)
{
	if (obs_sceneitem_get_order_position(item) != capa)
		obs_sceneitem_set_order_position(item, capa);
}

/* Devuelve las capas a su orden A. Lo que se haya añadido después queda encima. */
static void ordenar_como_a(struct modo_escena *m, obs_source_t *escena)
{
	int capa = 0;
	for (size_t i = 0; i < m->n_orden; i++) {
		obs_sceneitem_t *item = item_por_id(escena, m->orden[i]);
		if (item)
			poner_capa(item, capa++);
		obs_sceneitem_release(item);
	}
}

static struct telon *datos_telon(struct modo_escena *m)
{
	return m->telon ? obs_obj_get_data(m->telon) : NULL;
}

static void quitar_telon(struct modo_escena *m)
{
	if (!m->telon)
		return;
	obs_source_t *escena = obs_get_source_by_uuid(m->escena);
	obs_sceneitem_t *item = escena ? item_por_fuente(escena, obs_source_get_uuid(m->telon)) : NULL;
	if (item)
		obs_sceneitem_remove(item);
	obs_sceneitem_release(item);
	obs_source_release(escena);
	obs_source_release(m->telon);
	m->telon = NULL;
}

/* Es una fuente privada: OBS no la guarda, así que un cierre inesperado no deja restos. */
static void poner_telon(struct modo_escena *m, obs_source_t *escena, obs_source_t *webcam)
{
	if (!m->telon)
		m->telon = obs_source_create_private(ID_TELON, NOMBRE_TELON, NULL);
	struct telon *t = datos_telon(m);
	if (!t)
		return;

	t->cx = obs_source_get_width(escena);
	t->cy = obs_source_get_height(escena);
	t->tipo = m->modo == REACCIONAR && m->fondo_colores ? TELON_COLORES : TELON_DEBAJO;
	t->lineas = m->lineas;
	t->color1 = m->color1;
	t->color2 = m->color2;
	t->color_marco = m->color_marco;
	t->grosor = m->grosor;
	telon_apuntar(&t->escena, escena);
	telon_apuntar(&t->camara, webcam);

	obs_sceneitem_t *item = item_por_fuente(escena, obs_source_get_uuid(m->telon));
	if (!item) {
		item = obs_scene_add(obs_scene_from_source(escena), m->telon);
		if (item) {
			obs_sceneitem_addref(item);
			obs_sceneitem_set_locked(item, true);
		}
	}
	obs_sceneitem_release(item);
}

/* De abajo arriba: lo demás, el telón, la captura si ya ha llegado, la cámara y la fuente elegida. */
static void colocar_capas(struct modo_escena *m, obs_source_t *escena)
{
	obs_sceneitem_t *telon = m->telon ? item_por_fuente(escena, obs_source_get_uuid(m->telon)) : NULL;
	obs_sceneitem_t *camara = item_por_fuente(escena, m->webcam);
	obs_sceneitem_t *frente = item_por_fuente(escena, m->frente);
	obs_sceneitem_t *captura = m->viajera >= 0 ? item_por_id(escena, m->piezas[m->viajera].id) : NULL;
	ordenar_como_a(m, escena);
	if (telon)
		obs_sceneitem_set_order(telon, OBS_ORDER_MOVE_TOP); /* así no cuenta en las posiciones */
	if (camara) {
		int capa = obs_sceneitem_get_order_position(camara);
		if (m->modo != MOVER && frente && frente != captura && obs_sceneitem_get_order_position(frente) < capa)
			obs_sceneitem_set_order_position(frente, capa);
		capa = obs_sceneitem_get_order_position(camara);
		const int capa_captura = captura ? obs_sceneitem_get_order_position(captura) : 0;
		if (telon)
			obs_sceneitem_set_order_position(telon, capa);
		if (captura && m->posada)
			poner_capa(captura, obs_sceneitem_get_order_position(camara) - 1);
		struct telon *t = datos_telon(m);
		if (t)
			t->capa = capa_captura;
	}
	obs_sceneitem_release(captura);
	obs_sceneitem_release(frente);
	obs_sceneitem_release(camara);
	obs_sceneitem_release(telon);
}

/* ---------- De A a B y vuelta ---------- */

static void comparar_otro(obs_source_t *padre, obs_source_t *filtro, void *p)
{
	UNUSED_PARAMETER(padre);
	struct modo_escena **par = p; /* [0] este filtro, [1] el otro encontrado */
	if (filtro == par[0]->filtro || strcmp(obs_source_get_id(filtro), ID_MODO) != 0)
		return;
	struct modo_escena *otro = obs_obj_get_data(filtro);
	if (otro && otro->activo)
		par[1] = otro;
}

/* Si la webcam ya está en otro modo, hereda sus posiciones A: se pasa de B1 a B2 sin volver a A. */
static void heredar(struct modo_escena *m, obs_source_t *webcam)
{
	struct modo_escena *par[2] = {m, NULL};
	obs_source_enum_filters(webcam, comparar_otro, par);
	struct modo_escena *otro = par[1];
	if (!otro)
		return;
	memcpy(m->piezas, otro->piezas, sizeof(m->piezas));
	m->n = otro->n;
	copiar(m->escena, otro->escena);
	copiar(m->webcam, otro->webcam);
	memcpy(m->orden, otro->orden, sizeof(m->orden));
	m->n_orden = otro->n_orden;
	m->telon = otro->telon;
	m->viajera = otro->viajera;
	m->en_vuelo = otro->en_vuelo;
	m->posada = otro->posada;
	m->vuelo = otro->vuelo;
	m->activo = true;

	otro->telon = NULL;
	otro->n = otro->n_orden = 0;
	otro->viajera = -1;
	otro->en_vuelo = otro->posada = false;
	otro->activo = otro->en_modo = false;
	otro->fase = QUIETO;
	publicar(otro);
	obs_source_set_enabled(otro->filtro, false);
}

static struct pieza *anotar_pieza(struct modo_escena *m, obs_sceneitem_t *item)
{
	const int64_t id = obs_sceneitem_get_id(item);
	for (size_t i = 0; i < m->n; i++)
		if (m->piezas[i].id == id)
			return &m->piezas[i];
	if (m->n == MAX_PIEZAS)
		return NULL;
	struct pieza *p = &m->piezas[m->n];
	if (!leer_caja(item, &p->caja_a))
		return NULL;
	p->id = id;
	obs_sceneitem_get_info2(item, &p->info_a);
	obs_sceneitem_get_crop(item, &p->recorte_a);
	p->visible_a = obs_sceneitem_visible(item);
	m->n++;
	return p;
}

static void mover_copia(struct modo_escena *m, const struct caja *c, float opacidad)
{
	struct telon *t = datos_telon(m);
	m->vuelo = *c;
	if (!t)
		return;
	t->centro = c->centro;
	t->medida = c->tam;
	t->rot = RAD(c->rot);
	t->opacidad_copia = opacidad;
}

/* Deja la captura de verdad en A, escondida tras el telón, y pone en su lugar la copia. */
static void despegar(struct modo_escena *m, obs_source_t *escena, bool aterrizar)
{
	struct pieza *p = &m->piezas[m->viajera];
	obs_sceneitem_t *item = item_por_id(escena, p->id);
	struct telon *t = datos_telon(m);
	if (!item || !t) {
		obs_sceneitem_release(item);
		m->viajera = -1;
		return;
	}
	if (m->en_vuelo)
		p->de = m->vuelo;
	else if (!leer_caja(item, &p->de))
		p->de = p->a;
	m->copia_de = m->en_vuelo ? t->opacidad_copia : m->posada && obs_sceneitem_visible(item) ? 1.0f : 0.0f;
	m->copia_a = aterrizar && p->visible_b ? 1.0f : 0.0f;
	m->aterrizar = aterrizar;
	m->en_vuelo = true;
	m->posada = false;

	telon_apuntar(&t->captura, obs_sceneitem_get_source(item));
	t->recorte = p->recorte_a;
	matriz_de_caja(item, &p->caja_a, &p->info_a, &t->matriz);
	t->espejo_x = p->info_a.scale.x < 0.0f;
	t->espejo_y = p->info_a.scale.y < 0.0f;
	t->vuelo = true;
	t->posada = false;
	mover_copia(m, &p->de, m->copia_de);
	obs_sceneitem_set_crop(item, &p->recorte_a);
	obs_sceneitem_set_info2(item, &p->info_a);
	poner_visible(item, p->visible_a);
	obs_sceneitem_release(item);
}

/* Cambia la copia por la captura de verdad, en el mismo sitio: no se nota. */
static void terminar_vuelo(struct modo_escena *m, obs_source_t *escena)
{
	struct pieza *p = &m->piezas[m->viajera];
	struct telon *t = datos_telon(m);
	m->en_vuelo = false;
	m->posada = m->aterrizar;
	if (t) {
		t->vuelo = false;
		t->posada = m->posada;
	}
	if (m->posada) {
		obs_sceneitem_t *item = item_por_id(escena, p->id);
		if (item) {
			poner_caja(item, &p->a, &p->info_a);
			poner_visible(item, p->visible_b);
		}
		obs_sceneitem_release(item);
		colocar_capas(m, escena);
	} else {
		m->viajera = -1;
	}
}

static int indice_a(const struct modo_escena *m, int64_t id)
{
	for (size_t i = 0; i < m->n_orden; i++)
		if (m->orden[i] == id)
			return (int)i;
	return -1;
}

static void empezar(struct modo_escena *m, obs_source_t *escena, enum fase fase)
{
	for (size_t i = 0; i < m->n; i++) {
		struct pieza *p = &m->piezas[i];
		if (m->en_vuelo && (int)i == m->viajera)
			continue;
		obs_sceneitem_t *item = item_por_id(escena, p->id);
		if (!item || !leer_caja(item, &p->de))
			p->de = p->a;
		obs_sceneitem_release(item);
	}
	const struct telon *t = datos_telon(m);
	m->opacidad_de = t ? t->opacidad : 0.0f;
	m->opacidad_a = fase == IDA && m->modo != MOVER ? 1.0f : 0.0f; /* Mover no tiene fondo */
	m->fase = fase;
	m->t = 0.0f;
	publicar(m);
}

/* false: todavía no se puede (escena sin cargar o cámara sin imagen). */
static bool activar(struct modo_escena *m, obs_source_t *webcam)
{
	const char *uuid_webcam = obs_source_get_uuid(webcam);
	if (!m->activo)
		heredar(m, webcam);

	obs_source_t *escena = m->activo ? obs_get_source_by_uuid(m->escena) : buscar_escena(uuid_webcam);
	obs_sceneitem_t *camara = escena ? item_por_fuente(escena, uuid_webcam) : NULL;
	struct vec2 t;
	if (!camara || !tam_fuente(camara, &t)) {
		obs_sceneitem_release(camara);
		obs_source_release(escena);
		return false;
	}
	if (!m->activo) {
		m->n = 0;
		m->viajera = -1;
		m->en_vuelo = m->posada = false;
		copiar(m->escena, obs_source_get_uuid(escena));
		copiar(m->webcam, uuid_webcam);
		m->n_orden = 0;
		obs_scene_enum_items(obs_scene_from_source(escena), apuntar_orden, m);
		m->activo = true;
	}

	/* Charlar no mueve la captura: queda detrás, pixelada como todo lo demás. */
	obs_sceneitem_t *captura = m->modo == REACCIONAR ? item_por_fuente(escena, m->captura) : NULL;
	struct pieza *p_camara = anotar_pieza(m, camara);
	struct pieza *p_captura = captura ? anotar_pieza(m, captura) : NULL;
	obs_sceneitem_t *frente = item_por_fuente(escena, m->frente);
	struct pieza *p_frente = frente ? anotar_pieza(m, frente) : NULL;

	/* Por defecto cada fuente va a su sitio A; el modo cambia solo las suyas. */
	const float W = (float)obs_source_get_width(escena), H = (float)obs_source_get_height(escena);
	for (size_t i = 0; i < m->n; i++)
		m->piezas[i].a = m->piezas[i].caja_a;
	if (p_camara && m->modo == CHARLAR) {
		p_camara->a.tam = encajar(p_camara->caja_a.tam, W * 0.8f, H * 0.8f);
		vec2_set(&p_camara->a.centro, W * 0.5f, H * 0.5f);
		p_camara->a.rot = 0.0f;
	} else if (p_camara && m->modo == MOVER) {
		/* Sin posición guardada, al lado contrario: el sitio de verdad se elige con Guardar. */
		p_camara->a.centro.x = W - p_camara->caja_a.centro.x;
		if (p_frente) /* la vinculada se desplaza lo mismo, para que sigan juntas */
			p_frente->a.centro.x += p_camara->a.centro.x - p_camara->caja_a.centro.x;
	} else if (p_camara) {
		/* La cámara se queda en el lado en el que ya estaba, con la base alineada a la captura. */
		const bool derecha = p_camara->caja_a.centro.x >= W * 0.5f;
		const float g = H * MARGEN;
		float base = H * 0.875f;
		struct caja *c;
		if (p_captura) {
			c = &p_captura->a;
			c->tam = encajar(p_captura->caja_a.tam, W * 0.75f - g * 1.5f, H * 0.75f);
			vec2_set(&c->centro, derecha ? g + c->tam.x * 0.5f : W - g - c->tam.x * 0.5f, H * 0.5f);
			c->rot = 0.0f;
			base = c->centro.y + c->tam.y * 0.5f;
		}
		c = &p_camara->a;
		c->tam = encajar(p_camara->caja_a.tam, W * 0.25f - g * 1.5f, H * 0.75f);
		vec2_set(&c->centro, derecha ? W - g - c->tam.x * 0.5f : g + c->tam.x * 0.5f, base - c->tam.y * 0.5f);
		c->rot = 0.0f;
	}

	/* Si la captura ya estaba por encima de la cámara no cambia de capa: se mueve como las demás. */
	const int antes = m->viajera;
	if (p_captura && indice_a(m, p_captura->id) < indice_a(m, p_camara->id))
		m->viajera = (int)(p_captura - m->piezas);
	if (m->viajera != antes)
		m->en_vuelo = m->posada = false;

	const struct propias *propias = buscar_propias(m, m->modo, m->escena, false);
	for (size_t i = 0; i < m->n; i++) {
		struct pieza *p = &m->piezas[i];
		bool visible = p->visible_a;
		for (size_t k = 0; propias && k < propias->n; k++) {
			const struct guardada *g = &propias->g[k];
			if (g->id != p->id)
				continue;
			vec2_set(&p->a.centro, g->caja.centro.x * W, g->caja.centro.y * H);
			vec2_set(&p->a.tam, g->caja.tam.x * W, g->caja.tam.y * H);
			p->a.rot = g->caja.rot;
			visible = g->visible;
		}
		p->visible_b = visible;
		obs_sceneitem_t *item = (int)i == m->viajera ? NULL : item_por_id(escena, p->id);
		if (item)
			poner_visible(item, visible);
		obs_sceneitem_release(item);
	}

	if (m->modo != MOVER || m->telon) /* si viene de otro modo, el fondo se desvanece */
		poner_telon(m, escena, webcam);
	m->fija = p_captura && p_captura != (m->viajera >= 0 ? &m->piezas[m->viajera] : NULL);
	if (m->fija && datos_telon(m))
		telon_apuntar(&datos_telon(m)->captura, obs_sceneitem_get_source(captura));
	if (m->viajera >= 0)
		despegar(m, escena, p_captura == &m->piezas[m->viajera]);
	colocar_capas(m, escena);
	empezar(m, escena, IDA);
	obs_sceneitem_release(frente);
	obs_sceneitem_release(captura);
	obs_sceneitem_release(camara);
	obs_source_release(escena);
	return true;
}

static bool desactivar(struct modo_escena *m)
{
	obs_source_t *escena = obs_get_source_by_uuid(m->escena);
	if (!escena)
		return false;
	for (size_t i = 0; i < m->n; i++) {
		struct pieza *p = &m->piezas[i];
		obs_sceneitem_t *item = (int)i == m->viajera ? NULL : item_por_id(escena, p->id);
		p->a = p->caja_a;
		if (item)
			poner_visible(item, p->visible_a);
		obs_sceneitem_release(item);
	}
	if (m->viajera >= 0) {
		despegar(m, escena, false);
		colocar_capas(m, escena);
	}
	empezar(m, escena, VUELTA);
	obs_source_release(escena);
	return true;
}

/* Deja las fuentes exactamente como estaban y olvida el modo. */
static void restaurar(struct modo_escena *m)
{
	obs_source_t *escena = obs_get_source_by_uuid(m->escena);
	for (size_t i = 0; escena && i < m->n; i++) {
		const struct pieza *p = &m->piezas[i];
		obs_sceneitem_t *item = item_por_id(escena, p->id);
		if (!item)
			continue;
		obs_sceneitem_set_crop(item, &p->recorte_a);
		obs_sceneitem_set_info2(item, &p->info_a);
		poner_visible(item, p->visible_a);
		obs_sceneitem_release(item);
	}
	if (escena)
		ordenar_como_a(m, escena);
	obs_source_release(escena);
	quitar_telon(m);
	m->viajera = -1;
	m->en_vuelo = m->posada = false;
	m->activo = m->en_modo = false;
	m->fase = QUIETO;
	m->n = m->n_orden = 0;
	publicar(m);
}

static void animar(struct modo_escena *m, float segundos)
{
	m->t = fminf(m->t + segundos / DURACION, 1.0f);
	/* Sale rápida y frena al llegar (ease-out de grado 3: más suave que el de grado 4). */
	const float u = 1.0f - m->t;
	const float t = 1.0f - u * u * u;
	struct telon *telon = datos_telon(m);
	if (telon)
		telon->opacidad = mezclar(m->opacidad_de, m->opacidad_a, t);

	if (m->t >= 1.0f && m->fase == VUELTA) {
		restaurar(m);
		return;
	}
	obs_source_t *escena = obs_get_source_by_uuid(m->escena);
	for (size_t i = 0; escena && i < m->n; i++) {
		const struct pieza *p = &m->piezas[i];
		obs_sceneitem_t *item = item_por_id(escena, p->id);
		const struct caja c = mezclar_cajas(&p->de, &p->a, t);
		if (m->en_vuelo && (int)i == m->viajera)
			mover_copia(m, &c, mezclar(m->copia_de, m->copia_a, t));
		else if (item)
			poner_caja(item, &c, &p->info_a);
		obs_sceneitem_release(item);
	}
	if (m->t >= 1.0f) {
		m->fase = QUIETO;
		if (escena && m->en_vuelo)
			terminar_vuelo(m, escena);
	}
	obs_source_release(escena);
}

/* Segunda animación: el marco se dibuja cuando la captura está en su sitio y se recoge al salir.
 * Durante la ida se queda como esté, para que cambiar un color no lo haga redibujarse. */
static void trazar_marco(struct modo_escena *m, float segundos)
{
	struct telon *t = datos_telon(m);
	if (!t)
		return;
	const bool quiere = m->modo == REACCIONAR && m->marco;
	if (!quiere || m->fase == VUELTA)
		t->trazo = fmaxf(t->trazo - segundos / RECOGER_MARCO, 0.0f);
	else if (m->fase == QUIETO && (m->posada || m->fija))
		t->trazo = fminf(t->trazo + segundos / DIBUJAR_MARCO, 1.0f);
}

static void guardar_propias(struct modo_escena *m)
{
	obs_source_t *escena = obs_get_source_by_uuid(m->escena);
	if (!escena)
		return;
	const float W = (float)obs_source_get_width(escena), H = (float)obs_source_get_height(escena);
	struct propias *pr = buscar_propias(m, m->modo, m->escena, true);
	size_t n = 0;
	for (size_t i = 0; i < m->n; i++) {
		struct guardada *g = &pr->g[n];
		obs_sceneitem_t *item = item_por_id(escena, m->piezas[i].id);
		if (item && leer_caja(item, &g->caja)) {
			g->id = m->piezas[i].id;
			g->visible = obs_sceneitem_visible(item);
			vec2_set(&g->caja.centro, g->caja.centro.x / W, g->caja.centro.y / H);
			vec2_set(&g->caja.tam, g->caja.tam.x / W, g->caja.tam.y / H);
			n++;
		}
		obs_sceneitem_release(item);
	}
	pr->n = n;
	obs_source_release(escena);
	publicar(m);
}

static void modo_tick(void *datos, float segundos)
{
	struct modo_escena *m = datos;
	obs_source_t *webcam = obs_filter_get_parent(m->filtro);
	if (!webcam)
		return;

	/* Filtro copiado a otra cámara: el estado que trae es de la original. */
	if (m->activo && strcmp(m->webcam, obs_source_get_uuid(webcam)) != 0) {
		m->activo = false;
		m->n = m->n_orden = 0;
	}

	if (InterlockedExchange(&m->guardar, 0) && m->en_modo && m->fase == QUIETO)
		guardar_propias(m);
	if (InterlockedExchange(&m->original, 0)) {
		borrar_propias(m, m->modo, m->escena);
		publicar(m);
		InterlockedExchange(&m->recolocar, 1);
	}

	const bool encendido = obs_source_enabled(m->filtro);
	bool pendiente = false;
	if (encendido && (!m->en_modo || m->recolocar)) {
		/* Sin escena o sin imagen de la cámara, reintenta dos veces por segundo. */
		const bool toca = m->espera <= 0.0f || fmodf(m->espera, 0.5f) < segundos;
		if (toca) {
			InterlockedExchange(&m->recolocar, 0);
			m->en_modo = activar(m, webcam);
		}
		pendiente = !m->en_modo;
	} else if (!encendido && m->activo && m->fase != VUELTA) {
		m->en_modo = false;
		pendiente = !desactivar(m);
	}
	m->espera = pendiente ? m->espera + segundos : 0.0f;
	if (m->activo && m->espera > ESPERA_CARGA)
		restaurar(m); /* la escena ya no existe */

	if (m->fase != QUIETO)
		animar(m, segundos);
	trazar_marco(m, segundos);
}

/* ---------- Interfaz ---------- */

static const char *modo_nombre(void *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	return "NeoFX: modo de escena";
}

static void modo_actualizar(void *datos, obs_data_t *ajustes)
{
	struct modo_escena *m = datos;
	m->modo = CHARLAR;
	for (int i = 0; i < N_MODOS; i++)
		if (strcmp(obs_data_get_string(ajustes, "modo"), MODOS[i].id) == 0)
			m->modo = (enum modo)i;
	copiar(m->captura, obs_data_get_string(ajustes, "captura"));
	copiar(m->frente, obs_data_get_string(ajustes, "frente"));
	m->fondo_colores = strcmp(obs_data_get_string(ajustes, "fondo"), "colores") == 0;
	m->lineas = PIXELADOS[MEDIO].lineas;
	for (size_t i = 0; i < N_PIXELADOS; i++)
		if (strcmp(obs_data_get_string(ajustes, "pixelado"), PIXELADOS[i].id) == 0)
			m->lineas = PIXELADOS[i].lineas;
	m->marco = obs_data_get_bool(ajustes, "marco");
	m->grosor = (float)obs_data_get_int(ajustes, "grosor");
	m->color_marco = (uint32_t)obs_data_get_int(ajustes, "color_marco");
	m->color1 = (uint32_t)obs_data_get_int(ajustes, "color1");
	m->color2 = (uint32_t)obs_data_get_int(ajustes, "color2");
	if (m->atajo != OBS_INVALID_HOTKEY_ID)
		obs_hotkey_set_description(m->atajo, MODOS[m->modo].atajo);
	InterlockedExchange(&m->recolocar, 1);
}

static void *modo_crear(obs_data_t *ajustes, obs_source_t *filtro)
{
	struct modo_escena *m = bzalloc(sizeof(*m));
	m->filtro = filtro;
	m->atajo = OBS_INVALID_HOTKEY_ID;
	m->viajera = -1;
	m->carga = carga;

	const char *uuid = obs_source_get_uuid(filtro);
	AcquireSRWLockExclusive(&cerrojo);
	obs_data_t *foto = cargado ? obs_data_get_obj(cargado, uuid) : NULL;
	if (foto)
		obs_data_erase(cargado, uuid);
	ReleaseSRWLockExclusive(&cerrojo);
	/* La primera versión guardaba aquí; ahora que nadie más ve aún estos ajustes, se recoge y se limpia. */
	if (!foto)
		foto = obs_data_get_obj(ajustes, "estado");
	obs_data_erase(ajustes, "estado");
	if (foto) {
		recuperar(m, foto);
		obs_data_release(foto);
	}
	publicar(m);
	AcquireSRWLockExclusive(&cerrojo);
	m->siguiente = vivos;
	vivos = m;
	ReleaseSRWLockExclusive(&cerrojo);
	modo_actualizar(m, ajustes);
	return m;
}

static void modo_destruir(void *datos)
{
	struct modo_escena *m = datos;
	/* Un filtro de la colección anterior puede destruirse tarde, con la nueva ya cargada y los mismos uuid. */
	const bool vigente = m->carga == carga;
	/* Ya no hay ticks: si se borra el filtro con el modo puesto, todo vuelve a su sitio. */
	if (m->activo && vigente)
		restaurar(m);
	quitar_telon(m);

	AcquireSRWLockExclusive(&cerrojo);
	struct modo_escena **p = &vivos;
	while (*p != m)
		p = &(*p)->siguiente;
	*p = m->siguiente;
	/* Por si se deshace el borrado: el filtro vuelve con el mismo uuid y recupera sus posiciones. */
	if (vigente) {
		if (!cargado)
			cargado = obs_data_create();
		obs_data_set_obj(cargado, obs_source_get_uuid(m->filtro), m->foto);
	}
	ReleaseSRWLockExclusive(&cerrojo);
	obs_data_release(m->foto);
	bfree(m);
}

/* Las llama OBS al guardar la colección y justo antes de cargar las fuentes de otra.
 * shortcut: OBS guarda las posiciones un instante antes que esto; si un modo acaba de apagarse justo entre
 * medias y OBS se cae antes del siguiente guardado, esa vuelta se pierde. */
EXPORT void neofx_al_guardar(obs_data_t *datos, bool guardando, void *param)
{
	UNUSED_PARAMETER(param);
	if (!guardando)
		return;
	obs_data_t *apartado = obs_data_create();
	AcquireSRWLockExclusive(&cerrojo);
	for (struct modo_escena *m = vivos; m; m = m->siguiente)
		obs_data_set_obj(apartado, obs_source_get_uuid(m->filtro), m->foto);
	ReleaseSRWLockExclusive(&cerrojo);
	obs_data_set_obj(datos, APARTADO, apartado);
	obs_data_release(apartado);
}

EXPORT void neofx_al_precargar(obs_data_t *datos, bool guardando, void *param)
{
	UNUSED_PARAMETER(guardando);
	UNUSED_PARAMETER(param);
	obs_data_t *nuevo = datos ? obs_data_get_obj(datos, APARTADO) : NULL;
	AcquireSRWLockExclusive(&cerrojo);
	obs_data_t *viejo = cargado;
	cargado = nuevo;
	carga++;
	ReleaseSRWLockExclusive(&cerrojo);
	obs_data_release(viejo);
}

static void al_pulsar_atajo(void *datos, obs_hotkey_id id, obs_hotkey_t *atajo, bool pulsado)
{
	UNUSED_PARAMETER(id);
	UNUSED_PARAMETER(atajo);
	struct modo_escena *m = datos;
	if (pulsado)
		obs_source_set_enabled(m->filtro, !obs_source_enabled(m->filtro));
}

static void modo_anadido(void *datos, obs_source_t *webcam)
{
	struct modo_escena *m = datos;
	char nombre[LARGO_UUID + 16];
	/* El atajo va a nombre de la webcam: OBS no admite atajos en filtros. */
	snprintf(nombre, sizeof(nombre), "neofx_modo.%s", obs_source_get_uuid(m->filtro));
	m->atajo = obs_hotkey_register_source(webcam, nombre, MODOS[m->modo].atajo, al_pulsar_atajo, m);
}

static void modo_quitado(void *datos, obs_source_t *webcam)
{
	UNUSED_PARAMETER(webcam);
	struct modo_escena *m = datos;
	if (m->atajo != OBS_INVALID_HOTKEY_ID)
		obs_hotkey_unregister(m->atajo);
	m->atajo = OBS_INVALID_HOTKEY_ID;
}

static bool al_guardar(obs_properties_t *props, obs_property_t *p, void *datos)
{
	UNUSED_PARAMETER(props);
	UNUSED_PARAMETER(p);
	InterlockedExchange(&((struct modo_escena *)datos)->guardar, 1);
	return false;
}

static bool al_volver_original(obs_properties_t *props, obs_property_t *p, void *datos)
{
	UNUSED_PARAMETER(props);
	UNUSED_PARAMETER(p);
	InterlockedExchange(&((struct modo_escena *)datos)->original, 1);
	return false;
}

struct listado {
	obs_source_t *webcam;
	obs_property_t *captura, *frente;
	int capa_webcam;
};

static bool listar_item(obs_scene_t *escena, obs_sceneitem_t *item, void *p)
{
	UNUSED_PARAMETER(escena);
	struct listado *l = p;
	obs_source_t *s = obs_sceneitem_get_source(item);
	const char *uuid = obs_source_get_uuid(s);
	if (s == l->webcam) {
		l->capa_webcam = obs_sceneitem_get_order_position(item);
		return true;
	}
	if ((obs_source_get_output_flags(s) & OBS_SOURCE_VIDEO) && strcmp(obs_source_get_id(s), ID_TELON) != 0) {
		obs_property_list_add_string(l->captura, obs_source_get_name(s), uuid);
		obs_property_list_add_string(l->frente, obs_source_get_name(s), uuid);
	}
	return true;
}

static void avisar(obs_properties_t *props, const char *texto)
{
	obs_property_t *p = obs_properties_add_text(props, "aviso", texto, OBS_TEXT_INFO);
	obs_property_text_set_info_type(p, OBS_TEXT_INFO_WARNING);
}

/* Cada modo enseña solo lo que usa. */
static bool al_cambiar_modo(obs_properties_t *props, obs_property_t *p, obs_data_t *ajustes)
{
	UNUSED_PARAMETER(p);
	const bool reaccionar = strcmp(obs_data_get_string(ajustes, "modo"), MODOS[REACCIONAR].id) == 0;
	const bool colores = reaccionar && strcmp(obs_data_get_string(ajustes, "fondo"), "colores") == 0;
	obs_property_set_visible(obs_properties_get(props, "captura"), reaccionar);
	obs_property_set_visible(obs_properties_get(props, "fondo"), reaccionar);
	obs_property_set_visible(obs_properties_get(props, "marco"), reaccionar);
	const bool marco = reaccionar && obs_data_get_bool(ajustes, "marco");
	obs_property_set_visible(obs_properties_get(props, "color_marco"), marco);
	obs_property_set_visible(obs_properties_get(props, "grosor"), marco);
	const bool mover = strcmp(obs_data_get_string(ajustes, "modo"), MODOS[MOVER].id) == 0;
	obs_property_set_visible(obs_properties_get(props, "pixelado"), !colores && !mover);
	obs_property_set_description(obs_properties_get(props, "frente"), mover ? "Fuente que se mueve con esta"
										     : "Fuente que pasa al frente con la cámara");
	obs_property_set_visible(obs_properties_get(props, "temporal"), !mover);
	obs_property_set_visible(obs_properties_get(props, "color1"), colores);
	obs_property_set_visible(obs_properties_get(props, "color2"), colores);
	return true;
}

static obs_properties_t *modo_propiedades(void *datos)
{
	struct modo_escena *m = datos;
	obs_properties_t *props = obs_properties_create();
	obs_property_t *p = obs_properties_add_list(props, "modo", "Modo", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	for (int i = 0; i < N_MODOS; i++)
		obs_property_list_add_string(p, MODOS[i].texto, MODOS[i].id);
	obs_property_set_modified_callback(p, al_cambiar_modo);

	p = obs_properties_add_list(props, "fondo", "Fondo", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(p, "Todo lo de detrás, pixelado", "captura");
	obs_property_list_add_string(p, "Dos colores", "colores");
	obs_property_set_modified_callback(p, al_cambiar_modo);
	p = obs_properties_add_list(props, "pixelado", "Tamaño del pixelado", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	for (size_t i = 0; i < N_PIXELADOS; i++)
		obs_property_list_add_string(p, PIXELADOS[i].texto, PIXELADOS[i].id);
	obs_properties_add_color(props, "color1", "Color de arriba");
	obs_properties_add_color(props, "color2", "Color de abajo");
	p = obs_properties_add_list(props, "captura", "Captura de juego o pantalla", OBS_COMBO_TYPE_LIST,
				    OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(p, "(ninguna)", "");

	obs_property_t *marco = obs_properties_add_bool(props, "marco", "Marco en la captura");
	obs_property_set_modified_callback(marco, al_cambiar_modo);
	obs_properties_add_color(props, "color_marco", "Color del marco");
	/* Con más de 20 tocaría la cámara y el borde de la pantalla: el margen es de unos 32. */
	obs_property_t *grosor = obs_properties_add_int_slider(props, "grosor", "Grosor del marco", 1, 20, 1);
	obs_property_int_set_suffix(grosor, " px");
	obs_property_t *frente = obs_properties_add_list(props, "frente", "Fuente que pasa al frente con la cámara",
							 OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(frente, "(ninguna)", "");

	obs_source_t *webcam = m ? obs_filter_get_parent(m->filtro) : NULL;
	obs_source_t *escena = webcam ? buscar_escena(obs_source_get_uuid(webcam)) : NULL;
	if (escena) {
		struct listado l = {webcam, p, frente, 0};
		obs_scene_enum_items(obs_scene_from_source(escena), listar_item, &l);
		if (l.capa_webcam == 0)
			avisar(props, "La cámara es la última de la lista de fuentes. Súbela: las que tenga por encima la "
				      "taparán.");
		obs_source_release(escena);
	} else {
		avisar(props, "Este filtro es para la cámara, que debe estar en una escena y fuera de grupos.");
	}

	obs_properties_add_text(props, "ayuda",
				"Para personalizar: con el modo activo, mueve las fuentes en OBS y pulsa Guardar esta posición.",
				OBS_TEXT_INFO);
	obs_property_t *temporal = obs_properties_add_text(
		props, "temporal",
		"No borres la fuente «" NOMBRE_TELON "»: es temporal y lleva el fondo y el marco. Si la borras, el efecto "
		"desaparece; para recuperarlo, apaga y enciende este filtro.",
		OBS_TEXT_INFO);
	obs_property_text_set_info_type(temporal, OBS_TEXT_INFO_WARNING);
	obs_properties_add_button2(props, "guardar", "Guardar esta posición", al_guardar, m);
	obs_properties_add_button2(props, "original", "Volver al diseño original", al_volver_original, m);
	return props;
}

static void modo_defecto(obs_data_t *ajustes)
{
	obs_data_set_default_string(ajustes, "modo", MODOS[CHARLAR].id);
	obs_data_set_default_string(ajustes, "fondo", "captura");
	obs_data_set_default_string(ajustes, "pixelado", PIXELADOS[MEDIO].id);
	obs_data_set_default_bool(ajustes, "marco", true);
	obs_data_set_default_int(ajustes, "grosor", 6);
	obs_data_set_default_int(ajustes, "color_marco", 0xFFFFFFFF);
	obs_data_set_default_int(ajustes, "color1", 0xFF5A1E3C); /* ABGR */
	obs_data_set_default_int(ajustes, "color2", 0xFF280F14);
}

static enum gs_color_space modo_color(void *datos, size_t n, const enum gs_color_space *preferidos)
{
	obs_source_t *destino = obs_filter_get_target(((struct modo_escena *)datos)->filtro);
	return destino ? obs_source_get_color_space(destino, n, preferidos) : GS_CS_SRGB;
}

/* Sin video_render: OBS dibuja la webcam directamente y el filtro no añade ningún pase. */
static struct obs_source_info info_modo = {
	.id = ID_MODO,
	.type = OBS_SOURCE_TYPE_FILTER,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB,
	.get_name = modo_nombre,
	.create = modo_crear,
	.destroy = modo_destruir,
	.update = modo_actualizar,
	.get_properties = modo_propiedades,
	.get_defaults = modo_defecto,
	.video_tick = modo_tick,
	.video_get_color_space = modo_color,
	.filter_add = modo_anadido,
	.filter_remove = modo_quitado,
};

extern struct obs_source_info info_copia;

bool obs_module_load(void)
{
	obs_register_source(&info_copia);
	obs_register_source(&info_telon);
	obs_register_source(&info_modo);
	obs_frontend_add_save_callback(neofx_al_guardar, NULL);
	obs_frontend_add_preload_callback(neofx_al_precargar, NULL);
	return true;
}

void obs_module_unload(void)
{
	obs_data_release(cargado);
	cargado = NULL;
}
