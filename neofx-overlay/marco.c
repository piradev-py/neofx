/* NeoFX Marco: recorta la cámara en círculo o con esquinas suaves y le pone borde, brillo y sombra.
 * El borde, el brillo y la sombra van por fuera, así que el resultado es algo más grande que la cámara. */
#include <obs-module.h>
#include <graphics/vec2.h>
#include <graphics/vec4.h>
#include <math.h>

static const char *EFECTO =
	"uniform float4x4 ViewProj;\n"
	"uniform texture2d image;\n"
	"uniform float2 total;\n"   /* tamaño del resultado, en píxeles */
	"uniform float2 hueco;\n"   /* tamaño de la cámara recortada */
	"uniform float2 camara;\n"  /* tamaño de la cámara entera */
	"uniform float radio;\n"
	"uniform float borde;\n"
	"uniform float brillo;\n"
	"uniform float sombra;\n"
	"uniform float4 color1;\n"
	"uniform float4 color2;\n"
	"uniform float anim;\n" /* 0 ninguna, 1 giro, 2 destello, 3 respira */
	"uniform float fase;\n" /* de 0 a 1 y vuelta a empezar */
	"sampler_state s { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };\n"
	"struct V { float4 pos : POSITION; float2 uv : TEXCOORD0; };\n"
	"V vs(V v) { V o; o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj); o.uv = v.uv; return o; }\n"
	/* Distancia al contorno redondeado: negativa dentro. */
	"float dist(float2 p, float2 mitad, float r) {\n"
	"  float2 q = abs(p) - mitad + r;\n"
	"  return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;\n"
	"}\n"
	"float4 ps(V v) : TARGET {\n"
	"  float2 p = v.uv * total - total * 0.5;\n"
	"  float2 mitad = hueco * 0.5;\n"
	"  float d = dist(p, mitad, radio);\n"
	"  float fuera = d - borde;\n"
	/* sombra, desplazada hacia abajo */
	"  float ds = dist(p - float2(0.0, sombra * 0.35), mitad, radio) - borde;\n"
	"  float a = sombra > 0.0 ? 0.55 * (1.0 - smoothstep(-sombra * 0.5, sombra * 0.65, ds)) : 0.0;\n"
	"  float4 c = float4(0.0, 0.0, 0.0, a);\n"
	"  float giro = 0.785 + (anim == 1.0 ? fase * 6.2832 : 0.0);\n"
	"  float3 tono = lerp(color1.rgb, color2.rgb, saturate(dot(v.uv - 0.5, float2(cos(giro), sin(giro))) + 0.5));\n"
	"  float fuerza = 1.0;\n"
	"  if (anim == 2.0) {\n"
	/* destello: según el ángulo de cada punto respecto al centro */
	"    float vuelta = atan2(p.y / mitad.y, p.x / mitad.x) / 6.2832;\n"
	"    float luz = pow(saturate(1.0 - abs(frac(vuelta - fase + 0.5) - 0.5) / 0.12), 2.0);\n"
	"    tono = lerp(tono, float3(1.0, 1.0, 1.0), luz * 0.85);\n"
	"    fuerza = 0.6 + luz * 0.55;\n"
	"  } else if (anim == 3.0) {\n"
	"    fuerza = 0.25 + 0.9 * (0.5 - 0.5 * cos(fase * 6.2832));\n"
	"  }\n"
	"  if (brillo > 0.0) {\n"
	"    float g = fuerza * 0.85 * pow(saturate(1.0 - fuera / brillo), 2.0) * saturate(fuera + 0.5);\n"
	"    c = float4(tono * g, g) + c * (1.0 - g);\n"
	"  }\n"
	"  float anillo = saturate(0.5 - fuera);\n"
	"  c = float4(tono, 1.0) * anillo * step(0.01, borde) + c * (1.0 - anillo * step(0.01, borde));\n"
	"  float dentro = saturate(0.5 - d);\n"
	"  float4 t = image.Sample(s, (p + camara * 0.5) / camara);\n"
	/* La imagen llega con el alfa sin premultiplicar. */
	"  float ta = t.a * dentro;\n"
	"  return float4(t.rgb * ta, ta) + c * (1.0 - dentro);\n"
	"}\n"
	"technique Draw { pass { vertex_shader = vs(v); pixel_shader = ps(v); } }\n";

enum { SUAVES, CIRCULO };
enum { NINGUNA, GIRO, DESTELLO, RESPIRA };
/* Segundos que dura una vuelta de cada animación al 100 %. */
static const float PERIODO[] = {1.0f, 6.0f, 4.0f, 3.0f};

struct marco {
	obs_source_t *filtro;
	gs_effect_t *efecto;
	int forma, redondeo, borde, brillo, sombra, animacion;
	float velocidad, fase;
	struct vec4 color1, color2;
};

struct medidas {
	float camara_w, camara_h, hueco_w, hueco_h, radio, borde, brillo, sombra, margen;
};

/* Los grosores se piensan para una cámara de 720 de alto y crecen con ella. */
static bool medir(struct marco *m, struct medidas *d)
{
	obs_source_t *destino = obs_filter_get_target(m->filtro);
	d->camara_w = destino ? (float)obs_source_get_base_width(destino) : 0.0f;
	d->camara_h = destino ? (float)obs_source_get_base_height(destino) : 0.0f;
	if (d->camara_w < 1.0f || d->camara_h < 1.0f)
		return false;
	const float lado = fminf(d->camara_w, d->camara_h), k = lado / 720.0f;
	d->hueco_w = m->forma == CIRCULO ? lado : d->camara_w;
	d->hueco_h = m->forma == CIRCULO ? lado : d->camara_h;
	d->radio = m->forma == CIRCULO ? lado * 0.5f : lado * 0.5f * m->redondeo / 100.0f;
	d->borde = m->borde * k;
	d->brillo = m->brillo * k;
	d->sombra = m->sombra * k;
	d->margen = ceilf(d->borde + fmaxf(d->brillo, d->sombra));
	return true;
}

static const char *marco_nombre(void *u)
{
	UNUSED_PARAMETER(u);
	return "NeoFX Marco";
}

static void marco_actualizar(void *datos, obs_data_t *a)
{
	struct marco *m = datos;
	m->forma = (int)obs_data_get_int(a, "forma");
	m->redondeo = (int)obs_data_get_int(a, "redondeo");
	m->borde = (int)obs_data_get_int(a, "borde");
	m->brillo = (int)obs_data_get_int(a, "brillo");
	m->sombra = (int)obs_data_get_int(a, "sombra");
	m->animacion = (int)obs_data_get_int(a, "animacion");
	if (m->animacion < NINGUNA || m->animacion > RESPIRA)
		m->animacion = NINGUNA;
	m->velocidad = (float)obs_data_get_int(a, "velocidad") / 100.0f;
	vec4_from_rgba(&m->color1, (uint32_t)obs_data_get_int(a, "color1") | 0xFF000000);
	vec4_from_rgba(&m->color2, (uint32_t)obs_data_get_int(a, "color2") | 0xFF000000);
}

static void *marco_crear(obs_data_t *ajustes, obs_source_t *filtro)
{
	struct marco *m = bzalloc(sizeof(*m));
	m->filtro = filtro;
	obs_enter_graphics();
	m->efecto = gs_effect_create(EFECTO, "neofx-marco.effect", NULL);
	obs_leave_graphics();
	marco_actualizar(m, ajustes);
	return m;
}

static void marco_destruir(void *datos)
{
	struct marco *m = datos;
	obs_enter_graphics();
	gs_effect_destroy(m->efecto);
	obs_leave_graphics();
	bfree(m);
}

static void marco_defecto(obs_data_t *a)
{
	obs_data_set_default_int(a, "forma", SUAVES);
	obs_data_set_default_int(a, "redondeo", 18);
	obs_data_set_default_int(a, "borde", 8);
	obs_data_set_default_int(a, "brillo", 30);
	obs_data_set_default_int(a, "sombra", 30);
	obs_data_set_default_int(a, "animacion", NINGUNA);
	obs_data_set_default_int(a, "velocidad", 100);
	obs_data_set_default_int(a, "color1", 0xFFFF5C9B); /* ABGR */
	obs_data_set_default_int(a, "color2", 0xFFFFD24A);
}

static bool al_cambiar_forma(obs_properties_t *props, obs_property_t *p, obs_data_t *a)
{
	UNUSED_PARAMETER(p);
	obs_property_set_visible(obs_properties_get(props, "redondeo"), obs_data_get_int(a, "forma") == SUAVES);
	return true;
}

static obs_properties_t *marco_propiedades(void *u)
{
	UNUSED_PARAMETER(u);
	obs_properties_t *p = obs_properties_create();
	obs_property_t *s =
		obs_properties_add_list(p, "forma", "Forma", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(s, "Esquinas suaves", SUAVES);
	obs_property_list_add_int(s, "Círculo", CIRCULO);
	obs_property_set_modified_callback(s, al_cambiar_forma);
	s = obs_properties_add_int_slider(p, "redondeo", "Redondeo de las esquinas", 0, 100, 1);
	obs_property_int_set_suffix(s, " %");
	obs_properties_add_int_slider(p, "borde", "Grosor del borde", 0, 40, 1);
	obs_properties_add_color(p, "color1", "Color del borde");
	obs_properties_add_color(p, "color2", "Segundo color (degradado)");
	obs_properties_add_int_slider(p, "brillo", "Brillo", 0, 100, 1);
	obs_properties_add_int_slider(p, "sombra", "Sombra", 0, 100, 1);
	s = obs_properties_add_list(p, "animacion", "Animación", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(s, "Ninguna", NINGUNA);
	obs_property_list_add_int(s, "Degradado giratorio", GIRO);
	obs_property_list_add_int(s, "Luz que recorre el borde", DESTELLO);
	obs_property_list_add_int(s, "Brillo que respira", RESPIRA);
	s = obs_properties_add_int_slider(p, "velocidad", "Velocidad de la animación", 25, 300, 5);
	obs_property_int_set_suffix(s, " %");
	return p;
}

static void marco_tick(void *datos, float segundos)
{
	struct marco *m = datos;
	m->fase = fmodf(m->fase + segundos * m->velocidad / PERIODO[m->animacion], 1.0f);
}

static uint32_t marco_ancho(void *datos)
{
	struct marco *m = datos;
	struct medidas d;
	return medir(m, &d) ? (uint32_t)(d.hueco_w + d.margen * 2.0f) : 0;
}

static uint32_t marco_alto(void *datos)
{
	struct marco *m = datos;
	struct medidas d;
	return medir(m, &d) ? (uint32_t)(d.hueco_h + d.margen * 2.0f) : 0;
}

static void poner(gs_effect_t *e, const char *nombre, float v)
{
	gs_effect_set_float(gs_effect_get_param_by_name(e, nombre), v);
}

static void marco_dibujar(void *datos, gs_effect_t *sin_uso)
{
	UNUSED_PARAMETER(sin_uso);
	struct marco *m = datos;
	struct medidas d;
	if (!m->efecto || !medir(m, &d)) {
		obs_source_skip_video_filter(m->filtro);
		return;
	}
	/* La cámara tiene que llegar en una textura aparte: el resultado no mide lo mismo que ella. */
	if (!obs_source_process_filter_begin(m->filtro, GS_RGBA, OBS_NO_DIRECT_RENDERING))
		return;
	const uint32_t w = (uint32_t)(d.hueco_w + d.margen * 2.0f), h = (uint32_t)(d.hueco_h + d.margen * 2.0f);
	struct vec2 v;
	vec2_set(&v, (float)w, (float)h);
	gs_effect_set_vec2(gs_effect_get_param_by_name(m->efecto, "total"), &v);
	vec2_set(&v, d.hueco_w, d.hueco_h);
	gs_effect_set_vec2(gs_effect_get_param_by_name(m->efecto, "hueco"), &v);
	vec2_set(&v, d.camara_w, d.camara_h);
	gs_effect_set_vec2(gs_effect_get_param_by_name(m->efecto, "camara"), &v);
	poner(m->efecto, "radio", d.radio);
	poner(m->efecto, "borde", d.borde);
	poner(m->efecto, "brillo", d.brillo);
	poner(m->efecto, "sombra", d.sombra);
	poner(m->efecto, "anim", (float)m->animacion);
	poner(m->efecto, "fase", m->fase);
	gs_effect_set_vec4(gs_effect_get_param_by_name(m->efecto, "color1"), &m->color1);
	gs_effect_set_vec4(gs_effect_get_param_by_name(m->efecto, "color2"), &m->color2);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	obs_source_process_filter_end(m->filtro, m->efecto, w, h);
	gs_blend_state_pop();
}

struct obs_source_info marco_info = {
	.id = "neofx_marco",
	.type = OBS_SOURCE_TYPE_FILTER,
	.output_flags = OBS_SOURCE_VIDEO,
	.get_name = marco_nombre,
	.create = marco_crear,
	.destroy = marco_destruir,
	.update = marco_actualizar,
	.get_defaults = marco_defecto,
	.get_properties = marco_propiedades,
	.get_width = marco_ancho,
	.get_height = marco_alto,
	.video_tick = marco_tick,
	.video_render = marco_dibujar,
};
