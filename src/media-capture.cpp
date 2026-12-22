#include "media-capture.hpp"
#include "media-server.hpp"

#include <obs-module.h>
#include <plugin-support.h>
#include <media-io/audio-io.h>
#include <media-io/video-io.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

static const double FPS_OBJETIVO = 30.0;

/* Cabecera de 16 bytes de cada mensaje (little endian):
   video: [u8 1][u8 formato 0=I420][u16 ancho][u16 alto][u16 0][u64 tiempo_us] + planos Y U V seguidos
   audio: [u8 2][u8 canales][u16 muestras][u32 frecuencia][u64 tiempo_us] + float32 planar */
static void escribir16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}
static void escribir32(uint8_t *p, uint32_t v)
{
	for (int i = 0; i < 4; i++)
		p[i] = (uint8_t)(v >> (i * 8));
}
static void escribir64(uint8_t *p, uint64_t v)
{
	for (int i = 0; i < 8; i++)
		p[i] = (uint8_t)(v >> (i * 8));
}

/* OBS solo copia la imagen a memoria si una "salida" la pide (como grabar, transmitir o NDI).
   Por eso registramos una salida propia, sin encoder, que recibe los cuadros ya convertidos.
   Cada salida sabe a que VideoTap pertenece (se pasa en sus ajustes). */
struct SalidaTap {
	obs_output_t *output;
	VideoTap *tap;
};

void VideoTap::registrarSalida()
{
	static bool hecho = false;
	if (hecho)
		return;
	hecho = true;
	struct obs_output_info info = {};
	info.id = "dbridge_mi_camara";
	info.flags = OBS_OUTPUT_VIDEO;
	info.get_name = [](void *) -> const char * { return "GuestBridge"; };
	info.create = [](obs_data_t *settings, obs_output_t *output) -> void * {
		auto *tap = reinterpret_cast<VideoTap *>((intptr_t)obs_data_get_int(settings, "tap"));
		return new SalidaTap{output, tap};
	};
	info.destroy = [](void *data) { delete static_cast<SalidaTap *>(data); };
	info.start = [](void *data) -> bool {
		auto *s = static_cast<SalidaTap *>(data);
		return obs_output_begin_data_capture(s->output, 0);
	};
	info.stop = [](void *data, uint64_t) {
		auto *s = static_cast<SalidaTap *>(data);
		obs_output_end_data_capture(s->output);
	};
	info.raw_video = [](void *data, struct video_data *frame) {
		auto *s = static_cast<SalidaTap *>(data);
		if (s->tap)
			s->tap->alRecibirVideo(frame);
	};
	obs_register_output(&info);
}

/* ------------------------------ VideoTap ------------------------------ */

VideoTap::VideoTap(MediaServer *s, MediaServer::Canal c, const char *n, uint32_t mw, uint32_t mh)
	: server(s),
	  canal(c),
	  nombreLog(n),
	  maxAncho(mw),
	  maxAlto(mh)
{
}

VideoTap::~VideoTap()
{
	detener();
}

void VideoTap::setFuente(const std::string &n)
{
	std::lock_guard<std::recursive_mutex> l(mtx);
	if (n == nombre && vista)
		return;
	detener();
	nombre = n;
	iniciar();
}

void VideoTap::iniciar()
{
	if (nombre.empty())
		return;
	obs_source_t *src = obs_get_source_by_name(nombre.c_str());
	if (!src) {
		obs_log(LOG_INFO, "%s: '%s' todavia no existe", nombreLog, nombre.c_str());
		return;
	}

	uint32_t w = obs_source_get_width(src), h = obs_source_get_height(src);
	struct obs_video_info ovi;
	if (!obs_get_video_info(&ovi) || w == 0 || h == 0) {
		obs_log(LOG_INFO, "%s: '%s' aun no tiene imagen (tamano 0)", nombreLog, nombre.c_str());
		obs_source_release(src);
		return;
	}

	// Tamano de salida: cabe en el maximo manteniendo la proporcion; par (I420)
	double esc = std::min(1.0, std::min((double)maxAncho / w, (double)maxAlto / h));
	uint32_t ow = (uint32_t)std::lround(w * esc) & ~1u, oh = (uint32_t)std::lround(h * esc) & ~1u;
	if (ow < 2 || oh < 2) {
		obs_source_release(src);
		return;
	}

	ovi.base_width = w;
	ovi.base_height = h;
	ovi.output_width = ow;
	ovi.output_height = oh;
	ovi.output_format = VIDEO_FORMAT_I420;
	ovi.colorspace = VIDEO_CS_709;
	ovi.range = VIDEO_RANGE_PARTIAL;
	ovi.scale_type = OBS_SCALE_BICUBIC;
	ovi.gpu_conversion = true;

	vista = obs_view_create();
	obs_view_set_source(vista, 0, src);
	videoSalida = obs_view_add2(vista, &ovi);
	if (!videoSalida) {
		obs_log(LOG_ERROR, "%s: OBS no pudo crear la vista para '%s'", nombreLog, nombre.c_str());
		obs_view_set_source(vista, 0, nullptr);
		obs_view_destroy(vista);
		vista = nullptr;
		obs_source_release(src);
		return;
	}

	double fps = ovi.fps_den ? (double)ovi.fps_num / ovi.fps_den : 30.0;
	divisor = (uint32_t)std::max(1.0, std::round(fps / FPS_OBJETIVO));
	contador = 0;
	// La salida (que es la que hace trabajar a OBS) se enciende solo mientras Discord
	// este usando este canal: ver actualizarActividad()

	fuenteDebil = obs_source_get_weak_source(src);
	baseW = w;
	baseH = h;
	salW = ow;
	salH = oh;
	obs_log(LOG_INFO, "%s: '%s' %ux%u -> %ux%u @ %.0f fps", nombreLog, nombre.c_str(), w, h, ow, oh, fps / divisor);
	obs_source_release(src);
}

void VideoTap::detener()
{
	std::lock_guard<std::recursive_mutex> l(mtx);
	apagarSalida();
	videoSalida = nullptr;
	if (vista) {
		obs_view_remove(vista);
		obs_view_set_source(vista, 0, nullptr);
		obs_view_destroy(vista);
		vista = nullptr;
	}
	if (fuenteDebil) {
		obs_weak_source_release(fuenteDebil);
		fuenteDebil = nullptr;
	}
	baseW = baseH = salW = salH = 0;
}

void VideoTap::encenderSalida()
{
	if (salida || !videoSalida)
		return;
	obs_data_t *ajustes = obs_data_create();
	obs_data_set_int(ajustes, "tap", (long long)(intptr_t)this);
	std::string nombreSalida = std::string("GuestBridge - ") + nombreLog;
	salida = obs_output_create("dbridge_mi_camara", nombreSalida.c_str(), ajustes, nullptr);
	obs_data_release(ajustes);
	if (!salida) {
		obs_log(LOG_ERROR, "%s: no pude crear la salida de video", nombreLog);
		return;
	}
	obs_output_set_media(salida, videoSalida, obs_get_audio());
	contador = 0;
	if (!obs_output_start(salida)) {
		obs_log(LOG_ERROR, "%s: no pude iniciar la salida de video", nombreLog);
		obs_output_release(salida);
		salida = nullptr;
		return;
	}
	obs_log(LOG_INFO, "%s: encendida (Discord la esta usando)", nombreLog);
}

void VideoTap::apagarSalida()
{
	if (!salida)
		return;
	obs_output_force_stop(salida);
	obs_output_release(salida);
	salida = nullptr;
	obs_log(LOG_INFO, "%s: en pausa (Discord no la esta usando)", nombreLog);
}

void VideoTap::actualizarActividad()
{
	std::lock_guard<std::recursive_mutex> l(mtx);
	bool enUso = vista && server->clientes(canal) > 0;
	if (enUso && !salida)
		encenderSalida();
	else if (!enUso && salida)
		apagarSalida();
}

void VideoTap::revisar()
{
	std::lock_guard<std::recursive_mutex> l(mtx);
	if (nombre.empty())
		return;
	obs_source_t *src = obs_get_source_by_name(nombre.c_str());
	if (src) {
		uint32_t w = obs_source_get_width(src), h = obs_source_get_height(src);
		obs_source_release(src);
		if (!vista || w != baseW || h != baseH) {
			std::string n = nombre;
			detener();
			nombre = n;
			iniciar();
		}
	} else if (vista) {
		std::string n = nombre;
		detener(); // la fuente se borro o se renombro
		nombre = n;
	}
}

void VideoTap::alRecibirVideo(struct video_data *frame)
{
	if (divisor > 1 && (contador++ % divisor) != 0)
		return; // bajar a ~30 fps
	if (server->clientes(canal) == 0)
		return; // nadie mirando: no gastar
	uint32_t w = salW, h = salH;
	if (!w || !h)
		return;
	uint32_t cw = w / 2, ch = h / 2;
	size_t tam = 16 + (size_t)w * h + 2 * (size_t)cw * ch;
	auto m = std::make_shared<std::vector<uint8_t>>(tam);
	uint8_t *p = m->data();
	p[0] = 1;
	p[1] = 0;
	escribir16(p + 2, (uint16_t)w);
	escribir16(p + 4, (uint16_t)h);
	escribir16(p + 6, 0);
	escribir64(p + 8, frame->timestamp / 1000);
	uint8_t *d = p + 16;
	// Copiar planos sin el relleno de cada linea
	for (uint32_t y = 0; y < h; y++, d += w)
		memcpy(d, frame->data[0] + (size_t)y * frame->linesize[0], w);
	for (int pl = 1; pl <= 2; pl++)
		for (uint32_t y = 0; y < ch; y++, d += cw)
			memcpy(d, frame->data[pl] + (size_t)y * frame->linesize[pl], cw);
	server->enviar(canal, m);
}

/* ------------------------------ AudioTap ------------------------------ */

AudioTap::AudioTap(MediaServer *s, MediaServer::Canal c, const char *n) : server(s), canal(c), nombreLog(n) {}

AudioTap::~AudioTap()
{
	detener();
}

void AudioTap::setFuente(const std::string &n)
{
	std::lock_guard<std::recursive_mutex> l(mtx);
	if (n == nombre && fuenteDebil)
		return;
	detener();
	nombre = n;
	iniciar();
}

void AudioTap::iniciar()
{
	if (nombre.empty())
		return;
	obs_source_t *src = obs_get_source_by_name(nombre.c_str());
	if (!src) {
		obs_log(LOG_INFO, "%s: '%s' todavia no existe", nombreLog, nombre.c_str());
		return;
	}
	audio_t *a = obs_get_audio();
	canales = std::min<uint32_t>(2, (uint32_t)audio_output_get_channels(a));
	frecuencia = audio_output_get_sample_rate(a);
	obs_source_add_audio_capture_callback(src, &AudioTap::alRecibirAudio, this);
	fuenteDebil = obs_source_get_weak_source(src);
	obs_log(LOG_INFO, "%s: '%s' (%u canales, %u Hz)", nombreLog, nombre.c_str(), canales, frecuencia);
	obs_source_release(src);
}

void AudioTap::detener()
{
	std::lock_guard<std::recursive_mutex> l(mtx);
	if (!fuenteDebil)
		return;
	obs_source_t *src = obs_weak_source_get_source(fuenteDebil);
	if (src) {
		obs_source_remove_audio_capture_callback(src, &AudioTap::alRecibirAudio, this);
		obs_source_release(src);
	}
	obs_weak_source_release(fuenteDebil);
	fuenteDebil = nullptr;
}

void AudioTap::revisar()
{
	std::lock_guard<std::recursive_mutex> l(mtx);
	if (nombre.empty())
		return;
	obs_source_t *src = fuenteDebil ? obs_weak_source_get_source(fuenteDebil) : nullptr;
	if (src) {
		obs_source_release(src);
		return;
	}
	std::string n = nombre;
	detener();
	nombre = n;
	iniciar();
}

void AudioTap::alRecibirAudio(void *param, obs_source_t *, const struct audio_data *audio, bool muted)
{
	auto *self = static_cast<AudioTap *>(param);
	if (self->server->clientes(self->canal) == 0 || !audio->frames)
		return;
	uint32_t ch = self->canales, n = audio->frames;
	size_t tam = 16 + (size_t)n * ch * sizeof(float);
	auto m = std::make_shared<std::vector<uint8_t>>(tam);
	uint8_t *p = m->data();
	p[0] = 2;
	p[1] = (uint8_t)ch;
	escribir16(p + 2, (uint16_t)n);
	escribir32(p + 4, self->frecuencia);
	escribir64(p + 8, audio->timestamp / 1000);
	muted = muted || self->callado;
	float *d = reinterpret_cast<float *>(p + 16);
	for (uint32_t c = 0; c < ch; c++) {
		const float *orig = reinterpret_cast<const float *>(audio->data[c] ? audio->data[c] : audio->data[0]);
		if (muted || !orig)
			memset(d + (size_t)c * n, 0, n * sizeof(float));
		else
			memcpy(d + (size_t)c * n, orig, n * sizeof(float));
	}
	self->server->enviar(self->canal, m);
}

/* ------------------------------ MediaCapture ------------------------------ */

// Camara: hasta 1280x720 (lo que usa Discord sin Nitro). Pantalla: hasta 1920x1080.
MediaCapture::MediaCapture(MediaServer *s)
	: camara(s, MediaServer::VIDEO, "mi camara", 1280, 720),
	  pantalla(s, MediaServer::PANTALLA, "mi pantalla", 1920, 1080),
	  microfono(s, MediaServer::AUDIO, "mi microfono"),
	  audioPantalla(s, MediaServer::PANTALLA_AUDIO, "audio de mi pantalla")
{
}

MediaCapture::~MediaCapture()
{
	detenerTodo();
}

void MediaCapture::detenerTodo()
{
	camara.detener();
	pantalla.detener();
	microfono.detener();
	audioPantalla.detener();
}

void MediaCapture::actualizarActividad()
{
	camara.actualizarActividad();
	pantalla.actualizarActividad();
}

void MediaCapture::revisar()
{
	camara.revisar();
	pantalla.revisar();
	microfono.revisar();
	audioPantalla.revisar();
}
