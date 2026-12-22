#pragma once

#include <obs.h>

#include <map>
#include <string>
#include <vector>

#include "omt-persona.hpp"

// "Salidas por persona": a cada fuente "Discord – Nombre" le da
//  - una pista de audio propia (2..6) ademas de la pista 1 (mezcla general), recordada entre sesiones
//  - un filtro NDI (de DistroAV) para publicarla por NDI con su nombre
//  - una salida OMT propia (omt-persona), sin depender de otro plugin
class SalidasPersona {
public:
	void setPistas(bool activo);
	void setNdi(bool activo);
	void setOmt(bool activo);
	bool omt() const { return omtActivo; }
	bool omtConError() const { return omtError; } // estan los archivos, pero no se pudo cargar
	void actualizarOmt() { salidasOmt.actualizarActividad(); } // cada ~300 ms
	void detenerOmt() { salidasOmt.detenerTodo(); }            // al cerrar OBS o cambiar de coleccion
	std::string resumenOmt() const { return salidasOmt.resumen(); }
	// Pistas que se van usando para invitados (en orden) y pista para pantallas compartidas (0 = como invitados)
	// Al cambiarlas, vuelve a repartir a quienes les afecta (menos las pistas cambiadas a mano en OBS)
	void cambiarPistas(const std::vector<int> &invitados, int pantallas);
	const std::vector<int> &invitados() const { return pistasInvitados; }
	int pantallas() const { return pistaPantallas; }
	bool pistas() const { return pistasActivo; }
	bool ndi() const { return ndiActivo; }
	static bool ndiDisponible(); // DistroAV instalado en este OBS

	// Asignaciones recordadas: clave de usuario (ID o ID-pantalla) -> pista 2..6
	void cargar(obs_data_t *d);
	void guardar(obs_data_t *d) const;

	// Llamar cada ~2 s: aplica pistas y filtros a las fuentes que existan.
	// Devuelve true si cambio algo de las asignaciones (para guardarlas).
	bool aplicar();
	// Texto para mostrar: "Pista 2: Ana · Pista 3: Beto"
	std::string resumen() const { return textoResumen; }

private:
	struct Fuente {
		obs_source_t *src;
		std::string clave, nombre;
	};
	std::vector<Fuente> buscarFuentes();
	int pistaPara(const std::string &clave, const std::vector<Fuente> &presentes, bool &cambio);
	void nombrarPista(int pista, const std::string &nombre);

	OmtPersona salidasOmt;
	bool omtActivo = false, omtError = false;
	bool pistasActivo = false, ndiActivo = false;
	bool quitarPistas = false, quitarNdi = false; // al desactivar: deshacer una vez
	std::map<std::string, int> asignadas;
	std::map<std::string, std::string> aplicadas; // clave -> uuid de la fuente a la que ya se le puso la pista
	std::vector<int> pistasInvitados{2, 3, 4, 5, 6};
	int pistaPantallas = 0;
	std::map<int, std::string> nombresPuestos;
	std::string textoResumen;
};
