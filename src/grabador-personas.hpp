#pragma once

#include <obs.h>

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "audio-escritores.hpp"

// Graba cada fuente "Discord – Nombre" (y opcionalmente "mi microfono") en su propio archivo
// mientras OBS graba. Formatos: WAV 24 / WAV 32 flotante (con marca de tiempo BWF), FLAC, MP3.
// Siempre escribe "marcas.txt" con donde empieza cada archivo respecto del inicio de la grabacion.
//  - Al empezar la grabacion se abre un archivo por cada participante que ya esta.
//  - Quien entra despues: su archivo empieza cuando aparece (marca BWF en WAV + marcas.txt).
//  - Mientras la fuente exista, su archivo sigue hasta el final: los silencios (Discord no envia
//    nada mientras alguien calla) se rellenan de a poco cada ~2 s, nunca en grandes bloques.
//  - Si la fuente se borra y vuelve a aparecer, se abre "Nombre (2)".
class GrabadorPersonas {
public:
	GrabadorPersonas();
	~GrabadorPersonas();

	void setActivo(bool v) { activo = v; }
	void setMonoInvitados(bool v) { monoInvitados = v; }
	void setMiMicrofono(const std::string &nombreFuente) { miMicrofono = nombreFuente; }
	void setFormato(FormatoAudio f) { formato = f; }
	void setBitrateMp3(int kbps) { bitrateMp3 = kbps; }
	bool estaActivo() const { return activo; }
	bool mono() const { return monoInvitados; }
	FormatoAudio formatoActual() const { return formato; }
	int bitrate() const { return bitrateMp3; }
	bool grabando() const { return enCurso; }
	std::string carpeta() const { return carpetaActual; }

	void iniciar();  // al empezar la grabacion de OBS
	void detener();  // al terminar
	void revisar();  // cada ~2 s: agrega a quienes aparecieron durante la grabacion

	struct Persona;

private:
	void agregar(obs_source_t *src, const std::string &nombre, const std::string &clave, bool pantalla,
		     bool alInicio);
	void escribirMarcas();
	void rellenarSilencios(bool alFinal);
	static void alRecibirAudio(void *param, obs_source_t *source, const struct audio_data *audio, bool muted);

	bool activo = false, monoInvitados = true, enCurso = false;
	FormatoAudio formato = FormatoAudio::WAV24;
	int bitrateMp3 = 192;
	FormatoAudio formatoEnCurso = FormatoAudio::WAV24; // fijo durante cada grabacion
	int bitrateEnCurso = 192;
	std::string miMicrofono, carpetaActual, inicioTexto;
	uint64_t inicioNs = 0;
	uint32_t frecuencia = 48000;
	std::mutex mtx;
	std::map<std::string, std::unique_ptr<Persona>> personas; // uuid de la fuente -> persona

	// Lista de todos los archivos (para marcas.txt)
	struct Registro {
		std::string archivo;
		uint64_t inicio = 0, muestras = 0;
		uint32_t canales = 1;
		bool abierto = true;
	};
	std::mutex mtxMarcas;
	std::vector<Registro> registros;
	friend struct Persona;
};
