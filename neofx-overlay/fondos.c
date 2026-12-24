/* NeoFX Fondos: fondos animados que dibuja la tarjeta gráfica, sin vídeo ni imágenes. */
#include "../neofx-video/icono.h"
#include <obs-module.h>
#include <graphics/vec4.h>
#include <math.h>

static const char *EFECTO =
	"uniform float4x4 ViewProj;\n"
	"uniform float aspecto;\n"
	"uniform float t;\n"
	"uniform float fuerza;\n"
	"uniform float4 base;\n"
	"uniform float4 color1;\n"
	"uniform float4 color2;\n"
	"struct V { float4 pos : POSITION; float2 uv : TEXCOORD0; };\n"
	"V vs(V v) { V o; o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj); o.uv = v.uv; return o; }\n"
	"float azar(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }\n"
	/* Ruido de un nivel de gris para que los degradados no salgan a escalones. */
	"float4 acabar(float3 c, float2 uv) { return float4(c + (azar(uv * 913.0) - 0.5) / 255.0, 1.0); }\n"

	/* Ruido suave: la base de la niebla y de la aurora. */
	"float ruido(float2 p) {\n"
	"  float2 i = floor(p), f = frac(p);\n"
	"  f = f * f * (3.0 - 2.0 * f);\n"
	"  return lerp(lerp(azar(i), azar(i + float2(1.0, 0.0)), f.x),\n"
	"              lerp(azar(i + float2(0.0, 1.0)), azar(i + 1.0), f.x), f.y);\n"
	"}\n"
	"float capas(float2 p) {\n"
	"  float s = 0.0, a = 0.5;\n"
	"  for (int i = 0; i < 4; i++) {\n"
	"    s += a * ruido(p);\n"
	"    p = p * 2.03 + 11.7;\n"
	"    a *= 0.5;\n"
	"  }\n"
	"  return s;\n"
	"}\n"

	"float4 aurora(V v) : TARGET {\n"
	"  float x = v.uv.x * aspecto;\n"
	"  float3 c = base.rgb * (1.0 - 0.45 * v.uv.y);\n"
	/* estrellas */
	"  float2 g = float2(x, v.uv.y) * 90.0;\n"
	"  float r = azar(floor(g));\n"
	"  c += step(0.985, r) * (1.0 - smoothstep(0.1, 0.45, length(frac(g) - 0.5))) * (0.45 + 0.35 * sin(t * 1.5 + r * 900.0));\n"
	"  for (int i = 0; i < 3; i++) {\n"
	"    float n = float(i);\n"
	"    float y = 0.34 + 0.15 * n + (ruido(float2(x * 1.3 + t * 0.07 + n * 5.0, t * 0.05)) - 0.5) * 0.38;\n"
	"    float d = v.uv.y - y;\n"
	"    float cortina = d < 0.0 ? exp(d * 6.0) : exp(-d * 30.0);\n"
	"    float hilos = 0.35 + 0.65 * ruido(float2(x * 16.0 + n * 9.0 + sin(t * 0.2 + x * 2.0), t * 0.25));\n"
	"    c += lerp(color1.rgb, color2.rgb, saturate(n * 0.5 + d * -1.2)) * cortina * hilos * fuerza * 0.62;\n"
	"  }\n"
	"  return acabar(c, v.uv);\n"
	"}\n"

	"float4 niebla(V v) : TARGET {\n"
	"  float2 p = float2(v.uv.x * aspecto, v.uv.y) * 2.4;\n"
	"  float2 giro = float2(capas(p + float2(t * 0.06, 0.0)), capas(p + float2(5.2, -t * 0.05)));\n"
	"  float humo = capas(p + giro * 2.2 + float2(-t * 0.03, t * 0.02));\n"
	"  float3 c = lerp(base.rgb, color1.rgb, fuerza * smoothstep(0.30, 0.80, humo));\n"
	"  c = lerp(c, color2.rgb, fuerza * smoothstep(0.45, 0.95, giro.x * humo * 1.9));\n"
	/* chispas que suben */
	"  float2 g = float2(v.uv.x * aspecto, v.uv.y) * 9.0 + float2(sin(t * 0.3 + v.uv.y * 5.0) * 0.4, t * 0.45);\n"
	"  float r = azar(floor(g));\n"
	"  float2 centro = (float2(azar(floor(g) + 3.1), azar(floor(g) + 7.7)) - 0.5) * 0.7;\n"
	"  float chispa = step(0.8, r) * (1.0 - smoothstep(0.0, 0.07, length(frac(g) - 0.5 - centro)));\n"
	"  c += (color2.rgb + 0.4) * chispa * fuerza * (0.6 + 0.4 * sin(t * 3.0 + r * 70.0));\n"
	"  c *= 1.0 - 0.45 * dot(v.uv - 0.5, v.uv - 0.5) * 2.0;\n"
	"  return acabar(c, v.uv);\n"
	"}\n"

	"float4 circuito(V v) : TARGET {\n"
	"  float2 g = float2(v.uv.x * aspecto, v.uv.y) * 13.0;\n"
	"  float2 id = floor(g), f = frac(g) - 0.5;\n"
	/* cada celda decide si se une con la de la derecha y con la de abajo */
	"  float der = step(0.52, azar(id)), izq = step(0.52, azar(id - float2(1.0, 0.0)));\n"
	"  float aba = step(0.62, azar(id + 19.3)), arr = step(0.62, azar(id - float2(0.0, 1.0) + 19.3));\n"
	"  float hor = (f.x > 0.0 ? der : izq) * (1.0 - smoothstep(0.018, 0.045, abs(f.y)));\n"
	"  float ver = (f.y > 0.0 ? aba : arr) * (1.0 - smoothstep(0.018, 0.045, abs(f.x)));\n"
	"  float unido = max(max(der, izq), max(aba, arr));\n"
	"  float nodo = unido * (1.0 - smoothstep(0.015, 0.04, abs(length(f) - 0.1)));\n"
	/* pulsos de luz que recorren filas y columnas */
	"  float ph = pow(frac(g.x * 0.09 - t * 0.22 + azar(float2(id.y, 4.0))), 14.0);\n"
	"  float pv = pow(frac(g.y * 0.09 - t * 0.18 + azar(float2(id.x, 9.0))), 14.0);\n"
	"  float trazo = max(max(hor, ver), nodo);\n"
	"  float3 c = base.rgb + color1.rgb * trazo * 0.30 * fuerza;\n"
	"  c += color2.rgb * (max(hor, nodo) * ph + max(ver, nodo) * pv) * 1.3 * fuerza;\n"
	"  return acabar(c, v.uv);\n"
	"}\n"

	"float4 tramado(V v) : TARGET {\n"
	"  float2 p = float2(v.uv.x * aspecto, v.uv.y);\n"
	/* rejilla girada 45 grados, como una trama de imprenta */
	"  float2 g = float2(p.x + p.y, p.y - p.x) * 0.7071 * 46.0;\n"
	"  float2 centro = (floor(g) + 0.5) / 46.0;\n"
	"  float2 c0 = float2(centro.x - centro.y, centro.x + centro.y) * 0.7071;\n"
	/* el tamaño de cada punto sigue dos oleadas que se cruzan */
	"  float ola = 0.5 + 0.25 * sin(c0.x * 3.1 + c0.y * 2.2 - t * 0.7) + 0.25 * sin(c0.x * 1.4 - c0.y * 4.0 + t * 0.45);\n"
	"  float radio = 0.56 * ola * ola;\n"
	"  float d = length(frac(g) - 0.5);\n"
	"  float suave = fwidth(d);\n"
	"  float punto = 1.0 - smoothstep(radio - suave, radio + suave, d);\n"
	"  float3 tono = lerp(color1.rgb, color2.rgb, saturate(c0.x / aspecto + 0.2 * sin(t * 0.2)));\n"
	"  return acabar(lerp(base.rgb, tono, punto * fuerza * 0.85), v.uv);\n"
	"}\n"

	"float4 degradado(V v) : TARGET {\n"
	"  float2 p = float2(v.uv.x * aspecto, v.uv.y);\n"
	"  float2 a = float2((0.30 + 0.22 * sin(t * 0.23)) * aspecto, 0.35 + 0.25 * cos(t * 0.31));\n"
	"  float2 b = float2((0.72 + 0.20 * cos(t * 0.19)) * aspecto, 0.65 + 0.25 * sin(t * 0.27));\n"
	"  float2 m = float2((0.50 + 0.35 * sin(t * 0.13 + 2.0)) * aspecto, 0.50 + 0.35 * sin(t * 0.17));\n"
	"  float3 c = base.rgb;\n"
	"  c = lerp(c, color1.rgb, fuerza * exp(-dot(p - a, p - a) * 3.0));\n"
	"  c = lerp(c, color2.rgb, fuerza * exp(-dot(p - b, p - b) * 3.0));\n"
	"  c = lerp(c, (color1.rgb + color2.rgb) * 0.5, 0.7 * fuerza * exp(-dot(p - m, p - m) * 5.0));\n"
	"  return acabar(c, v.uv);\n"
	"}\n"

	"float4 ondas(V v) : TARGET {\n"
	"  float x = v.uv.x * aspecto;\n"
	"  float3 c = base.rgb;\n"
	"  for (int i = 0; i < 4; i++) {\n"
	"    float n = float(i);\n"
	"    float y = 0.44 + 0.13 * n + 0.055 * sin(x * (2.0 + n * 0.6) + t * (0.45 + 0.18 * n) + n * 1.7)\n"
	"            + 0.022 * sin(x * 5.3 - t * 0.6 + n * 4.0);\n"
	"    float3 tono = lerp(color1.rgb, color2.rgb, n / 3.0);\n"
	"    c = lerp(c, tono, fuerza * 0.38 * smoothstep(-0.002, 0.002, v.uv.y - y));\n"
	"    c += tono * fuerza * 0.55 * exp(-abs(v.uv.y - y) * 260.0);\n"
	"  }\n"
	"  return acabar(c, v.uv);\n"
	"}\n"

	"float4 particulas(V v) : TARGET {\n"
	"  float2 p = float2(v.uv.x * aspecto, v.uv.y);\n"
	"  float3 c = lerp(base.rgb, base.rgb * 0.55, v.uv.y);\n"
	"  for (int i = 0; i < 3; i++) {\n"
	"    float n = float(i);\n"
	"    float2 g = p * (5.0 + 4.0 * n) + float2(sin(t * 0.2 + n) * 0.3, t * (0.16 + 0.09 * n));\n"
	"    float2 celda = floor(g) + n * 37.0;\n"
	"    float r = azar(celda);\n"
	"    float2 centro = (float2(azar(celda + 3.1), azar(celda + 7.7)) - 0.5) * 0.6;\n"
	"    float d = length(frac(g) - 0.5 - centro);\n"
	"    float lado = 0.035 + 0.085 * r;\n"
	"    float luz = (1.0 - smoothstep(lado * 0.2, lado, d)) * step(0.45, azar(celda + 11.0));\n"
	"    luz *= 0.55 + 0.45 * sin(t * (0.8 + r) + r * 40.0);\n"
	"    c += lerp(color1.rgb, color2.rgb, azar(celda + 5.0)) * luz * fuerza * (1.0 - 0.22 * n);\n"
	"  }\n"
	"  return acabar(c, v.uv);\n"
	"}\n"

	"float4 cuadricula(V v) : TARGET {\n"
	"  const float h = 0.56;\n"
	"  float x = (v.uv.x - 0.5) * aspecto;\n"
	"  float3 c = lerp(base.rgb * 0.45, base.rgb, saturate(v.uv.y / h));\n"
	/* sol con franjas */
	"  float2 s = float2(x, v.uv.y - (h - 0.13));\n"
	"  float sol = saturate((0.19 - length(s)) * 500.0);\n"
	"  sol *= step(0.0, s.y) * step(0.3, frac(s.y * 34.0 - t * 0.25)) + step(s.y, 0.0);\n"
	"  c = lerp(c, lerp(color1.rgb, color2.rgb, saturate(s.y / 0.38 + 0.5)), sol * fuerza * step(v.uv.y, h));\n"
	/* suelo en perspectiva */
	"  float fondo = max(v.uv.y - h, 0.0005);\n"
	"  float2 g = float2(x / fondo * 0.45, 0.16 / fondo + t * 0.7);\n"
	"  float2 ancho = fwidth(g) * 1.2 + 0.015;\n"
	"  float2 linea = 1.0 - smoothstep(float2(0.0, 0.0), ancho, abs(frac(g) - 0.5));\n"
	"  float suelo = saturate(max(linea.x, linea.y)) * saturate(fondo * 7.0) * step(h, v.uv.y);\n"
	"  c += color1.rgb * suelo * fuerza;\n"
	"  c += color2.rgb * exp(-abs(v.uv.y - h) * 28.0) * 0.55 * fuerza;\n"
	"  return acabar(c, v.uv);\n"
	"}\n"

	"float4 hexagonos(V v) : TARGET {\n"
	"  float2 p = float2(v.uv.x * aspecto, v.uv.y) * 11.0 + float2(t * 0.12, t * 0.07);\n"
	"  const float2 paso = float2(1.0, 1.7320508);\n"
	"  float2 a = p - paso * floor(p / paso) - paso * 0.5;\n"
	"  float2 b = (p - paso * 0.5) - paso * floor((p - paso * 0.5) / paso) - paso * 0.5;\n"
	"  float2 q = dot(a, a) < dot(b, b) ? a : b;\n"
	"  float2 celda = floor((p - q) * 2.0 + 0.5);\n"
	"  float2 w = abs(q);\n"
	"  float borde = 0.5 - max(w.x, dot(w, float2(0.5, 0.8660254)));\n"
	"  float r = azar(celda);\n"
	"  float pulso = pow(saturate(sin(t * (0.3 + r * 0.5) + r * 60.0)), 6.0);\n"
	"  float3 c = base.rgb;\n"
	"  c = lerp(c, color2.rgb, pulso * 0.45 * fuerza * smoothstep(0.02, 0.06, borde));\n"
	"  c = lerp(c, color1.rgb, (1.0 - smoothstep(0.012, 0.035, borde)) * (0.22 + 0.5 * pulso) * fuerza);\n"
	"  return acabar(c, v.uv);\n"
	"}\n"

	"technique degradado { pass { vertex_shader = vs(v); pixel_shader = degradado(v); } }\n"
	"technique ondas { pass { vertex_shader = vs(v); pixel_shader = ondas(v); } }\n"
	"technique particulas { pass { vertex_shader = vs(v); pixel_shader = particulas(v); } }\n"
	"technique cuadricula { pass { vertex_shader = vs(v); pixel_shader = cuadricula(v); } }\n"
	"technique hexagonos { pass { vertex_shader = vs(v); pixel_shader = hexagonos(v); } }\n"
	"technique aurora { pass { vertex_shader = vs(v); pixel_shader = aurora(v); } }\n"
	"technique niebla { pass { vertex_shader = vs(v); pixel_shader = niebla(v); } }\n"
	"technique circuito { pass { vertex_shader = vs(v); pixel_shader = circuito(v); } }\n"
	"technique tramado { pass { vertex_shader = vs(v); pixel_shader = tramado(v); } }\n";

static const struct {
	const char *id, *texto;
} ESTILOS[] = {
	{"degradado", "Degradado en movimiento"}, {"ondas", "Ondas"},          {"particulas", "Partículas"},
	{"cuadricula", "Cuadrícula retro"},       {"hexagonos", "Hexágonos"},   {"aurora", "Aurora"},
	{"niebla", "Niebla mágica"},              {"circuito", "Circuito"},
	{"tramado", "Tramado"},
};
#define N_ESTILOS (sizeof(ESTILOS) / sizeof(ESTILOS[0]))

struct fondo {
	gs_effect_t *efecto;
	size_t estilo;
	float velocidad, fuerza, t;
	struct vec4 base, color1, color2;
	uint32_t ancho, alto;
};

static const char *fondo_nombre(void *u)
{
	UNUSED_PARAMETER(u);
	return "NeoFX Fondo";
}

static void fondo_actualizar(void *datos, obs_data_t *a)
{
	struct fondo *f = datos;
	const char *id = obs_data_get_string(a, "estilo");
	f->estilo = 0;
	for (size_t i = 0; i < N_ESTILOS; i++)
		if (strcmp(id, ESTILOS[i].id) == 0)
			f->estilo = i;
	f->velocidad = (float)obs_data_get_int(a, "velocidad") / 100.0f;
	f->fuerza = (float)obs_data_get_int(a, "fuerza") / 100.0f;
	vec4_from_rgba(&f->base, (uint32_t)obs_data_get_int(a, "color_base") | 0xFF000000);
	vec4_from_rgba(&f->color1, (uint32_t)obs_data_get_int(a, "color1") | 0xFF000000);
	vec4_from_rgba(&f->color2, (uint32_t)obs_data_get_int(a, "color2") | 0xFF000000);
}

/* Llena el lienzo de OBS. */
static void medir_lienzo(struct fondo *f)
{
	struct obs_video_info v;
	const bool hay = obs_get_video_info(&v);
	f->ancho = hay ? v.base_width : 1920;
	f->alto = hay ? v.base_height : 1080;
}

static void *fondo_crear(obs_data_t *ajustes, obs_source_t *fuente)
{
	UNUSED_PARAMETER(fuente);
	struct fondo *f = bzalloc(sizeof(*f));
	obs_enter_graphics();
	f->efecto = gs_effect_create(EFECTO, "neofx-fondos.effect", NULL);
	obs_leave_graphics();
	medir_lienzo(f);
	fondo_actualizar(f, ajustes);
	return f;
}

static void fondo_destruir(void *datos)
{
	struct fondo *f = datos;
	obs_enter_graphics();
	gs_effect_destroy(f->efecto);
	obs_leave_graphics();
	bfree(f);
}

static void fondo_defecto(obs_data_t *a)
{
	obs_data_set_default_string(a, "estilo", "degradado");
	obs_data_set_default_int(a, "velocidad", 100);
	obs_data_set_default_int(a, "fuerza", 80);
	obs_data_set_default_int(a, "color_base", 0xFF24100D); /* ABGR */
	obs_data_set_default_int(a, "color1", 0xFFFF5C9B);
	obs_data_set_default_int(a, "color2", 0xFFFFD24A);
}

static obs_properties_t *fondo_propiedades(void *u)
{
	UNUSED_PARAMETER(u);
	obs_properties_t *p = obs_properties_create();
	obs_property_t *s =
		obs_properties_add_list(p, "estilo", "Estilo", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	for (size_t i = 0; i < N_ESTILOS; i++)
		obs_property_list_add_string(s, ESTILOS[i].texto, ESTILOS[i].id);
	obs_properties_add_color(p, "color_base", "Color del fondo");
	obs_properties_add_color(p, "color1", "Color 1");
	obs_properties_add_color(p, "color2", "Color 2");
	s = obs_properties_add_int_slider(p, "fuerza", "Intensidad", 0, 100, 1);
	obs_property_int_set_suffix(s, " %");
	s = obs_properties_add_int_slider(p, "velocidad", "Velocidad", 0, 300, 5);
	obs_property_int_set_suffix(s, " %");
	return p;
}

static void fondo_tick(void *datos, float segundos)
{
	struct fondo *f = datos;
	/* shortcut: cada hora da un salto; así el tiempo no pierde precisión en directos largos. */
	f->t = fmodf(f->t + segundos * f->velocidad, 3600.0f);
	medir_lienzo(f);
}

static uint32_t fondo_ancho(void *datos)
{
	return ((struct fondo *)datos)->ancho;
}

static uint32_t fondo_alto(void *datos)
{
	return ((struct fondo *)datos)->alto;
}

static void poner(gs_effect_t *e, const char *nombre, float v)
{
	gs_effect_set_float(gs_effect_get_param_by_name(e, nombre), v);
}

static void fondo_dibujar(void *datos, gs_effect_t *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	struct fondo *f = datos;
	if (!f->efecto)
		return;
	poner(f->efecto, "aspecto", (float)f->ancho / f->alto);
	poner(f->efecto, "t", f->t);
	poner(f->efecto, "fuerza", f->fuerza);
	gs_effect_set_vec4(gs_effect_get_param_by_name(f->efecto, "base"), &f->base);
	gs_effect_set_vec4(gs_effect_get_param_by_name(f->efecto, "color1"), &f->color1);
	gs_effect_set_vec4(gs_effect_get_param_by_name(f->efecto, "color2"), &f->color2);
	while (gs_effect_loop(f->efecto, ESTILOS[f->estilo].id))
		gs_draw_sprite(NULL, 0, f->ancho, f->alto);
}

struct obs_source_info fondo_info = {
	.id = "neofx_fondo",
	.icon_type = OBS_ICON_TYPE_CUSTOM,
	.get_dark_icon = neofx_icono,
	.get_light_icon = neofx_icono,
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW,
	.get_name = fondo_nombre,
	.create = fondo_crear,
	.destroy = fondo_destruir,
	.update = fondo_actualizar,
	.get_defaults = fondo_defecto,
	.get_properties = fondo_propiedades,
	.get_width = fondo_ancho,
	.get_height = fondo_alto,
	.video_tick = fondo_tick,
	.video_render = fondo_dibujar,
};
