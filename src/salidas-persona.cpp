#include "salidas-persona.hpp"
#include "sala.hpp"

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <plugin-support.h>
#include <util/config-file.h>

#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <set>

static const char *FILTRO_NDI = "GuestBridge NDI";
static const int PRIMERA_PISTA = 2, ULTIMA_PISTA = 6;

bool SalidasPersona::ndiDisponible()
{
	return obs_source_get_display_name("ndi_filter") != nullptr;
}

void SalidasPersona::setPistas(bool activo)
{
	if (pistasActivo && !activo)
		quitarPistas = true;
	pistasActivo = activo;
}

void SalidasPersona::setNdi(bool activo)
{
	if (ndiActivo && !activo)
		quitarNdi = true;
	ndiActivo = activo;
}

void SalidasPersona::setOmt(bool activo)
{
	omtActivo = activo;
	if (!activo) {
		salidasOmt.detenerTodo();
		omtError = false;
	}
}

void SalidasPersona::cargar(obs_data_t *d)
{
	aplicadas.clear();
	obs_data_t *ap = obs_data_get_obj(d, "pistas_aplicadas");
	if (ap) {
		for (obs_data_item_t *it = obs_data_first(ap); it; obs_data_item_next(&it))
			aplicadas[obs_data_item_get_name(it)] = obs_data_item_get_string(it);
		obs_data_release(ap);
	}
	if (obs_data_has_user_value(d, "pistas_invitados")) {
		pistasInvitados.clear();
		std::string lista = obs_data_get_string(d, "pistas_invitados");
		size_t i = 0;
		while (i < lista.size()) {
			size_t j = lista.find(',', i);
			int p = atoi(lista.substr(i, j == std::string::npos ? std::string::npos : j - i).c_str());
			if (p >= PRIMERA_PISTA && p <= ULTIMA_PISTA)
				pistasInvitados.push_back(p);
			if (j == std::string::npos)
				break;
			i = j + 1;
		}
	}
	pistaPantallas = (int)obs_data_get_int(d, "pista_pantallas");
	asignadas.clear();
	obs_data_t *m = obs_data_get_obj(d, "pistas_asignadas");
	if (!m)
		return;
	for (obs_data_item_t *it = obs_data_first(m); it; obs_data_item_next(&it)) {
		int p = (int)obs_data_item_get_int(it);
		if (p >= PRIMERA_PISTA && p <= ULTIMA_PISTA)
			asignadas[obs_data_item_get_name(it)] = p;
	}
	obs_data_release(m);
}

void SalidasPersona::guardar(obs_data_t *d) const
{
	obs_data_t *ap = obs_data_create();
	for (auto &a : aplicadas)
		obs_data_set_string(ap, a.first.c_str(), a.second.c_str());
	obs_data_set_obj(d, "pistas_aplicadas", ap);
	obs_data_release(ap);
	std::string lista;
	for (int p : pistasInvitados)
		lista += std::to_string(p) + ",";
	obs_data_set_string(d, "pistas_invitados", lista.c_str());
	obs_data_set_int(d, "pista_pantallas", pistaPantallas);

	obs_data_t *m = obs_data_create();
	for (auto &a : asignadas)
		obs_data_set_int(m, a.first.c_str(), a.second);
	obs_data_set_obj(d, "pistas_asignadas", m);
	obs_data_release(m);
}

// Fuentes "Discord – ..." creadas por el plugin (browser source con persona.html?user=...)
std::vector<SalidasPersona::Fuente> SalidasPersona::buscarFuentes()
{
	std::vector<Fuente> lista;
	obs_enum_sources(
		[](void *p, obs_source_t *s) {
			auto *l = static_cast<std::vector<Fuente> *>(p);
			const char *id = obs_source_get_unversioned_id(s);
			if (!id || strcmp(id, "browser_source") != 0)
				return true;
			obs_data_t *aj = obs_source_get_settings(s);
			std::string url = obs_data_get_string(aj, "url");
			obs_data_release(aj);
			size_t a = url.find("persona.html");
			size_t u = url.find("user=", a == std::string::npos ? 0 : a);
			if (a == std::string::npos || u == std::string::npos)
				return true;
			size_t fin = url.find('&', u);
			std::string clave = url.substr(u + 5, fin == std::string::npos ? std::string::npos : fin - u - 5);
			std::string nombre = obs_source_get_name(s);
			// "Discord – Ana" -> "Ana"
			const std::string pre = "Discord \xE2\x80\x93 ";
			if (nombre.compare(0, pre.size(), pre) == 0)
				nombre = nombre.substr(pre.size());
			l->push_back({obs_source_get_ref(s), clave, nombre});
			return true;
		},
		&lista);
	return lista;
}

static bool esClavePantalla(const std::string &clave)
{
	return clave.size() > 9 && clave.compare(clave.size() - 9, 9, "-pantalla") == 0;
}

int SalidasPersona::pistaPara(const std::string &clave, const std::vector<Fuente> &presentes, bool &cambio)
{
	// Pantallas compartidas: todas a su pista reservada (si hay)
	if (esClavePantalla(clave) && pistaPantallas >= PRIMERA_PISTA)
		return pistaPantallas;
	auto it = asignadas.find(clave);
	if (it != asignadas.end())
		return it->second;
	// Pistas ocupadas por los invitados que estan ahora
	std::set<int> ocupadas;
	for (auto &f : presentes) {
		auto a = asignadas.find(f.clave);
		if (a != asignadas.end())
			ocupadas.insert(a->second);
	}
	for (int p : pistasInvitados) {
		if (p == pistaPantallas || ocupadas.count(p))
			continue;
		// Quitarle esta pista a alguien que no esta ahora (recuerdo viejo)
		for (auto a = asignadas.begin(); a != asignadas.end();) {
			if (a->second == p)
				a = asignadas.erase(a);
			else
				++a;
		}
		asignadas[clave] = p;
		cambio = true;
		return p;
	}
	return 0; // no quedan pistas libres: solo en la mezcla general
}

// Cambio en Configuracion > Salidas de las pistas para invitados o para pantallas.
// A cada fuente que quede mal ubicada se le vuelve a dar pista en el proximo aplicar().
// Si el usuario le cambio las pistas a mano en OBS, no se toca.
void SalidasPersona::cambiarPistas(const std::vector<int> &invitados, int pantallas)
{
	if (invitados == pistasInvitados && pantallas == pistaPantallas)
		return;
	auto sirve = [&](int p) {
		return p != pantallas && std::find(invitados.begin(), invitados.end(), p) != invitados.end();
	};

	std::vector<Fuente> fuentes = buscarFuentes();
	for (auto &f : fuentes) {
		bool pantalla = esClavePantalla(f.clave);
		auto a = asignadas.find(f.clave);
		int antes = a != asignadas.end() ? a->second : 0;
		if (pantalla && pistaPantallas >= PRIMERA_PISTA)
			antes = pistaPantallas;
		bool sigueIgual = (pantalla && pantallas >= PRIMERA_PISTA) ? antes == pantallas : sirve(antes);
		uint32_t automatico = 1u | (antes ? (1u << (antes - 1)) : 0u);
		if (!sigueIgual && obs_source_get_audio_mixers(f.src) == automatico)
			aplicadas.erase(f.clave);
		obs_source_release(f.src);
	}

	// Olvidar las pistas que ya no corresponden (tambien las de quienes no estan ahora)
	for (auto a = asignadas.begin(); a != asignadas.end();) {
		bool aReservada = esClavePantalla(a->first) && pantallas >= PRIMERA_PISTA;
		if (aReservada || !sirve(a->second))
			a = asignadas.erase(a);
		else
			++a;
	}
	pistasInvitados = invitados;
	pistaPantallas = pantallas;
}

// Nombre de la pista en Ajustes > Salida > Audio (modo avanzado): sale en la grabacion
void SalidasPersona::nombrarPista(int pista, const std::string &nombre)
{
	if (nombresPuestos[pista] == nombre)
		return;
	config_t *cfg = obs_frontend_get_profile_config();
	if (!cfg)
		return;
	std::string clave = "Track" + std::to_string(pista) + "Name";
	config_set_string(cfg, "AdvOut", clave.c_str(), nombre.c_str());
	config_save_safe(cfg, "tmp", nullptr);
	nombresPuestos[pista] = nombre;
}

bool SalidasPersona::aplicar()
{
	bool cambio = false;
	std::vector<Fuente> fuentes = buscarFuentes();
	bool hayNdi = ndiDisponible();
	textoResumen.clear();

	// En la sala de espera: sin pista, sin NDI y sin OMT
	for (auto f = fuentes.begin(); f != fuentes.end();) {
		if (!Sala::enEspera(f->clave)) {
			++f;
			continue;
		}
		if (obs_source_t *filtro = obs_source_get_filter_by_name(f->src, FILTRO_NDI)) {
			obs_source_filter_remove(f->src, filtro);
			obs_source_release(filtro);
		}
		obs_source_release(f->src);
		f = fuentes.erase(f);
	}

	// ---- OMT ----
	if (omtActivo) {
		std::vector<OmtPersona::Fuente> lista;
		for (auto &f : fuentes)
			lista.push_back({f.src, f.nombre, esClavePantalla(f.clave)});
		omtError = !salidasOmt.sincronizar(lista);
	}

	for (auto &f : fuentes) {
		// ---- Pistas de audio ----
		if (pistasActivo) {
			int p = pistaPara(f.clave, fuentes, cambio);
			std::string uuid = obs_source_get_uuid(f.src);
			// Solo la primera vez para esta fuente: despues se respeta lo que cambie el usuario
			// en "Propiedades avanzadas de audio" de OBS (tambien al reiniciar OBS)
			if (aplicadas[f.clave] != uuid) {
				obs_source_set_audio_mixers(f.src, 1u | (p ? (1u << (p - 1)) : 0u));
				if (p)
					nombrarPista(p, esClavePantalla(f.clave) && pistaPantallas >= PRIMERA_PISTA
								? std::string("Pantallas compartidas")
								: f.nombre);
				aplicadas[f.clave] = uuid;
				cambio = true;
			}
			// Resumen con lo que tiene ahora la fuente (incluye cambios manuales)
			uint32_t mx = obs_source_get_audio_mixers(f.src);
			std::string pistasTxt;
			for (int t = PRIMERA_PISTA; t <= ULTIMA_PISTA; t++)
				if (mx & (1u << (t - 1)))
					pistasTxt += (pistasTxt.empty() ? "" : ",") + std::to_string(t);
			if (!textoResumen.empty())
				textoResumen += " \xC2\xB7 ";
			textoResumen += f.nombre + ": " + (pistasTxt.empty() ? std::string("solo pista 1") : "pista " + pistasTxt);
		} else if (quitarPistas) {
			obs_source_set_audio_mixers(f.src, 0x3F); // como OBS por defecto: todas las pistas
			aplicadas.erase(f.clave);
		}

		// ---- Filtro NDI (DistroAV) ----
		obs_source_t *filtro = obs_source_get_filter_by_name(f.src, FILTRO_NDI);
		std::string nombreNdi = "Discord - " + f.nombre;
		if (ndiActivo && hayNdi) {
			if (!filtro) {
				obs_data_t *aj = obs_data_create();
				obs_data_set_string(aj, "ndi_filter_ndiname", nombreNdi.c_str());
				obs_source_t *nuevo = obs_source_create("ndi_filter", FILTRO_NDI, aj, nullptr);
				obs_data_release(aj);
				if (nuevo) {
					obs_source_filter_add(f.src, nuevo);
					obs_source_release(nuevo);
					obs_log(LOG_INFO, "salida NDI '%s' creada", nombreNdi.c_str());
				}
			} else {
				obs_data_t *aj = obs_source_get_settings(filtro);
				if (nombreNdi != obs_data_get_string(aj, "ndi_filter_ndiname")) {
					obs_data_set_string(aj, "ndi_filter_ndiname", nombreNdi.c_str());
					obs_source_update(filtro, aj); // se renombro la persona
				}
				obs_data_release(aj);
			}
		} else if (filtro && (quitarNdi || !hayNdi)) {
			obs_source_filter_remove(f.src, filtro);
			obs_log(LOG_INFO, "salida NDI '%s' quitada", nombreNdi.c_str());
		}
		if (filtro)
			obs_source_release(filtro);
		obs_source_release(f.src);
	}
	quitarPistas = false;
	quitarNdi = false;
	if (pistasActivo && textoResumen.empty())
		textoResumen = "(todavia no hay participantes)";
	return cambio;
}
