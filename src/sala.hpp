#pragma once

#include <map>
#include <set>
#include <string>

// "Sala de espera": quien esta en la llamada pero todavia no sale por OBS.
// Quien esta en espera no se ve ni se oye en nada: la captura no manda su video y su pagina queda en blanco,
// y aqui su fuente se oculta en todas las escenas y se silencia. Pistas, NDI, OMT, rotulos y grabacion
// preguntan por enEspera(). No cambia nada en Discord: alli todos se siguen oyendo.
namespace Sala {

struct Estado {
	bool nuevosEsperan = false; // true: solo salen al aire los aprobados
	bool grabar = false;        // grabar tambien el audio de quienes esperan (cada uno en su archivo)
	bool avisar = true;
	std::map<std::string, std::string> aprobados; // ID de Discord -> nombre. Se recuerdan entre sesiones
	// Al aire solo hasta que salgan de la llamada: estaban al activar la sala o al olvidar aprobados
	std::set<std::string> porAhora;
	std::set<std::string> espera;                 // puestos en espera a mano (solo esta sesion)
};

Estado estado();
void setEstado(const Estado &e);

// "clave": ID de Discord o ID-pantalla (la pantalla sigue a su duenio)
bool enEspera(const std::string &clave);
bool grabarEspera();

// Oculta y silencia las fuentes de quienes esperan; devuelve a su estado las de quienes salen al aire.
// Llamar cada ~2 s y al cambiar algo
void sincronizar();

} // namespace Sala
