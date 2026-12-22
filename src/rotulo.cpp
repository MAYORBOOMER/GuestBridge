#include "rotulo.hpp"
#include "sala.hpp"

#include <obs-module.h>
#include <graphics/graphics.h>
#include <graphics/vec4.h>
#include <plugin-support.h>
#include <util/platform.h>

#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QPainter>
#include <QString>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

static const char *ID_FILTRO = "dbridge_rotulo";
static const char *ID_SIN = "dbridge_sin_rotulo";
// Nombres que se ven en OBS: siguen su idioma (los de otro idioma los cambia Control::renombrarAntiguo)
#define FILTRO obs_module_text("NameLabelFilter")
#define FILTRO2 obs_module_text("NameLabelFilterNdi")
static const char *ID_ESCENA = "dbridge_escena";
#define FILTRO_ESCENA obs_module_text("NameSceneFilter")
static const char *ESCENA = "GuestBridge";
#define ESCENA_PANTALLAS obs_module_text("NameScreensScene")
static const char *FILTRO_NDI = "GuestBridge NDI"; // el mismo de salidas-persona.cpp

static const uint64_t SEG = 1000000000ULL;
static const uint64_t CADUCA = 12 * SEG;  // sin avisos de Discord: ya no hay nadie hablando
static const uint64_t DESCANSO = 30 * SEG; // animado: no volver a salir hasta 30 s despues de irse
static const float ANIMACION = 0.35f;     // segundos

/* ------------------------------ Estado compartido ------------------------------ */

namespace {
struct Quien {
	std::string nombre;
	bool video = false, habla = false, comparte = false, viendo = false;
	uint32_t ancho = 0, alto = 0;
};
std::mutex mtx;
Rotulos::Config cfg;
uint64_t version = 1; // cambia con la configuracion
std::map<std::string, Quien> gente;
std::string idActivo;
uint64_t ultimoAviso = 0;
std::atomic<bool> omtConRotulo{true}, bridgeConRotulo{true}, otrasConRotulo{true};

// Efecto minimo: textura premultiplicada con opacidad
const char *EFECTO = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float opacidad;
sampler_state suave { Filter = Linear; AddressU = Clamp; AddressV = Clamp; };
struct V { float4 pos : POSITION; float2 uv : TEXCOORD0; };
V VSRotulo(V v) { V o; o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj); o.uv = v.uv; return o; }
float4 PSRotulo(V v) : TARGET { return image.Sample(suave, v.uv) * opacidad; }
technique Draw { pass { vertex_shader = VSRotulo(v); pixel_shader = PSRotulo(v); } }
)";
gs_effect_t *efecto = nullptr; // se crea la primera vez y se comparte
int usosEfecto = 0;            // solo dentro del contexto grafico
thread_local bool dibujando = false;
// Que se esta dibujando ahora (solo cambia mientras se dibuja, en el hilo grafico)
thread_local int dentroDeBridge = 0;            // la escena "GuestBridge"
thread_local int modoOmt = 0;                   // 1: vista de OMT con rotulo; 2: sin rotulo
thread_local gs_texture_t *destino = nullptr;   // adonde dibuja el filtro principal

bool esPantalla(const std::string &clave)
{
	return clave.size() > 9 && clave.compare(clave.size() - 9, 9, "-pantalla") == 0;
}

/* ------------------------------ Filtro ------------------------------ */

struct Filtro {
	obs_source_t *yo;
	std::string clave; // ID de Discord, ID-pantalla, o "activo"
	bool soloNdi = false;

	// Lo que se esta mostrando
	uint64_t versionVista = 0;
	std::string idVisto, titulo, linea2, nombreFuente;
	QImage imagen;
	bool imagenNueva = false;
	int altoImagen = 0;
	gs_texture_t *textura = nullptr;
	gs_texrender_t *lienzo = nullptr;
	obs_source_t *propia = nullptr; // fuente o escena del usuario
	bool propiaActiva = false;
	uint64_t revisarFuente = 0;
	uint32_t quienW = 0, quienH = 0;
	int posicion = 6;

	bool objetivo = false, hablaba = false;
	uint64_t hasta = 0, libreDesde = 0;
	float fase = 0; // 0 = oculto, 1 = visible
};

bool tieneRotulo(obs_source_t *s)
{
	obs_source_t *f = obs_source_get_filter_by_name(s, FILTRO);
	obs_source_release(f);
	return f != nullptr;
}

// Una escena que contiene a un participante no puede ser rotulo: se dibujaria a si misma sin fin
bool haceCirculo(obs_source_t *s)
{
	bool si = tieneRotulo(s);
	obs_source_enum_full_tree(
		s,
		[](obs_source_t *, obs_source_t *hijo, void *p) {
			if (tieneRotulo(hijo))
				*static_cast<bool *>(p) = true;
		},
		&si);
	return si;
}

void activarPropia(Filtro *f, bool activa)
{
	if (!f->propia || f->propiaActiva == activa)
		return;
	f->propiaActiva = activa;
	// Asi las animaciones y videos parten desde el comienzo cada vez que aparece el rotulo
	if (activa) {
		obs_source_inc_showing(f->propia);
		obs_source_inc_active(f->propia);
	} else {
		obs_source_dec_active(f->propia);
		obs_source_dec_showing(f->propia);
	}
}

void soltarPropia(Filtro *f)
{
	activarPropia(f, false);
	obs_source_release(f->propia);
	f->propia = nullptr;
}

QColor aColor(uint32_t c)
{
	return QColor((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, (c >> 24) & 0xFF);
}

// Texto con estilo: nombre en negrita y, si hay, una segunda linea mas chica
QImage pintarTexto(const std::string &titulo, const std::string &linea2, const Rotulos::Config &c, int W, int H)
{
	int px = std::max(12, H * c.tamano / 1000);
	QFont f1(QString::fromStdString(c.letra)), f2(QString::fromStdString(c.letra));
	f1.setPixelSize(px);
	f1.setBold(true);
	f2.setPixelSize(std::max(10, px * 62 / 100));
	QFontMetrics m1(f1), m2(f2);
	int mx = px * 6 / 10, my = px * 3 / 10;
	int maximo = W * 88 / 100 - 2 * mx;
	QString t1 = m1.elidedText(QString::fromStdString(titulo), Qt::ElideRight, maximo);
	QString t2 = m2.elidedText(QString::fromStdString(linea2), Qt::ElideRight, maximo);
	int w = std::max(m1.horizontalAdvance(t1), t2.isEmpty() ? 0 : m2.horizontalAdvance(t2)) + 2 * mx;
	int h = m1.height() + (t2.isEmpty() ? 0 : m2.height()) + 2 * my;
	QImage im(w, h, QImage::Format_ARGB32_Premultiplied);
	im.fill(Qt::transparent);
	QPainter p(&im);
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(aColor(c.fondo));
	p.drawRoundedRect(QRectF(0, 0, w, h), px * 0.22, px * 0.22);
	p.setPen(aColor(c.texto));
	p.setFont(f1);
	p.drawText(mx, my + m1.ascent(), t1);
	if (!t2.isEmpty()) {
		p.setFont(f2);
		p.drawText(mx, my + m1.height() + m2.ascent(), t2);
	}
	p.end();
	return im;
}

void tick(void *d, float segundos)
{
	auto *f = static_cast<Filtro *>(d);
	obs_source_t *padre = obs_filter_get_parent(f->yo);
	if (!padre)
		return;
	uint64_t ahora = os_gettime_ns();
	int W = (int)obs_source_get_base_width(padre), H = (int)obs_source_get_base_height(padre);

	Rotulos::Config c;
	std::string id = f->clave;
	Quien q;
	bool conocido = false, mostrar = false;
	uint64_t ver;
	{
		std::lock_guard<std::mutex> l(mtx);
		ver = version;
		if (id == "activo")
			id = idActivo;
		auto it = gente.find(id);
		if (it != gente.end() && ahora - ultimoAviso < CADUCA) {
			q = it->second;
			conocido = true;
		}
		// Copia liviana: solo el rotulo de esta persona
		mostrar = f->clave == "activo" ? cfg.hablante : esPantalla(f->clave) ? cfg.pantallas : cfg.invitados;
		c.animado = cfg.animado;
		c.segundos = cfg.segundos;
		c.fondo = cfg.fondo;
		c.texto = cfg.texto;
		c.tamano = cfg.tamano;
		c.letra = cfg.letra;
		f->posicion = cfg.posicion;
		// La pantalla que comparte alguien lleva el rotulo de esa persona
		auto p = cfg.personas.find(esPantalla(id) ? id.substr(0, id.size() - 9) : id);
		if (p != cfg.personas.end())
			c.personas[id] = p->second;
	}
	if (Sala::enEspera(id))
		conocido = false; // en espera: ni su nombre
	const Rotulos::Persona r = c.personas.count(id) ? c.personas[id] : Rotulos::Persona();
	bool otraPersona = id != f->idVisto;

	// ---- Que mostrar ----
	std::string titulo = r.titulo.empty() ? q.nombre : r.titulo;
	std::string fuente = r.usaFuente ? r.fuente : std::string();
	if (otraPersona) {
		// En "Hablante activo" cambio la persona: entra de nuevo con su rotulo
		f->idVisto = id;
		f->fase = 0;
		f->hablaba = false;
		f->hasta = f->libreDesde = 0;
	}
	if (fuente != f->nombreFuente || (f->propia && obs_source_removed(f->propia))) {
		soltarPropia(f);
		f->nombreFuente = fuente;
		f->revisarFuente = 0;
	}
	if (!fuente.empty() && ahora >= f->revisarFuente) {
		f->revisarFuente = ahora + SEG;
		if (!f->propia)
			f->propia = obs_get_source_by_name(fuente.c_str());
		if (f->propia && haceCirculo(f->propia))
			soltarPropia(f);
	}
	bool cambiaTexto = ver != f->versionVista || titulo != f->titulo || r.linea2 != f->linea2 || H != f->altoImagen;
	if (!f->propia && !titulo.empty() && H > 0 && cambiaTexto) {
		f->imagen = pintarTexto(titulo, r.linea2, c, W, H);
		f->imagenNueva = true;
		f->altoImagen = H;
		f->versionVista = ver;
		f->titulo = titulo;
		f->linea2 = r.linea2;
	}
	f->quienW = q.ancho;
	f->quienH = q.alto;

	// ---- Cuando mostrarlo ----
	// El texto no va sobre la tarjeta con foto: ahi el nombre ya aparece
	bool hay = mostrar && conocido && (f->propia || (q.video && !titulo.empty()));
	if (c.animado) {
		bool empieza = q.habla && !f->hablaba;
		if (hay && empieza && ahora >= f->libreDesde && ahora >= f->hasta) {
			f->hasta = ahora + (uint64_t)c.segundos * SEG;
			f->libreDesde = f->hasta + DESCANSO;
		}
		f->hablaba = q.habla;
		f->objetivo = hay && ahora < f->hasta;
	} else {
		f->hasta = f->libreDesde = 0;
		f->objetivo = hay;
	}
	float paso = segundos / ANIMACION;
	f->fase = f->objetivo ? std::min(1.0f, f->fase + paso) : std::max(0.0f, f->fase - paso);
	activarPropia(f, f->fase > 0 && obs_source_showing(padre));
}

void dibujar(gs_texture_t *tex, float x, float y, float opacidad)
{
	if (!efecto) {
		char *error = nullptr;
		efecto = gs_effect_create(EFECTO, "dbridge-rotulo", &error);
		if (!efecto)
			obs_log(LOG_ERROR, "rotulo: no se pudo crear el efecto: %s", error ? error : "?");
		bfree(error);
	}
	if (!efecto || !tex)
		return;
	const bool srgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(false);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	gs_effect_set_texture(gs_effect_get_param_by_name(efecto, "image"), tex);
	gs_effect_set_float(gs_effect_get_param_by_name(efecto, "opacidad"), opacidad);
	gs_matrix_push();
	gs_matrix_translate3f(x, y, 0.0f);
	while (gs_effect_loop(efecto, "Draw"))
		gs_draw_sprite(tex, 0, 0, 0);
	gs_matrix_pop();
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(srgb);
}

void render(void *d, gs_effect_t *)
{
	auto *f = static_cast<Filtro *>(d);
	if (f->soloNdi) {
		obs_source_skip_video_filter(f->yo);
		// Mismo destino que el filtro principal: es el dibujo normal. Otro: NDI esta tomando la imagen
		if (gs_get_render_target() == destino)
			return;
	} else {
		gs_texture_t *antes = destino;
		destino = gs_get_render_target();
		obs_source_skip_video_filter(f->yo); // la persona, tal cual
		destino = antes;
		if (modoOmt == 2 || (modoOmt == 0 && !(dentroDeBridge ? bridgeConRotulo : otrasConRotulo)))
			return;
	}
	obs_source_t *padre = obs_filter_get_parent(f->yo);
	if (!padre || f->fase <= 0 || dibujando)
		return;
	float W = (float)obs_source_get_base_width(padre), H = (float)obs_source_get_base_height(padre);
	if (W < 1 || H < 1)
		return;
	float s = f->fase * f->fase * (3 - 2 * f->fase); // entrada y salida suaves
	float margen = H * 0.05f;
	int col = f->posicion % 3, fila = f->posicion / 3;
	// Lugar de algo de tamano "t" dentro de un espacio que empieza en "ini" y mide "largo"
	auto lugar = [margen](int cual, float ini, float largo, float t) {
		if (cual == 1 || t > largo - 2 * margen)
			return ini + (largo - t) / 2;
		return cual == 0 ? ini + margen : ini + largo - margen - t;
	};

	if (f->propia) {
		// La fuente o escena del usuario, a la escala del lienzo: una escena llena la imagen;
		// una fuente suelta (p. ej. un PNG) va en la posicion elegida
		struct obs_video_info vi;
		float w = (float)obs_source_get_width(f->propia), h = (float)obs_source_get_height(f->propia);
		if (w < 1 || h < 1 || !obs_get_video_info(&vi) || !vi.base_width || !vi.base_height)
			return;
		float esc = std::min(W / (float)vi.base_width, H / (float)vi.base_height);
		esc = std::min(esc, std::min(W / w, H / h));
		float x = lugar(col, 0, W, w * esc), y = lugar(fila, 0, H, h * esc);
		if (!f->lienzo)
			f->lienzo = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		gs_texrender_reset(f->lienzo);
		if (gs_texrender_begin(f->lienzo, (uint32_t)W, (uint32_t)H)) {
			struct vec4 nada;
			vec4_zero(&nada);
			gs_clear(GS_CLEAR_COLOR, &nada, 0.0f, 0);
			gs_ortho(0.0f, W, 0.0f, H, -100.0f, 100.0f);
			gs_blend_state_push();
			gs_reset_blend_state();
			gs_matrix_push();
			gs_matrix_translate3f(x, y, 0.0f);
			gs_matrix_scale3f(esc, esc, 1.0f);
			dibujando = true;
			obs_source_video_render(f->propia);
			dibujando = false;
			gs_matrix_pop();
			gs_blend_state_pop();
			gs_texrender_end(f->lienzo);
			dibujar(gs_texrender_get_texture(f->lienzo), 0, 0, s);
		}
		return;
	}

	if (f->imagenNueva && !f->imagen.isNull()) {
		gs_texture_destroy(f->textura);
		const uint8_t *datos = f->imagen.constBits();
		f->textura = gs_texture_create((uint32_t)f->imagen.width(), (uint32_t)f->imagen.height(), GS_BGRA, 1,
					       &datos, 0);
		f->imagenNueva = false;
	}
	if (!f->textura)
		return;
	// Sobre la imagen de la persona y no sobre las franjas negras (p. ej. un telefono en vertical)
	float iw = W, ih = H;
	if (f->quienW && f->quienH) {
		float k = std::min(W / (float)f->quienW, H / (float)f->quienH);
		iw = (float)f->quienW * k;
		ih = (float)f->quienH * k;
	}
	float tw = (float)gs_texture_get_width(f->textura), th = (float)gs_texture_get_height(f->textura);
	float x = lugar(col, (W - iw) / 2, iw, tw), y = lugar(fila, (H - ih) / 2, ih, th);
	// Entra desde el lado mas cercano; en el centro, solo aparece
	float corrido = (1 - s) * H * 0.06f;
	x += corrido * (float)(col - 1);
	if (col == 1)
		y += corrido * (float)(fila - 1);
	dibujar(f->textura, std::round(x), std::round(y), s);
}

void registrarFiltro()
{
	struct obs_source_info i = {};
	i.id = ID_FILTRO;
	i.type = OBS_SOURCE_TYPE_FILTER;
	i.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB | OBS_SOURCE_CAP_DISABLED;
	i.get_name = [](void *) -> const char * {
		return "GuestBridge";
	};
	i.create = [](obs_data_t *aj, obs_source_t *yo) -> void * {
		auto *f = new Filtro();
		f->yo = yo;
		f->clave = obs_data_get_string(aj, "clave");
		f->soloNdi = obs_data_get_bool(aj, "ndi");
		obs_enter_graphics();
		usosEfecto++;
		obs_leave_graphics();
		return f;
	};
	i.destroy = [](void *d) {
		auto *f = static_cast<Filtro *>(d);
		soltarPropia(f);
		obs_enter_graphics();
		gs_texture_destroy(f->textura);
		gs_texrender_destroy(f->lienzo);
		if (--usosEfecto == 0) {
			gs_effect_destroy(efecto);
			efecto = nullptr;
		}
		obs_leave_graphics();
		delete f;
	};
	i.get_properties = [](void *) -> obs_properties_t * {
		obs_properties_t *p = obs_properties_create();
		obs_properties_add_text(p, "nota", obs_module_text("LabelFilterNote"), OBS_TEXT_INFO);
		return p;
	};
	i.video_tick = tick;
	i.video_render = render;
	obs_register_source(&i);
}

/* ------------------------------ Vista para OMT ------------------------------ */

struct Vista {
	obs_source_t *yo, *src;
};

void registrarVista()
{
	struct obs_source_info i = {};
	i.id = ID_SIN;
	i.type = OBS_SOURCE_TYPE_INPUT;
	i.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB | OBS_SOURCE_CAP_DISABLED;
	i.get_name = [](void *) -> const char * {
		return "GuestBridge OMT";
	};
	i.create = [](obs_data_t *aj, obs_source_t *yo) -> void * {
		obs_source_t *s = obs_get_source_by_uuid(obs_data_get_string(aj, "uuid"));
		return s ? new Vista{yo, s} : nullptr;
	};
	i.destroy = [](void *d) {
		auto *v = static_cast<Vista *>(d);
		obs_source_release(v->src);
		delete v;
	};
	i.get_width = [](void *d) {
		return obs_source_get_width(static_cast<Vista *>(d)->src);
	};
	i.get_height = [](void *d) {
		return obs_source_get_height(static_cast<Vista *>(d)->src);
	};
	i.enum_active_sources = [](void *d, obs_source_enum_proc_t cb, void *p) {
		auto *v = static_cast<Vista *>(d);
		cb(v->yo, v->src, p);
	};
	i.video_render = [](void *d, gs_effect_t *) {
		obs_source_t *src = static_cast<Vista *>(d)->src;
		int antes = modoOmt;
		modoOmt = omtConRotulo ? 1 : 2;
		obs_source_video_render(src);
		modoOmt = antes;
	};
	obs_register_source(&i);
}

/* ------------------------------ Marca de la escena "GuestBridge" ------------------------------ */

bool esEscenaBridge(obs_source_t *s)
{
	const char *n = s ? obs_source_get_name(s) : nullptr;
	return n && (strcmp(n, ESCENA) == 0 || strcmp(n, ESCENA_PANTALLAS) == 0);
}

void registrarMarca()
{
	struct obs_source_info i = {};
	i.id = ID_ESCENA;
	i.type = OBS_SOURCE_TYPE_FILTER;
	i.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB | OBS_SOURCE_CAP_DISABLED;
	i.get_name = [](void *) -> const char * {
		return "GuestBridge";
	};
	i.create = [](obs_data_t *, obs_source_t *yo) -> void * {
		return yo;
	};
	i.destroy = [](void *) {};
	i.video_render = [](void *d, gs_effect_t *) {
		auto *yo = static_cast<obs_source_t *>(d);
		// Se mira el nombre porque una escena duplicada se lleva los filtros
		int suma = esEscenaBridge(obs_filter_get_parent(yo)) ? 1 : 0;
		dentroDeBridge += suma;
		obs_source_skip_video_filter(yo);
		dentroDeBridge -= suma;
	};
	obs_register_source(&i);
}

/* ------------------------------ Avisos de discord-capture.js ------------------------------ */

} // namespace

void Rotulos::recibirEstado(obs_data_t *pedido)
{
	std::map<std::string, Quien> nueva;
	obs_data_array_t *lista = obs_data_get_array(pedido, "personas");
	for (size_t i = 0, n = obs_data_array_count(lista); i < n; i++) {
		obs_data_t *p = obs_data_array_item(lista, i);
		Quien q;
		q.nombre = obs_data_get_string(p, "nombre");
		q.video = obs_data_get_bool(p, "video");
		q.habla = obs_data_get_bool(p, "habla");
		q.comparte = obs_data_get_bool(p, "comparte");
		q.viendo = obs_data_get_bool(p, "viendo");
		q.ancho = (uint32_t)std::max(0LL, obs_data_get_int(p, "ancho"));
		q.alto = (uint32_t)std::max(0LL, obs_data_get_int(p, "alto"));
		nueva[obs_data_get_string(p, "id")] = q;
		obs_data_release(p);
	}
	obs_data_array_release(lista);
	std::lock_guard<std::mutex> l(mtx);
	gente = std::move(nueva);
	idActivo = obs_data_get_string(pedido, "activo");
	ultimoAviso = os_gettime_ns();
}

/* ------------------------------ Publico ------------------------------ */

void Rotulos::registrar()
{
	registrarFiltro();
	registrarVista();
	registrarMarca();
}

void Rotulos::setConfig(const Config &c)
{
	std::lock_guard<std::mutex> l(mtx);
	cfg = c;
	version++;
	omtConRotulo = c.enOmt;
	bridgeConRotulo = c.enBridge;
	otrasConRotulo = c.enOtras;
}

Rotulos::Config Rotulos::config()
{
	std::lock_guard<std::mutex> l(mtx);
	return cfg;
}

std::vector<std::pair<std::string, std::string>> Rotulos::enLlamada()
{
	std::vector<std::pair<std::string, std::string>> r;
	std::lock_guard<std::mutex> l(mtx);
	if (os_gettime_ns() - ultimoAviso < CADUCA)
		for (auto &g : gente)
			if (!esPantalla(g.first))
				r.emplace_back(g.first, g.second.nombre);
	return r;
}

bool Rotulos::compartiendo(std::vector<Compartida> &lista)
{
	std::lock_guard<std::mutex> l(mtx);
	if (!ultimoAviso || os_gettime_ns() - ultimoAviso >= CADUCA)
		return false;
	for (auto &g : gente)
		if (g.second.comparte)
			lista.push_back({g.first, g.second.nombre, g.second.viendo});
	return true;
}

void Rotulos::cargar(obs_data_t *d, Config &c)
{
	obs_data_t *r = obs_data_get_obj(d, "rotulos");
	if (!r)
		return;
	if (obs_data_has_user_value(r, "invitados")) {
		c.invitados = obs_data_get_bool(r, "invitados");
		c.hablante = obs_data_get_bool(r, "hablante");
		c.pantallas = obs_data_get_bool(r, "pantallas");
		c.enBridge = obs_data_get_bool(r, "en_bridge");
		c.enOtras = obs_data_get_bool(r, "en_otras");
	} else {
		c.invitados = c.hablante = obs_data_get_bool(r, "activo"); // version anterior: una sola casilla
	}
	c.animado = obs_data_get_bool(r, "animado");
	c.segundos = std::clamp((int)obs_data_get_int(r, "segundos"), 1, 60);
	c.fondo = (uint32_t)obs_data_get_int(r, "fondo");
	c.texto = (uint32_t)obs_data_get_int(r, "texto");
	c.tamano = std::clamp((int)obs_data_get_int(r, "tamano"), 20, 150);
	const char *letra = obs_data_get_string(r, "letra");
	if (*letra)
		c.letra = letra;
	if (obs_data_has_user_value(r, "posicion"))
		c.posicion = std::clamp((int)obs_data_get_int(r, "posicion"), 0, 8);
	c.enNdi = obs_data_get_bool(r, "en_ndi");
	c.enOmt = obs_data_get_bool(r, "en_omt");
	obs_data_t *ps = obs_data_get_obj(r, "personas");
	for (obs_data_item_t *it = ps ? obs_data_first(ps) : nullptr; it; obs_data_item_next(&it)) {
		obs_data_t *o = obs_data_item_get_obj(it);
		Persona p;
		p.usaFuente = obs_data_get_bool(o, "usa_fuente");
		p.titulo = obs_data_get_string(o, "titulo");
		p.linea2 = obs_data_get_string(o, "linea2");
		p.fuente = obs_data_get_string(o, "fuente");
		p.visto = obs_data_get_string(o, "visto");
		c.personas[obs_data_item_get_name(it)] = p;
		obs_data_release(o);
	}
	obs_data_release(ps);
	obs_data_release(r);
}

void Rotulos::guardar(obs_data_t *d, const Config &c)
{
	obs_data_t *r = obs_data_create(), *ps = obs_data_create();
	obs_data_set_bool(r, "invitados", c.invitados);
	obs_data_set_bool(r, "hablante", c.hablante);
	obs_data_set_bool(r, "pantallas", c.pantallas);
	obs_data_set_bool(r, "en_bridge", c.enBridge);
	obs_data_set_bool(r, "en_otras", c.enOtras);
	obs_data_set_bool(r, "animado", c.animado);
	obs_data_set_int(r, "segundos", c.segundos);
	obs_data_set_int(r, "fondo", c.fondo);
	obs_data_set_int(r, "texto", c.texto);
	obs_data_set_int(r, "tamano", c.tamano);
	obs_data_set_string(r, "letra", c.letra.c_str());
	obs_data_set_int(r, "posicion", c.posicion);
	obs_data_set_bool(r, "en_ndi", c.enNdi);
	obs_data_set_bool(r, "en_omt", c.enOmt);
	for (auto &x : c.personas) {
		if (x.second.vacia())
			continue;
		obs_data_t *o = obs_data_create();
		obs_data_set_bool(o, "usa_fuente", x.second.usaFuente);
		obs_data_set_string(o, "titulo", x.second.titulo.c_str());
		obs_data_set_string(o, "linea2", x.second.linea2.c_str());
		obs_data_set_string(o, "fuente", x.second.fuente.c_str());
		obs_data_set_string(o, "visto", x.second.visto.c_str());
		obs_data_set_obj(ps, x.first.c_str(), o);
		obs_data_release(o);
	}
	obs_data_set_obj(r, "personas", ps);
	obs_data_set_obj(d, "rotulos", r);
	obs_data_release(ps);
	obs_data_release(r);
}

// Agrega (o quita) uno de nuestros filtros. Devuelve una referencia, o nulo si no queda puesto
static obs_source_t *ponerFiltro(obs_source_t *src, const char *id, const char *nombre, bool poner,
				 const std::string &clave = std::string(), bool ndi = false)
{
	obs_source_t *f = obs_source_get_filter_by_name(src, nombre);
	if (!poner) {
		if (f)
			obs_source_filter_remove(src, f);
		obs_source_release(f);
		return nullptr;
	}
	if (!f) {
		obs_data_t *aj = obs_data_create();
		obs_data_set_string(aj, "clave", clave.c_str());
		obs_data_set_bool(aj, "ndi", ndi);
		f = obs_source_create_private(id, nombre, aj);
		obs_data_release(aj);
		if (f)
			obs_source_filter_add(src, f);
	}
	return f;
}

void Rotulos::sincronizar()
{
	Config c = config();
	for (const char *n : {ESCENA, ESCENA_PANTALLAS}) {
		obs_source_t *escena = obs_get_source_by_name(n);
		if (escena && obs_scene_from_source(escena))
			obs_source_release(ponerFiltro(escena, ID_ESCENA, FILTRO_ESCENA, c.alguno()));
		obs_source_release(escena);
	}

	std::vector<std::pair<obs_source_t *, std::string>> fuentes;
	obs_enum_sources(
		[](void *p, obs_source_t *s) {
			const char *id = obs_source_get_unversioned_id(s);
			if (!id || strcmp(id, "browser_source") != 0)
				return true;
			obs_data_t *aj = obs_source_get_settings(s);
			std::string url = obs_data_get_string(aj, "url");
			obs_data_release(aj);
			size_t a = url.find("persona.html?");
			if (a == std::string::npos)
				return true;
			std::string clave;
			size_t u = url.find("user=", a);
			if (url.find("activo=1", a) != std::string::npos)
				clave = "activo";
			else if (u != std::string::npos)
				clave = url.substr(u + 5, url.find('&', u) == std::string::npos
								  ? std::string::npos
								  : url.find('&', u) - u - 5);
			if (!clave.empty())
				static_cast<std::vector<std::pair<obs_source_t *, std::string>> *>(p)->emplace_back(
					obs_source_get_ref(s), clave);
			return true;
		},
		&fuentes);

	for (auto &x : fuentes) {
		obs_source_t *src = x.first;
		if (!src)
			continue;
		const std::string &clave = x.second;
		bool poner = clave == "activo" ? c.hablante : esPantalla(clave) ? c.pantallas : c.invitados;
		// Orden (0 = el ultimo que se aplica): rotulo, NDI, rotulo para NDI, filtros del usuario
		obs_source_t *ndi = obs_source_get_filter_by_name(src, FILTRO_NDI);
		obs_source_t *f = ponerFiltro(src, ID_FILTRO, FILTRO, poner, clave);
		obs_source_t *f2 = ponerFiltro(src, ID_FILTRO, FILTRO2, poner && ndi && c.enNdi, clave, true);
		size_t lugar = 0;
		if (f) {
			for (obs_source_t *cada : {f, ndi, f2}) {
				if (!cada)
					continue;
				if (obs_source_filter_get_index(src, cada) != (int)lugar)
					obs_source_filter_set_index(src, cada, lugar);
				lugar++;
			}
		}
		obs_source_release(f2);
		obs_source_release(f);
		obs_source_release(ndi);
		obs_source_release(src);
	}
}

obs_source_t *Rotulos::crearVistaOmt(obs_source_t *src)
{
	obs_data_t *aj = obs_data_create();
	obs_data_set_string(aj, "uuid", obs_source_get_uuid(src));
	obs_source_t *v = obs_source_create_private(ID_SIN, "GuestBridge OMT", aj);
	obs_data_release(aj);
	return v;
}
