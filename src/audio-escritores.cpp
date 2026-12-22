#include "audio-escritores.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>

extern "C" {
#include "shine/shine.h"
}

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// Rutas con acentos (UTF-8) en Windows
static FILE *abrirArchivo(const std::string &ruta)
{
	int n = MultiByteToWideChar(CP_UTF8, 0, ruta.c_str(), -1, nullptr, 0);
	std::wstring w(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, ruta.c_str(), -1, &w[0], n);
	return _wfopen(w.c_str(), L"wb");
}
#else
static FILE *abrirArchivo(const std::string &ruta)
{
	return fopen(ruta.c_str(), "wb");
}
#endif

static void u16(FILE *f, uint16_t v)
{
	uint8_t b[2] = {(uint8_t)v, (uint8_t)(v >> 8)};
	fwrite(b, 1, 2, f);
}
static void u32(FILE *f, uint32_t v)
{
	uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
	fwrite(b, 1, 4, f);
}

static inline int32_t aEntero(float x, int bits)
{
	const double max = (double)((1 << (bits - 1)) - 1);
	double v = std::round((double)x * max);
	if (v > max)
		v = max;
	if (v < -max - 1)
		v = -max - 1;
	return (int32_t)v;
}

const char *EscritorAudio::extension(FormatoAudio f)
{
	switch (f) {
	case FormatoAudio::FLAC:
		return ".flac";
	case FormatoAudio::MP3:
		return ".mp3";
	default:
		return ".wav";
	}
}

/* =============================== WAV + BWF =============================== */

class EscritorWav : public EscritorAudio {
public:
	explicit EscritorWav(bool flotante) : flotante(flotante) {}
	~EscritorWav() override
	{
		if (f)
			cerrar(0);
	}
	bool abrir(const std::string &ruta, uint32_t fr, uint32_t ch) override
	{
		frecuencia = fr;
		canales = ch;
		f = abrirArchivo(ruta);
		if (!f)
			return false;
		time_t t = time(nullptr);
		creado = *localtime(&t);
		cabecera(0);
		return true;
	}
	void escribir(const float *x, uint32_t n) override
	{
		if (!f)
			return;
		size_t total = (size_t)n * canales;
		if (flotante) {
			fwrite(x, 4, total, f);
		} else {
			buf.resize(total * 3);
			for (size_t i = 0; i < total; i++) {
				int32_t v = aEntero(x[i], 24);
				buf[3 * i] = (uint8_t)v;
				buf[3 * i + 1] = (uint8_t)(v >> 8);
				buf[3 * i + 2] = (uint8_t)(v >> 16);
			}
			fwrite(buf.data(), 1, buf.size(), f);
		}
		muestras += n;
	}
	void cerrar(uint64_t tiempoRef) override
	{
		if (!f)
			return;
		uint64_t datos = muestras * canales * (flotante ? 4 : 3);
		if (datos & 1)
			fputc(0, f); // los chunks RIFF van alineados a 2 bytes
		cabecera(tiempoRef);
		fclose(f);
		f = nullptr;
	}

private:
	// RIFF / WAVE / bext (BWF) / fmt / [fact] / data — se reescribe al cerrar con los tamanos y la marca
	void cabecera(uint64_t tiempoRef)
	{
		const uint32_t bytesMuestra = flotante ? 4 : 3;
		uint64_t datos64 = muestras * canales * bytesMuestra;
		uint32_t datos = datos64 > 0xFFFFFF00ull ? 0xFFFFFF00u : (uint32_t)datos64;
		uint32_t relleno = datos & 1;
		uint32_t tamBext = 602;
		uint32_t tamFmt = 16;
		uint32_t tamFact = flotante ? 12 : 0;
		fseek(f, 0, SEEK_SET);
		fwrite("RIFF", 1, 4, f);
		u32(f, 4 + (8 + tamBext) + (8 + tamFmt) + tamFact + (8 + datos + relleno));
		fwrite("WAVE", 1, 4, f);

		// --- bext: Broadcast WAV (EBU Tech 3285), version 1 ---
		fwrite("bext", 1, 4, f);
		u32(f, tamBext);
		char campo[256];
		memset(campo, 0, sizeof(campo));
		snprintf(campo, sizeof(campo), "GuestBridge (OBS)");
		fwrite(campo, 1, 256, f); // Description
		memset(campo, 0, sizeof(campo));
		snprintf(campo, 32, "GuestBridge");
		fwrite(campo, 1, 32, f); // Originator
		memset(campo, 0, sizeof(campo));
		fwrite(campo, 1, 32, f); // OriginatorReference
		char fecha[16], hora[16];
		strftime(fecha, sizeof(fecha), "%Y-%m-%d", &creado);
		strftime(hora, sizeof(hora), "%H:%M:%S", &creado);
		fwrite(fecha, 1, 10, f); // OriginationDate
		fwrite(hora, 1, 8, f);   // OriginationTime
		u32(f, (uint32_t)(tiempoRef & 0xFFFFFFFFu)); // TimeReferenceLow
		u32(f, (uint32_t)(tiempoRef >> 32));         // TimeReferenceHigh
		u16(f, 1);                                   // Version
		memset(campo, 0, sizeof(campo));
		fwrite(campo, 1, 64, f);  // UMID
		fwrite(campo, 1, 10, f);  // datos de sonoridad (no usados)
		fwrite(campo, 1, 180, f); // reservado

		// --- fmt ---
		fwrite("fmt ", 1, 4, f);
		u32(f, tamFmt);
		u16(f, flotante ? 3 : 1);
		u16(f, (uint16_t)canales);
		u32(f, frecuencia);
		u32(f, frecuencia * canales * bytesMuestra);
		u16(f, (uint16_t)(canales * bytesMuestra));
		u16(f, (uint16_t)(bytesMuestra * 8));
		if (flotante) {
			fwrite("fact", 1, 4, f);
			u32(f, 4);
			u32(f, (uint32_t)muestras);
		}
		fwrite("data", 1, 4, f);
		u32(f, datos);
		fseek(f, 0, SEEK_END);
	}

	bool flotante;
	FILE *f = nullptr;
	uint32_t frecuencia = 48000, canales = 1;
	uint64_t muestras = 0;
	struct tm creado = {};
	std::vector<uint8_t> buf;
};

/* =============================== FLAC (24 bits) =============================== */

class EscritorFlac : public EscritorAudio {
public:
	~EscritorFlac() override
	{
		if (f)
			cerrar(0);
	}
	bool abrir(const std::string &ruta, uint32_t fr, uint32_t ch) override
	{
		frecuencia = fr;
		canales = ch;
		f = abrirArchivo(ruta);
		if (!f)
			return false;
		fwrite("fLaC", 1, 4, f);
		streaminfo();
		return true;
	}
	void escribir(const float *x, uint32_t n) override
	{
		if (!f)
			return;
		for (uint32_t i = 0; i < n; i++) {
			for (uint32_t c = 0; c < canales; c++)
				bloque[c].push_back(aEntero(x[(size_t)i * canales + c], BPS));
			if (bloque[0].size() == BLOQUE)
				escribirFrame();
		}
	}
	void cerrar(uint64_t) override
	{
		if (!f)
			return;
		if (!bloque[0].empty())
			escribirFrame();
		streaminfo(); // ahora con el total de muestras y los tamanos de frame
		fclose(f);
		f = nullptr;
	}

private:
	static const uint32_t BLOQUE = 4096;
	static const int BPS = 24;

	/* --- escritor de bits (MSB primero) --- */
	struct Bits {
		std::vector<uint8_t> b;
		uint64_t acc = 0;
		int n = 0;
		void put(uint64_t v, int bits)
		{
			while (bits > 0) {
				int k = (std::min)(bits, 32);
				bits -= k;
				uint64_t parte = (v >> bits) & ((k == 64) ? ~0ull : ((1ull << k) - 1));
				acc = (acc << k) | parte;
				n += k;
				while (n >= 8) {
					n -= 8;
					b.push_back((uint8_t)(acc >> n));
				}
			}
		}
		void putSigned(int64_t v, int bits) { put((uint64_t)v & ((1ull << bits) - 1), bits); }
		void unario(uint32_t q) // q ceros y un uno
		{
			while (q >= 32) {
				put(0, 32);
				q -= 32;
			}
			put(1, (int)q + 1);
		}
		void alinear()
		{
			if (n)
				put(0, 8 - n);
		}
	};

	static uint8_t crc8(const uint8_t *d, size_t n)
	{
		uint8_t c = 0;
		for (size_t i = 0; i < n; i++) {
			c ^= d[i];
			for (int k = 0; k < 8; k++)
				c = (uint8_t)((c & 0x80) ? (c << 1) ^ 0x07 : (c << 1));
		}
		return c;
	}
	static uint16_t crc16(const uint8_t *d, size_t n)
	{
		uint16_t c = 0;
		for (size_t i = 0; i < n; i++) {
			c ^= (uint16_t)d[i] << 8;
			for (int k = 0; k < 8; k++)
				c = (uint16_t)((c & 0x8000) ? (c << 1) ^ 0x8005 : (c << 1));
		}
		return c;
	}

	void streaminfo()
	{
		Bits s;
		s.put(0x80, 8); // ultimo bloque de metadatos, tipo 0 = STREAMINFO
		s.put(34, 24);
		s.put(BLOQUE, 16);
		s.put(BLOQUE, 16);
		s.put(minFrame == UINT32_MAX ? 0 : minFrame, 24);
		s.put(maxFrame, 24);
		s.put(frecuencia, 20);
		s.put(canales - 1, 3);
		s.put(BPS - 1, 5);
		s.put(total, 36);
		for (int i = 0; i < 16; i++)
			s.put(0, 8); // MD5 desconocido (permitido)
		long pos = ftell(f);
		fseek(f, 4, SEEK_SET);
		fwrite(s.b.data(), 1, s.b.size(), f);
		if (pos > 4 + (long)s.b.size())
			fseek(f, 0, SEEK_END);
	}

	// Subframe de un canal: CONSTANT si todo igual; si no, FIXED con el mejor orden (0..4) + Rice
	void subframe(Bits &s, const std::vector<int32_t> &x)
	{
		size_t n = x.size();
		bool constante = true;
		for (size_t i = 1; i < n && constante; i++)
			constante = x[i] == x[0];
		if (constante) {
			s.put(0, 1);
			s.put(0, 6); // CONSTANT
			s.put(0, 1);
			s.putSigned(x[0], BPS);
			return;
		}
		// Residuos de cada orden fijo y su suma de |r| para elegir
		int mejor = 0;
		uint64_t mejorSuma = UINT64_MAX;
		for (int o = 0; o <= 4 && (size_t)o < n; o++) {
			uint64_t suma = 0;
			for (size_t i = o; i < n; i++)
				suma += (uint64_t)std::llabs(residuo(x, i, o));
			if (suma < mejorSuma) {
				mejorSuma = suma;
				mejor = o;
			}
		}
		s.put(0, 1);
		s.put(0x08 | mejor, 6); // FIXED, orden
		s.put(0, 1);
		for (int i = 0; i < mejor; i++)
			s.putSigned(x[i], BPS); // muestras de arranque
		// Residuos: RICE2 (parametro de 5 bits), una sola particion
		size_t m = n - mejor;
		uint64_t media = m ? mejorSuma / m : 0;
		int k = 0;
		while (k < 30 && (1ull << (k + 1)) <= media)
			k++;
		s.put(1, 2); // metodo RICE2
		s.put(0, 4); // orden de particion 0
		s.put(k, 5);
		for (size_t i = mejor; i < n; i++) {
			int64_t r = residuo(x, i, mejor);
			uint64_t u = r >= 0 ? (uint64_t)r << 1 : (((uint64_t)(-r)) << 1) - 1;
			s.unario((uint32_t)(u >> k));
			if (k)
				s.put(u & ((1ull << k) - 1), k);
		}
	}
	static int64_t residuo(const std::vector<int32_t> &x, size_t i, int o)
	{
		switch (o) {
		case 0:
			return x[i];
		case 1:
			return (int64_t)x[i] - x[i - 1];
		case 2:
			return (int64_t)x[i] - 2 * (int64_t)x[i - 1] + x[i - 2];
		case 3:
			return (int64_t)x[i] - 3 * (int64_t)x[i - 1] + 3 * (int64_t)x[i - 2] - x[i - 3];
		default:
			return (int64_t)x[i] - 4 * (int64_t)x[i - 1] + 6 * (int64_t)x[i - 2] - 4 * (int64_t)x[i - 3] +
			       x[i - 4];
		}
	}

	void escribirFrame()
	{
		uint32_t n = (uint32_t)bloque[0].size();
		Bits s;
		s.put(0x3FFE, 14); // sincronizacion
		s.put(0, 1);
		s.put(0, 1); // tamano de bloque fijo
		bool completo = n == BLOQUE;
		s.put(completo ? 0xC : 0x7, 4); // 4096, o "16 bits al final"
		s.put(0, 4);                    // frecuencia: la del STREAMINFO
		s.put(canales - 1, 4);          // canales independientes
		s.put(0x6, 3);                  // 24 bits
		s.put(0, 1);
		// numero de frame en "UTF-8"
		uint32_t num = numFrame++;
		if (num < 0x80) {
			s.put(num, 8);
		} else {
			int bytes = num < 0x800 ? 2 : num < 0x10000 ? 3 : num < 0x200000 ? 4 : num < 0x4000000 ? 5 : 6;
			s.put(((0xFF00 >> bytes) & 0xFF) | (num >> (6 * (bytes - 1))), 8);
			for (int i = bytes - 2; i >= 0; i--)
				s.put(0x80 | ((num >> (6 * i)) & 0x3F), 8);
		}
		if (!completo)
			s.put(n - 1, 16);
		s.put(crc8(s.b.data(), s.b.size()), 8);
		for (uint32_t c = 0; c < canales; c++)
			subframe(s, bloque[c]);
		s.alinear();
		s.put(crc16(s.b.data(), s.b.size()), 16);
		fwrite(s.b.data(), 1, s.b.size(), f);
		uint32_t tam = (uint32_t)s.b.size();
		minFrame = (std::min)(minFrame, tam);
		maxFrame = (std::max)(maxFrame, tam);
		total += n;
		for (auto &b : bloque)
			b.clear();
	}

	FILE *f = nullptr;
	uint32_t frecuencia = 48000, canales = 1, numFrame = 0;
	uint32_t minFrame = UINT32_MAX, maxFrame = 0;
	uint64_t total = 0;
	std::vector<int32_t> bloque[2];
};

/* =============================== MP3 (shine) =============================== */

class EscritorMp3 : public EscritorAudio {
public:
	explicit EscritorMp3(int kbps) : kbps(kbps) {}
	~EscritorMp3() override
	{
		if (f)
			cerrar(0);
	}
	bool abrir(const std::string &ruta, uint32_t fr, uint32_t ch) override
	{
		canales = ch;
		shine_config_t c;
		shine_set_config_mpeg_defaults(&c.mpeg);
		c.wave.channels = (int)ch;
		c.wave.samplerate = (int)fr;
		c.mpeg.mode = ch == 1 ? SHINE_MONO : SHINE_JOINT_STEREO;
		c.mpeg.bitrate = kbps;
		if (shine_check_config(c.wave.samplerate, c.mpeg.bitrate) < 0)
			return false;
		enc = shine_initialise(&c);
		if (!enc)
			return false;
		porPasada = (uint32_t)shine_samples_per_pass(enc);
		f = abrirArchivo(ruta);
		return f != nullptr;
	}
	void escribir(const float *x, uint32_t n) override
	{
		if (!f)
			return;
		for (uint32_t i = 0; i < n; i++) {
			for (uint32_t c = 0; c < canales; c++)
				pcm.push_back((int16_t)aEntero(x[(size_t)i * canales + c], 16));
			if (pcm.size() == (size_t)porPasada * canales)
				codificar();
		}
	}
	void cerrar(uint64_t) override
	{
		if (!f)
			return;
		if (!pcm.empty()) {
			pcm.resize((size_t)porPasada * canales, 0);
			codificar();
		}
		int w = 0;
		unsigned char *d = shine_flush(enc, &w);
		if (w > 0)
			fwrite(d, 1, (size_t)w, f);
		shine_close(enc);
		enc = nullptr;
		fclose(f);
		f = nullptr;
	}

private:
	void codificar()
	{
		int w = 0;
		unsigned char *d = shine_encode_buffer_interleaved(enc, pcm.data(), &w);
		if (w > 0)
			fwrite(d, 1, (size_t)w, f);
		pcm.clear();
	}
	int kbps;
	FILE *f = nullptr;
	shine_t enc = nullptr;
	uint32_t canales = 1, porPasada = 1152;
	std::vector<int16_t> pcm;
};

std::unique_ptr<EscritorAudio> crearEscritor(FormatoAudio formato, int bitrateMp3)
{
	switch (formato) {
	case FormatoAudio::WAV32F:
		return std::make_unique<EscritorWav>(true);
	case FormatoAudio::FLAC:
		return std::make_unique<EscritorFlac>();
	case FormatoAudio::MP3:
		return std::make_unique<EscritorMp3>(bitrateMp3);
	default:
		return std::make_unique<EscritorWav>(false);
	}
}
