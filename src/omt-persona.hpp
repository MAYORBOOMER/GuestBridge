#pragma once

#include <obs.h>

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

// "OMT por persona": publica cada fuente "Discord – Nombre" en la red con Open Media Transport,
// con el nombre "Discord - Nombre". No depende de otro plugin: usa libomt.dll y libvmx.dll,
// que van en data/omt/ (se cargan solo la primera vez que hacen falta).
//  - Mientras nadie reciba a esa persona, no se procesa su video ni su audio.
//  - Video: NV12 al tamano de la fuente (camaras ~30 fps; pantallas, los fps de OBS hasta 60).
//  - Audio: el de la fuente (despues de sus filtros), con el mismo reloj que el video.
class OmtPersona {
public:
	OmtPersona();
	~OmtPersona();

	struct Fuente {
		obs_source_t *src;
		std::string nombre;
		bool pantalla;
	};

	static void registrarSalida(); // una vez, al cargar el plugin
	static bool archivosPresentes();
	static void apagarLibreria(); // al descargar el plugin, despues de detenerTodo()

	// Crea y quita emisores para que haya uno por fuente. false = no se pudo cargar OMT
	bool sincronizar(const std::vector<Fuente> &fuentes);
	void actualizarActividad(); // cada ~300 ms: enciende o apaga segun haya alguien recibiendo
	void detenerTodo();
	std::string resumen() const; // "Ana: recibiendo · Beto: sin receptores"

	struct Emisor;

private:
	std::map<std::string, std::unique_ptr<Emisor>> emisores; // uuid de la fuente -> emisor
	std::set<std::string> avisados; // fuentes cuyo emisor no se pudo crear (avisar una sola vez)
};
