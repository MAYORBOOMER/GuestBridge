#pragma once

// Escritores de archivos de audio para la grabacion por persona (sin depender de FFmpeg):
//  - WAV 24 bits PCM o 32 bits flotante, con marca de tiempo BWF (chunk "bext")
//  - FLAC (sin perdida, 24 bits) — codificador propio
//  - MP3 (con shine, LGPL)
// Todos reciben muestras float intercaladas en [-1, 1].

#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

enum class FormatoAudio { WAV24 = 0, WAV32F = 1, FLAC = 2, MP3 = 3 };

class EscritorAudio {
public:
	virtual ~EscritorAudio() {}
	virtual bool abrir(const std::string &ruta, uint32_t frecuencia, uint32_t canales) = 0;
	virtual void escribir(const float *intercalado, uint32_t muestras) = 0;
	// tiempoRef: muestras desde el inicio de la grabacion (marca BWF en WAV; los demas la ignoran)
	virtual void cerrar(uint64_t tiempoRef) = 0;
	static const char *extension(FormatoAudio f);
};

// bitrateMp3 en kbps (solo para MP3)
std::unique_ptr<EscritorAudio> crearEscritor(FormatoAudio formato, int bitrateMp3);
