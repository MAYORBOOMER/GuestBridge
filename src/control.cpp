#include "control.hpp"
#include "rotulo.hpp"

#include <obs-module.h>
#include <plugin-support.h>
#include <util/platform.h>

#include <QString>
#include <QUrl>

#include <cassert>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

#include "terceros/obs-websocket-api.h"

static std::string claveSesion;
static std::string direccion;
static uint16_t puertoUsado = 0;

// Lo unico que las paginas del plugin pueden pedirle a OBS
static const char *PERMITIDOS[] = {
	"CreateScene",          "GetSceneItemList",  "CreateSceneItem",       "RemoveSceneItem",
	"SetSceneItemEnabled",  "CreateInput",       "SetSceneItemTransform", "GetSceneItemTransform",
	"SetInputName",         "GetInputList",      "GetInputSettings",      "SetInputSettings",
	"GetVideoSettings",     "SetInputMute",
};

static std::string comillas(const char *s)
{
	std::string r = "\"";
	for (; s && *s; s++) {
		unsigned char c = (unsigned char)*s;
		if (c == '"' || c == '\\') {
			r += '\\';
			r += (char)c;
		} else if (c < 0x20) {
			char b[8];
			snprintf(b, sizeof(b), "\\u%04x", c);
			r += b;
		} else {
			r += (char)c;
		}
	}
	return r + "\"";
}

static std::string responder(const char *id, const char *tipo, unsigned codigo, const char *comentario,
			     const char *datos)
{
	std::string r = "{\"op\":7,\"d\":{\"requestType\":" + comillas(tipo) + ",\"requestId\":" + comillas(id) +
			",\"requestStatus\":{\"result\":" + (codigo == 100 ? "true" : "false") +
			",\"code\":" + std::to_string(codigo);
	if (comentario && *comentario)
		r += ",\"comment\":" + comillas(comentario);
	r += "}";
	if (datos && *datos)
		r += std::string(",\"responseData\":") + datos;
	return r + "}}";
}

static std::string pedir(const char *id, const char *tipo, obs_data_t *datos)
{
	// Avisos para el propio plugin (rotulos y registro de OBS)
	if (strcmp(tipo, "CallVendorRequest") == 0) {
		obs_data_t *d = obs_data_get_obj(datos, "requestData");
		const char *cual = obs_data_get_string(datos, "requestType");
		if (d && strcmp(cual, "estado") == 0)
			Rotulos::recibirEstado(d);
		else if (d && strcmp(cual, "diag") == 0)
			obs_log(LOG_INFO, "[diag] %.500s", obs_data_get_string(d, "texto"));
		obs_data_release(d);
		return responder(id, tipo, 100, nullptr, nullptr);
	}
	bool permitido = false;
	for (const char *p : PERMITIDOS)
		permitido = permitido || strcmp(p, tipo) == 0;
	if (!permitido)
		return responder(id, tipo, 204, "pedido no permitido", nullptr);

	obs_websocket_request_response *r = obs_websocket_call_request(tipo, datos);
	if (!r)
		return responder(id, tipo, 205, "obs-websocket no esta disponible", nullptr);
	std::string s = responder(id, tipo, r->status_code, r->comment, r->response_data);
	obs_websocket_request_response_free(r);
	return s;
}

// Mismo formato de mensajes que obs-websocket v5
static MediaServer::Respuesta alRecibir(const std::string &m)
{
	// Mensajes entre las paginas (ofertas de video, quien habla...): se reparten tal cual
	if (m.compare(0, 8, "{\"op\":5,") == 0)
		return {m, true};
	obs_data_t *raiz = obs_data_create_from_json(m.c_str());
	if (!raiz)
		return {};
	MediaServer::Respuesta r;
	obs_data_t *d = obs_data_get_obj(raiz, "d");
	if (d && obs_data_get_int(raiz, "op") == 6) {
		obs_data_t *datos = obs_data_get_obj(d, "requestData");
		r.texto = pedir(obs_data_get_string(d, "requestId"), obs_data_get_string(d, "requestType"), datos);
		obs_data_release(datos);
	}
	obs_data_release(d);
	obs_data_release(raiz);
	return r;
}

// persona.html se usa desde la carpeta de configuracion: ahi siempre se puede escribir, y al lado va
// clave.js con el puerto y la clave de esta sesion. Una pagina de internet no puede leer ese archivo.
static void prepararPersona()
{
	char *carpeta = obs_module_config_path("");
	if (carpeta)
		os_mkdirs(carpeta);
	bfree(carpeta);
	char *origen = obs_module_file("persona.html");
	char *texto = origen ? os_quick_read_utf8_file(origen) : nullptr;
	char *destino = obs_module_config_path("persona.html");
	char *archivoClave = obs_module_config_path("clave.js");
	std::string js = "window.__DBRIDGE = { puerto: " + std::to_string(puertoUsado) + ", clave: '" + claveSesion +
			 "' };\n";
	if (texto && destino && archivoClave && os_quick_write_utf8_file(destino, texto, strlen(texto), false) &&
	    os_quick_write_utf8_file(archivoClave, js.c_str(), js.size(), false)) {
		char *abs = os_get_abs_path_ptr(destino);
		direccion = QUrl::fromLocalFile(QString::fromUtf8(abs ? abs : destino))
				    .toString(QUrl::FullyEncoded)
				    .toStdString();
		bfree(abs);
	} else {
		obs_log(LOG_ERROR, "no pude preparar persona.html en la carpeta de configuracion");
	}
	bfree(archivoClave);
	bfree(destino);
	bfree(texto);
	bfree(origen);
}

void Control::iniciar(MediaServer *servidor)
{
	std::random_device azar;
	for (int i = 0; i < 4; i++) {
		char b[12];
		snprintf(b, sizeof(b), "%08x", (unsigned)azar());
		claveSesion += b;
	}
	if (obs_websocket_get_api_version() < 2)
		obs_log(LOG_ERROR, "falta el modulo obs-websocket (viene con OBS): no se podran crear las fuentes");
	servidor->setControl(claveSesion, "{\"op\":2,\"d\":{\"negotiatedRpcVersion\":1}}", alRecibir);
	servidor->iniciar();
	puertoUsado = servidor->puerto();
	prepararPersona();
}

std::string Control::clave()
{
	return claveSesion;
}

uint16_t Control::puerto()
{
	return puertoUsado;
}

std::string Control::urlPersona()
{
	return direccion;
}

// El plugin se llamo "Discord Bridge" hasta la version 0.1.2
static const char *NOMBRE_ANTIGUO = "Discord Bridge", *NOMBRE_ACTUAL = "GuestBridge";

void Control::traerAjustesAntiguos()
{
	// Primero la carpeta: sin ella no se puede llegar a la de al lado con ".."
	char *carpeta = obs_module_config_path("");
	if (carpeta)
		os_mkdirs(carpeta);
	bfree(carpeta);
	char *nuevo = obs_module_config_path("ajustes.json");
	char *viejo = obs_module_config_path("../discord-bridge/ajustes.json");
	if (nuevo && viejo && !os_file_exists(nuevo) && os_file_exists(viejo)) {
		obs_data_t *d = obs_data_create_from_json_file(viejo);
		if (d) {
			// Para OBS el panel es otro y parte oculto: mostrarlo una vez
			obs_data_set_bool(d, "panel_mostrado", false);
			if (obs_data_save_json(d, nuevo))
				obs_log(LOG_INFO, "ajustes traidos de Discord Bridge");
			obs_data_release(d);
		}
	}
	bfree(viejo);
	bfree(nuevo);
}

void Control::renombrarAntiguo()
{
	std::vector<obs_source_t *> lista; // fuentes y escenas
	auto juntar = [](void *p, obs_source_t *s) {
		if (obs_source_t *r = obs_source_get_ref(s))
			static_cast<std::vector<obs_source_t *> *>(p)->push_back(r);
		return true;
	};
	obs_enum_sources(juntar, &lista);
	obs_enum_scenes(juntar, &lista);

	const size_t largo = strlen(NOMBRE_ANTIGUO);
	// Nombres que dependen del idioma de OBS: si se cambio el idioma, pasar los del otro al actual
	static const char *IDIOMAS[][3] = {
		{"NameScreensScene", "GuestBridge \xE2\x80\x93 Pantallas", "GuestBridge \xE2\x80\x93 Screens"},
		{"ActiveSource", "GuestBridge \xE2\x80\x93 Hablante activo", "GuestBridge \xE2\x80\x93 Active speaker"},
		{"NameLabelFilter", "GuestBridge R\xC3\xB3tulo", "GuestBridge Label"},
		{"NameLabelFilterNdi", "GuestBridge R\xC3\xB3tulo NDI", "GuestBridge Label NDI"},
		{"NameSceneFilter", "GuestBridge (marca)", "GuestBridge (marker)"},
	};
	auto nombreNuevo = [largo](obs_source_t *s) -> std::string {
		const char *actual = obs_source_get_name(s);
		if (!actual)
			return {};
		std::string n = actual;
		// Solo el nombre exacto o seguido de un espacio: "Discord Bridge", "Discord Bridge NDI"...
		if (n.compare(0, largo, NOMBRE_ANTIGUO) == 0 && (n.size() == largo || n[largo] == ' '))
			n = NOMBRE_ACTUAL + n.substr(largo);
		for (auto &x : IDIOMAS)
			if (n == x[1] || n == x[2])
				n = obs_module_text(x[0]);
		// Pantallas compartidas: "Discord - Nombre (pantalla)" o "(screen)"
		const char *tipo = obs_source_get_unversioned_id(s);
		if (tipo && strcmp(tipo, "browser_source") == 0) {
			obs_data_t *aj = obs_source_get_settings(s);
			bool pantalla = strstr(obs_data_get_string(aj, "url"), "-pantalla&") != nullptr;
			obs_data_release(aj);
			for (std::string suf : {" (pantalla)", " (screen)"})
				if (pantalla && n.size() > suf.size() &&
				    n.compare(n.size() - suf.size(), suf.size(), suf) == 0) {
					n = n.substr(0, n.size() - suf.size()) + " " + obs_module_text("NameScreenSuffix");
					break;
				}
		}
		return n == actual ? std::string() : n;
	};
	for (obs_source_t *s : lista) {
		std::vector<obs_source_t *> filtros;
		obs_source_enum_filters(
			s,
			[](obs_source_t *, obs_source_t *f, void *p) {
				if (obs_source_t *r = obs_source_get_ref(f))
					static_cast<std::vector<obs_source_t *> *>(p)->push_back(r);
			},
			&filtros);
		for (obs_source_t *f : filtros) {
			std::string n = nombreNuevo(f);
			obs_source_t *otro = n.empty() ? nullptr : obs_source_get_filter_by_name(s, n.c_str());
			if (!n.empty() && !otro)
				obs_source_set_name(f, n.c_str());
			obs_source_release(otro);
			obs_source_release(f);
		}
		std::string n = nombreNuevo(s);
		obs_source_t *otro = n.empty() ? nullptr : obs_get_source_by_name(n.c_str());
		if (!n.empty() && !otro) {
			obs_log(LOG_INFO, "renombrado: %s -> %s", obs_source_get_name(s), n.c_str());
			obs_source_set_name(s, n.c_str());
		}
		obs_source_release(otro);
		obs_source_release(s);
	}
}

void Control::corregirDirecciones()
{
	if (direccion.empty())
		return;
	std::vector<obs_source_t *> fuentes;
	obs_enum_sources(
		[](void *p, obs_source_t *s) {
			const char *id = obs_source_get_unversioned_id(s);
			if (id && strcmp(id, "browser_source") == 0)
				if (obs_source_t *r = obs_source_get_ref(s))
					static_cast<std::vector<obs_source_t *> *>(p)->push_back(r);
			return true;
		},
		&fuentes);
	for (obs_source_t *s : fuentes) {
		obs_data_t *aj = obs_source_get_settings(s);
		std::string url = obs_data_get_string(aj, "url");
		size_t p = url.find("persona.html?");
		bool nuestra = p != std::string::npos && (url.compare(p + 13, 5, "user=") == 0 ||
							   url.compare(p + 13, 7, "activo=") == 0);
		if (nuestra && url.compare(0, p + 12, direccion) != 0) {
			obs_data_t *n = obs_data_create();
			obs_data_set_string(n, "url", (direccion + url.substr(p + 12)).c_str());
			obs_source_update(s, n);
			obs_data_release(n);
			obs_log(LOG_INFO, "direccion actualizada: %s", obs_source_get_name(s));
		}
		obs_data_release(aj);
		obs_source_release(s);
	}
}
