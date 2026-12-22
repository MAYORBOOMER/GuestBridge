#pragma once

#include <obs.h>

#include <map>
#include <string>
#include <utility>
#include <vector>

// Rotulos con el nombre ("lower thirds"). Es un filtro propio que se agrega solo a cada fuente
// "Discord – Nombre" y a "Hablante activo", y dibuja encima un texto con estilo, o una fuente o
// escena de OBS elegida por el usuario. Ser un filtro permite elegir si sale tambien en NDI y OMT:
//  - En OBS: el filtro va encima de todos. La escena "GuestBridge" lleva otro filtro que solo avisa
//    "se esta dibujando esta escena", para poder mostrar el rotulo ahi y no en otras escenas, o al reves
//  - NDI: un segundo filtro, justo debajo del de DistroAV, que solo dibuja cuando NDI toma la imagen
//  - OMT: la vista de OMT pasa por "dbridge_sin_rotulo", que decide si el filtro dibuja
// Quien habla y como se llama lo avisa discord-capture.js por el canal de control (control.cpp).
namespace Rotulos {

struct Persona {
	bool usaFuente = false;     // true: mostrar "fuente" (fuente o escena de OBS); false: texto
	std::string titulo, linea2; // titulo vacio = el nombre de Discord
	std::string fuente;
	std::string visto; // ultimo nombre de Discord conocido (para la lista de Configuracion)
	bool vacia() const { return !usaFuente && titulo.empty() && linea2.empty() && fuente.empty(); }
};

struct Config {
	// En quien
	bool invitados = false, hablante = false, pantallas = false;
	// Donde: en la escena "GuestBridge", en las demas escenas donde se usen las fuentes, NDI y OMT
	bool enBridge = true, enOtras = true;
	bool animado = false; // false: siempre visible; true: aparece al empezar a hablar
	int segundos = 5;     // cuanto se queda (animado)
	uint32_t fondo = 0xD9202225, texto = 0xFFFFFFFF; // AARRGGBB
	int tamano = 55;                                 // milesimas del alto de la imagen
	std::string letra = "Segoe UI";
	int posicion = 6; // cuadro de 3x3: fila * 3 + columna (6 = abajo a la izquierda)
	bool enNdi = true, enOmt = true;
	std::map<std::string, Persona> personas; // ID de Discord -> su rotulo
	bool alguno() const { return invitados || hablante || pantallas; }
};

void registrar();        // obs_module_load: filtro y fuente auxiliar
void recibirEstado(obs_data_t *pedido); // aviso de discord-capture.js (ver control.cpp)
void setConfig(const Config &c);
Config config();
void cargar(obs_data_t *d, Config &c);
void guardar(obs_data_t *d, const Config &c);

// Personas en la llamada (ID, nombre de Discord)
std::vector<std::pair<std::string, std::string>> enLlamada();

// Quienes estan compartiendo pantalla en la llamada. false = no hay noticias recientes de Discord
struct Compartida {
	std::string id, nombre;
	bool viendo; // ya se abrio en la ventana de Discord
};
bool compartiendo(std::vector<Compartida> &lista);

// Pone o quita el filtro en cada fuente y lo ordena respecto del filtro NDI (cada ~2 s y al cambiar algo)
void sincronizar();

// Fuente privada que muestra "src" con o sin rotulo segun la casilla de OMT. Liberar con obs_source_release
obs_source_t *crearVistaOmt(obs_source_t *src);

} // namespace Rotulos
