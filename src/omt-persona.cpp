#include "omt-persona.hpp"
#include "rotulo.hpp"
#include "omt/libomt.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <obs-module.h>
#include <plugin-support.h>
#include <media-io/audio-io.h>
#include <media-io/video-io.h>
#include <util/platform.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>

/* ------------------------- Libreria OMT (carga en tiempo de uso) ------------------------- */

namespace {
struct LibOmt {
	decltype(&omt_send_create) crear = nullptr;
	decltype(&omt_send_destroy) destruir = nullptr;
	decltype(&omt_send) enviar = nullptr;
	decltype(&omt_send_connections) conexiones = nullptr;
	decltype(&omt_send_getaddress) direccion = nullptr;
	decltype(&omt_setloggingfilename) archivoLog = nullptr;
	decltype(&omt_shutdown) apagar = nullptr;
	bool intentado = false, lista = false;
};
LibOmt lib;
} // namespace

#ifdef _WIN32
static const char *ARCHIVO_OMT = "omt/libomt.dll";
static const char *ARCHIVO_VMX = "omt/libvmx.dll";
#else
static const char *ARCHIVO_OMT = "omt/libomt.so";
static const char *ARCHIVO_VMX = "omt/libvmx.so";
#endif

static std::string rutaCompleta(const char *relativa)
{
	std::string resultado;
	char *ruta = obs_module_file(relativa); // nullptr si el archivo no esta
	if (!ruta)
		return resultado;
	char *abs = os_get_abs_path_ptr(ruta);
	resultado = abs ? abs : ruta;
	bfree(abs);
	bfree(ruta);
	return resultado;
}

static void *abrirLibreria(const std::string &ruta)
{
#ifdef _WIN32
	std::string r = ruta;
	std::replace(r.begin(), r.end(), '/', '\\'); // LoadLibraryEx exige barras invertidas
	wchar_t *w = nullptr;
	os_utf8_to_wcs_ptr(r.c_str(), r.size(), &w);
	if (!w)
		return nullptr;
	HMODULE m = LoadLibraryExW(w, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
	if (!m)
		obs_log(LOG_ERROR, "OMT: Windows no pudo cargar '%s' (error %lu)", r.c_str(), GetLastError());
	bfree(w);
	return reinterpret_cast<void *>(m);
#else
	void *m = dlopen(ruta.c_str(), RTLD_NOW | RTLD_GLOBAL);
	if (!m)
		obs_log(LOG_ERROR, "OMT: %s", dlerror());
	return m;
#endif
}

template<typename F> static bool buscarFuncion(void *modulo, const char *nombre, F &destino)
{
#ifdef _WIN32
	auto p = GetProcAddress(reinterpret_cast<HMODULE>(modulo), nombre);
#else
	void *p = dlsym(modulo, nombre);
#endif
	destino = reinterpret_cast<F>(reinterpret_cast<void *>(p));
	if (!destino)
		obs_log(LOG_ERROR, "OMT: falta la funcion %s en la libreria", nombre);
	return destino != nullptr;
}

bool OmtPersona::archivosPresentes()
{
	return !rutaCompleta(ARCHIVO_OMT).empty() && !rutaCompleta(ARCHIVO_VMX).empty();
}

static bool cargarLibreria()
{
	if (lib.intentado)
		return lib.lista;
	std::string omt = rutaCompleta(ARCHIVO_OMT), vmx = rutaCompleta(ARCHIVO_VMX);
	if (omt.empty() || vmx.empty())
		return false; // no se marca como intentado: quiza los copien despues
	lib.intentado = true;

	// libvmx (el codec) primero: libomt la busca por nombre y encuentra esta, ya cargada
	if (!abrirLibreria(vmx))
		return false;
	void *m = abrirLibreria(omt); // nunca se descarga: su motor interno (.NET AOT) no lo permite
	if (!m)
		return false;
	bool ok = buscarFuncion(m, "omt_send_create", lib.crear);
	ok = buscarFuncion(m, "omt_send_destroy", lib.destruir) && ok;
	ok = buscarFuncion(m, "omt_send", lib.enviar) && ok;
	ok = buscarFuncion(m, "omt_send_connections", lib.conexiones) && ok;
	ok = buscarFuncion(m, "omt_send_getaddress", lib.direccion) && ok;
	ok = buscarFuncion(m, "omt_setloggingfilename", lib.archivoLog) && ok;
	ok = buscarFuncion(m, "omt_shutdown", lib.apagar) && ok;
	if (!ok)
		return false;

	// Registro propio: el archivo por defecto es uno por programa y chocaria con el del plugin OMT
	char *dir = obs_module_config_path("");
	if (dir) {
		os_mkdirs(dir);
		bfree(dir);
	}
	char *log = obs_module_config_path("omt.log");
	if (log) {
		os_unlink(log); // solo el de esta sesion
		char *abs = os_get_abs_path_ptr(log); // puede ser nullptr si aun no existe
		lib.archivoLog(abs ? abs : log);
		bfree(abs);
		bfree(log);
	}
	lib.lista = true;
	obs_log(LOG_INFO, "OMT: libreria cargada");
	return true;
}

void OmtPersona::apagarLibreria()
{
	if (!lib.lista)
		return;
	lib.apagar();
	lib.lista = false; // intentado sigue en true: no se vuelve a usar en esta sesion
}

/* ------------------------------ Envio (hilos de OBS) ------------------------------ */

namespace {
// Lo que comparten el emisor y los hilos de video y audio de OBS. Vive mientras alguno lo use.
struct Envio {
	std::mutex mtxVideo, mtxAudio; // OMT no deja destruir el emisor mientras se envia
	omt_send_t *omt = nullptr;     // se cambia solo con los dos candados tomados
	std::atomic<bool> hayReceptores{false};

	// Video (se escribe con la salida apagada)
	uint32_t ancho = 0, alto = 0, fpsN = 30, fpsD = 1, divisor = 1, contador = 0;
	std::vector<uint8_t> bufVideo;
	// Audio
	uint32_t canales = 2, frecuencia = 48000;
	std::vector<float> bufAudio;

	void video(struct video_data *f)
	{
		if (divisor > 1 && (contador++ % divisor) != 0)
			return;
		std::lock_guard<std::mutex> l(mtxVideo);
		if (!omt || !ancho || !alto || !f->data[0] || !f->data[1])
			return;
		// NV12 en un solo bloque: plano Y y despues UV, sin el relleno de cada linea
		size_t tam = (size_t)ancho * alto * 3 / 2;
		bufVideo.resize(tam);
		uint8_t *d = bufVideo.data();
		for (uint32_t y = 0; y < alto; y++, d += ancho)
			memcpy(d, f->data[0] + (size_t)y * f->linesize[0], ancho);
		for (uint32_t y = 0; y < alto / 2; y++, d += ancho)
			memcpy(d, f->data[1] + (size_t)y * f->linesize[1], ancho);

		OMTMediaFrame m = {};
		m.Type = OMTFrameType_Video;
		m.Codec = OMTCodec_NV12;
		m.Timestamp = (int64_t)(f->timestamp / 100); // OMT cuenta de a 100 ns
		m.Width = (int)ancho;
		m.Height = (int)alto;
		m.Stride = (int)ancho;
		m.FrameRateN = (int)fpsN;
		m.FrameRateD = (int)(fpsD * divisor);
		m.AspectRatio = (float)ancho / (float)alto;
		m.ColorSpace = OMTColorSpace_BT709;
		m.Data = bufVideo.data();
		m.DataLength = (int)tam;
		lib.enviar(omt, &m);
	}

	void audio(const struct audio_data *a, bool silenciado)
	{
		if (!hayReceptores || !a->frames)
			return;
		std::lock_guard<std::mutex> l(mtxAudio);
		if (!omt)
			return;
		size_t n = a->frames;
		bufAudio.assign(n * canales, 0.0f);
		for (uint32_t c = 0; c < canales && !silenciado; c++) {
			const uint8_t *orig = a->data[c] ? a->data[c] : a->data[0];
			if (orig)
				memcpy(bufAudio.data() + c * n, orig, n * sizeof(float));
		}
		OMTMediaFrame m = {};
		m.Type = OMTFrameType_Audio;
		m.Codec = OMTCodec_FPA1;
		m.Timestamp = (int64_t)(a->timestamp / 100);
		m.SampleRate = (int)frecuencia;
		m.Channels = (int)canales;
		m.SamplesPerChannel = (int)n;
		m.Data = bufAudio.data();
		m.DataLength = (int)(n * canales * sizeof(float));
		lib.enviar(omt, &m);
	}
};

struct SalidaOmt {
	obs_output_t *output;
	std::shared_ptr<Envio> envio;
};
} // namespace

// Salida "raw" propia: OBS solo entrega los cuadros en memoria si una salida los pide
void OmtPersona::registrarSalida()
{
	struct obs_output_info info = {};
	info.id = "dbridge_omt";
	info.flags = OBS_OUTPUT_VIDEO;
	info.get_name = [](void *) -> const char * {
		return "GuestBridge OMT";
	};
	info.create = [](obs_data_t *aj, obs_output_t *output) -> void * {
		auto *e = reinterpret_cast<std::shared_ptr<Envio> *>((intptr_t)obs_data_get_int(aj, "envio"));
		obs_data_erase(aj, "envio"); // ese puntero solo vale durante la creacion
		return e ? new SalidaOmt{output, *e} : nullptr;
	};
	info.destroy = [](void *d) {
		delete static_cast<SalidaOmt *>(d);
	};
	info.start = [](void *d) -> bool {
		return obs_output_begin_data_capture(static_cast<SalidaOmt *>(d)->output, 0);
	};
	info.stop = [](void *d, uint64_t) {
		obs_output_end_data_capture(static_cast<SalidaOmt *>(d)->output);
	};
	info.raw_video = [](void *d, struct video_data *f) {
		static_cast<SalidaOmt *>(d)->envio->video(f);
	};
	obs_register_output(&info);
}

/* ------------------------------ Emisor (uno por persona) ------------------------------ */

struct OmtPersona::Emisor {
	std::string nombreOmt, nombre;
	bool pantalla = false;
	std::shared_ptr<Envio> envio = std::make_shared<Envio>();
	obs_weak_source_t *debil = nullptr;
	obs_view_t *vista = nullptr;
	obs_output_t *salida = nullptr;
	uint32_t baseW = 0, baseH = 0;
	int vueltasSinReceptor = 0;
	bool videoFallo = false;

	static void alAudio(void *p, obs_source_t *, const struct audio_data *a, bool silenciado)
	{
		static_cast<Envio *>(p)->audio(a, silenciado);
	}

	bool iniciar(obs_source_t *src, const std::string &nomOmt, const std::string &nom, bool pant)
	{
		nombreOmt = nomOmt;
		nombre = nom;
		pantalla = pant;
		envio->omt = lib.crear(nombreOmt.c_str(), OMTQuality_Default);
		if (!envio->omt)
			return false;
		audio_t *a = obs_get_audio();
		envio->canales = std::min<uint32_t>(2, (uint32_t)audio_output_get_channels(a));
		envio->frecuencia = audio_output_get_sample_rate(a);
		debil = obs_source_get_weak_source(src);
		obs_source_add_audio_capture_callback(src, &Emisor::alAudio, envio.get());
		char dir[OMT_MAX_STRING_LENGTH] = {};
		lib.direccion(envio->omt, dir, (int)sizeof(dir));
		obs_log(LOG_INFO, "OMT: salida '%s' creada", dir);
		return true;
	}

	void encenderVideo(obs_source_t *src)
	{
		uint32_t w = obs_source_get_width(src), h = obs_source_get_height(src);
		struct obs_video_info ovi;
		if (!w || !h || !obs_get_video_info(&ovi))
			return; // todavia sin imagen: se reintenta en la proxima vuelta
		double esc = std::min(1.0, std::min(1920.0 / w, 1080.0 / h));
		uint32_t ow = (uint32_t)std::lround(w * esc) & ~1u, oh = (uint32_t)std::lround(h * esc) & ~1u;
		if (ow < 16 || oh < 16)
			return;
		baseW = w;
		baseH = h;

		ovi.base_width = w;
		ovi.base_height = h;
		ovi.output_width = ow;
		ovi.output_height = oh;
		ovi.output_format = VIDEO_FORMAT_NV12;
		ovi.colorspace = VIDEO_CS_709;
		ovi.range = VIDEO_RANGE_PARTIAL;
		ovi.scale_type = OBS_SCALE_BICUBIC;
		ovi.gpu_conversion = true;

		vista = obs_view_create();
		// Pasa por una fuente propia que muestra a la persona con o sin rotulo
		obs_source_t *conRotulo = Rotulos::crearVistaOmt(src);
		obs_view_set_source(vista, 0, conRotulo ? conRotulo : src);
		obs_source_release(conRotulo);
		video_t *v = obs_view_add2(vista, &ovi);
		if (!v) {
			obs_view_set_source(vista, 0, nullptr);
			obs_view_destroy(vista);
			vista = nullptr;
			fallo("OBS no pudo crear la vista");
			return;
		}
		double fps = ovi.fps_den ? (double)ovi.fps_num / ovi.fps_den : 30.0;
		{
			std::lock_guard<std::mutex> l(envio->mtxVideo);
			envio->ancho = ow;
			envio->alto = oh;
			envio->fpsN = ovi.fps_num ? ovi.fps_num : 30;
			envio->fpsD = ovi.fps_den ? ovi.fps_den : 1;
			envio->divisor = (uint32_t)std::max(1.0, std::round(fps / (pantalla ? 60.0 : 30.0)));
			envio->contador = 0;
		}

		obs_data_t *aj = obs_data_create();
		obs_data_set_int(aj, "envio", (long long)(intptr_t)&envio);
		salida = obs_output_create("dbridge_omt", ("GuestBridge OMT - " + nombre).c_str(), aj, nullptr);
		obs_data_release(aj);
		if (salida)
			obs_output_set_media(salida, v, obs_get_audio());
		if (!salida || !obs_output_start(salida)) {
			apagarVideo();
			fallo("OBS no pudo iniciar la salida de video");
			return;
		}
		obs_log(LOG_INFO, "OMT: '%s' enviando %ux%u a %.0f fps", nombreOmt.c_str(), ow, oh,
			fps / envio->divisor);
	}

	void fallo(const char *motivo)
	{
		videoFallo = true; // no insistir cada 300 ms; se reintenta cuando se reconecte un receptor
		obs_log(LOG_ERROR, "OMT: '%s': %s", nombreOmt.c_str(), motivo);
	}

	void apagarVideo()
	{
		if (salida) {
			obs_output_force_stop(salida);
			obs_output_release(salida);
			salida = nullptr;
		}
		if (vista) {
			obs_view_remove(vista);
			obs_view_set_source(vista, 0, nullptr);
			obs_view_destroy(vista);
			vista = nullptr;
		}
	}

	void actualizar()
	{
		bool conectado = lib.conexiones(envio->omt) > 0;
		envio->hayReceptores = conectado;
		if (!conectado) {
			videoFallo = false;
			// Esperar ~3 s antes de apagar: si el receptor se reconecta, no hay corte
			if (vista && ++vueltasSinReceptor >= 10) {
				apagarVideo();
				obs_log(LOG_INFO, "OMT: '%s' en pausa (nadie la recibe)", nombreOmt.c_str());
			}
			return;
		}
		vueltasSinReceptor = 0;
		obs_source_t *src = obs_weak_source_get_source(debil);
		if (!src)
			return;
		if (vista && (obs_source_get_width(src) != baseW || obs_source_get_height(src) != baseH))
			apagarVideo(); // cambio de tamano
		if (!vista && !videoFallo)
			encenderVideo(src);
		obs_source_release(src);
	}

	~Emisor()
	{
		apagarVideo();
		if (debil) {
			obs_source_t *src = obs_weak_source_get_source(debil);
			if (src) {
				obs_source_remove_audio_capture_callback(src, &Emisor::alAudio, envio.get());
				obs_source_release(src);
			}
			obs_weak_source_release(debil);
		}
		omt_send_t *o = nullptr;
		{
			std::lock_guard<std::mutex> a(envio->mtxVideo);
			std::lock_guard<std::mutex> b(envio->mtxAudio);
			std::swap(o, envio->omt);
		}
		if (o) {
			lib.destruir(o);
			obs_log(LOG_INFO, "OMT: salida '%s' quitada", nombreOmt.c_str());
		}
	}
};

/* ------------------------------ OmtPersona ------------------------------ */

OmtPersona::OmtPersona() = default;

OmtPersona::~OmtPersona()
{
	detenerTodo();
}

// Corta un texto UTF-8 a lo mas "maximo" bytes, sin partir una letra
static std::string recortar(std::string s, size_t maximo)
{
	if (s.size() <= maximo)
		return s;
	size_t n = maximo;
	while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80)
		n--;
	s.resize(n);
	while (!s.empty() && s.back() == ' ')
		s.pop_back();
	return s;
}

// OMT anuncia "EQUIPO (nombre)" con 63 bytes como maximo y corta el final. Se recorta aqui el nombre
// de la persona para que no se pierda "(pantalla)" o "(screen)", que es lo que distingue las dos fuentes de alguien.
static std::string nombreEnRed(const std::string &nombre, bool pantalla)
{
	const std::string pre = "Discord - ", suf = std::string(" ") + obs_module_text("NameScreenSuffix");
	std::string persona = nombre;
	bool conSufijo = pantalla && persona.size() > suf.size() &&
			 persona.compare(persona.size() - suf.size(), suf.size(), suf) == 0;
	if (conSufijo)
		persona.resize(persona.size() - suf.size());
	std::replace(persona.begin(), persona.end(), '.', ' '); // Windows no admite puntos al anunciar
	const size_t disponible = 63 - 15 - 3 - pre.size(); // 15: nombre del equipo; 3: " (" y ")"
	persona = recortar(persona, disponible - (conSufijo ? suf.size() : 0));
	return pre + persona + (conSufijo ? suf : std::string());
}

bool OmtPersona::sincronizar(const std::vector<Fuente> &fuentes)
{
	if (!cargarLibreria())
		return false;

	// 1) Quitar primero los que ya no estan o cambiaron de nombre (libera ese nombre en la red)
	std::map<std::string, const Fuente *> deseadas;
	for (auto &f : fuentes)
		if (!obs_source_removed(f.src))
			deseadas[obs_source_get_uuid(f.src)] = &f;
	for (auto it = emisores.begin(); it != emisores.end();) {
		auto d = deseadas.find(it->first);
		if (d == deseadas.end() || d->second->nombre != it->second->nombre)
			it = emisores.erase(it);
		else
			++it;
	}
	// 2) Crear los que faltan
	for (auto &d : deseadas) {
		if (emisores.count(d.first))
			continue;
		const Fuente &f = *d.second;
		auto e = std::make_unique<Emisor>();
		if (e->iniciar(f.src, nombreEnRed(f.nombre, f.pantalla), f.nombre, f.pantalla))
			emisores[d.first] = std::move(e);
		else if (avisados.insert(d.first).second)
			obs_log(LOG_ERROR, "OMT: no pude crear la salida de '%s' (ver omt.log)", f.nombre.c_str());
	}
	return true;
}

void OmtPersona::actualizarActividad()
{
	for (auto &e : emisores)
		e.second->actualizar();
}

void OmtPersona::detenerTodo()
{
	emisores.clear();
}

std::string OmtPersona::resumen() const
{
	std::string t;
	for (auto &e : emisores) {
		if (!t.empty())
			t += " \xC2\xB7 ";
		t += e.second->nombre + ": " + (e.second->vista ? "recibiendo" : "sin receptores");
	}
	return t;
}
