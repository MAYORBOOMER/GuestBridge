#include "sala.hpp"

#include <obs.h>

#include <cstring>
#include <mutex>
#include <utility>
#include <vector>

namespace {
std::mutex mtx;
Sala::Estado actual;

// Marcas guardadas con la escena o la fuente: solo se devuelve lo que oculto o silencio el plugin
const char *MARCA_ITEM = "dbridge_espera";
const char *MARCA_FUENTE = "dbridge_espera_audio";
const char *MUDO_ANTES = "dbridge_espera_mudo_antes";

struct Paso {
	obs_source_t *fuente;
	bool espera;
};

bool revisarItem(obs_scene_t *, obs_sceneitem_t *it, void *p)
{
	auto *paso = static_cast<Paso *>(p);
	if (obs_sceneitem_is_group(it))
		obs_sceneitem_group_enum_items(it, revisarItem, p);
	if (obs_sceneitem_get_source(it) != paso->fuente)
		return true;
	obs_data_t *priv = obs_sceneitem_get_private_settings(it);
	if (paso->espera) {
		if (obs_sceneitem_visible(it)) {
			obs_data_set_bool(priv, MARCA_ITEM, true);
			obs_sceneitem_set_visible(it, false);
		}
	} else if (obs_data_get_bool(priv, MARCA_ITEM)) {
		obs_data_erase(priv, MARCA_ITEM);
		obs_sceneitem_set_visible(it, true);
	}
	obs_data_release(priv);
	return true;
}
} // namespace

Sala::Estado Sala::estado()
{
	std::lock_guard<std::mutex> l(mtx);
	return actual;
}

void Sala::setEstado(const Estado &e)
{
	std::lock_guard<std::mutex> l(mtx);
	actual = e;
}

bool Sala::enEspera(const std::string &clave)
{
	std::string id = clave.substr(0, clave.find('-'));
	if (id.empty() || id == "activo")
		return false;
	std::lock_guard<std::mutex> l(mtx);
	return actual.espera.count(id) || 
	       (actual.nuevosEsperan && !actual.aprobados.count(id) && !actual.porAhora.count(id));
}

bool Sala::grabarEspera()
{
	std::lock_guard<std::mutex> l(mtx);
	return actual.grabar;
}

void Sala::sincronizar()
{
	std::vector<std::pair<obs_source_t *, std::string>> fuentes;
	obs_enum_sources(
		[](void *p, obs_source_t *s) {
			const char *id = obs_source_get_unversioned_id(s);
			if (!id || strcmp(id, "browser_source") != 0)
				return true;
			obs_data_t *aj = obs_source_get_settings(s);
			std::string url = obs_data_get_string(aj, "url");
			obs_data_release(aj);
			const std::string pre = "persona.html?user=";
			size_t a = url.find(pre);
			if (a == std::string::npos)
				return true;
			a += pre.size();
			size_t fin = url.find('&', a);
			std::string clave = url.substr(a, fin == std::string::npos ? std::string::npos : fin - a);
			if (obs_source_t *r = obs_source_get_ref(s))
				static_cast<std::vector<std::pair<obs_source_t *, std::string>> *>(p)->emplace_back(
					r, clave);
			return true;
		},
		&fuentes);

	for (auto &x : fuentes) {
		Paso paso{x.first, enEspera(x.second)};
		obs_data_t *priv = obs_source_get_private_settings(x.first);
		bool marcada = obs_data_get_bool(priv, MARCA_FUENTE);
		if (paso.espera) {
			if (!marcada) {
				obs_data_set_bool(priv, MUDO_ANTES, obs_source_muted(x.first));
				obs_data_set_bool(priv, MARCA_FUENTE, true);
			}
			if (!obs_source_muted(x.first))
				obs_source_set_muted(x.first, true);
		} else if (marcada) {
			obs_source_set_muted(x.first, obs_data_get_bool(priv, MUDO_ANTES));
			obs_data_erase(priv, MARCA_FUENTE);
			obs_data_erase(priv, MUDO_ANTES);
		}
		obs_data_release(priv);
		obs_enum_scenes(
			[](void *p, obs_source_t *escena) {
				obs_scene_enum_items(obs_scene_from_source(escena), revisarItem, p);
				return true;
			},
			&paso);
		obs_source_release(x.first);
	}
}
