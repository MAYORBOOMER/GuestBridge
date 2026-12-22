#pragma once

#include <obs.h>

#include <atomic>
#include <mutex>
#include <string>

#include "media-server.hpp"

// Una "toma" de video: la imagen de una escena/fuente de OBS, escalada y en I420,
// enviada por un canal del MediaServer. Se usa para "mi camara" y para "mi pantalla".
class VideoTap {
public:
	VideoTap(MediaServer *server, MediaServer::Canal canal, const char *nombreLog, uint32_t maxAncho,
		 uint32_t maxAlto);
	~VideoTap();

	void setFuente(const std::string &nombre);
	const std::string &fuente() const { return nombre; }
	void revisar();             // rehace si la fuente aparecio, cambio de tamano o se borro
	void actualizarActividad(); // OBS solo trabaja mientras Discord este conectado a este canal
	void detener();

	static void registrarSalida();
	void alRecibirVideo(struct video_data *frame);

private:
	void iniciar();
	void encenderSalida();
	void apagarSalida();

	MediaServer *server;
	MediaServer::Canal canal;
	const char *nombreLog;
	uint32_t maxAncho, maxAlto;
	std::recursive_mutex mtx;

	std::string nombre;
	obs_weak_source_t *fuenteDebil = nullptr;
	obs_view_t *vista = nullptr;
	video_t *videoSalida = nullptr;
	obs_output_t *salida = nullptr;
	uint32_t divisor = 1, contador = 0;
	uint32_t baseW = 0, baseH = 0, salW = 0, salH = 0;
};

// Una "toma" de audio: el audio de una fuente de OBS (despues de sus filtros), enviado por un canal.
// Se usa para "mi microfono" y para "audio de mi pantalla".
class AudioTap {
public:
	AudioTap(MediaServer *server, MediaServer::Canal canal, const char *nombreLog);
	~AudioTap();

	void setFuente(const std::string &nombre);
	void revisar(); // reconecta si la fuente aparecio despues
	void setCallado(bool v) { callado = v; } // manda silencio a Discord; la fuente en OBS no cambia
	void detener();

private:
	void iniciar();
	static void alRecibirAudio(void *param, obs_source_t *source, const struct audio_data *audio, bool muted);

	MediaServer *server;
	MediaServer::Canal canal;
	const char *nombreLog;
	std::recursive_mutex mtx;
	std::string nombre;
	obs_weak_source_t *fuenteDebil = nullptr;
	uint32_t canales = 2, frecuencia = 48000;
	std::atomic<bool> callado{false};
};

// Mi camara + mi pantalla (video) y mi microfono + audio de mi pantalla hacia Discord.
class MediaCapture {
public:
	explicit MediaCapture(MediaServer *server);
	~MediaCapture();

	// Nombre de escena o fuente ("" = ninguna)
	void setCamara(const std::string &nombre) { camara.setFuente(nombre); }
	void setPantalla(const std::string &nombre) { pantalla.setFuente(nombre); }
	void setMicrofono(const std::string &nombre) { microfono.setFuente(nombre); }
	void setMicrofonoCallado(bool v) { microfono.setCallado(v); }
	void setAudioPantalla(const std::string &nombre) { audioPantalla.setFuente(nombre); }

	static void registrarSalida() { VideoTap::registrarSalida(); }

	void revisar();
	void actualizarActividad();
	void detenerTodo();

private:
	VideoTap camara;
	VideoTap pantalla;
	AudioTap microfono;
	AudioTap audioPantalla;
};
