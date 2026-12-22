/*
GuestBridge - plugin para OBS Studio
Copyright (C) 2026 MAYORBOOMER

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.
*/

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <plugin-support.h>

#include "bridge-dock.hpp"
#include "control.hpp"
#include "media-capture.hpp"
#include "media-server.hpp"
#include "omt-persona.hpp"
#include "rotulo.hpp"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE(PLUGIN_NAME, "en-US")

// Puerto local para la ventana de Discord y las fuentes (si esta ocupado se usa uno de los siguientes)
static const uint16_t DBRIDGE_MEDIA_PORT = 4466;

static MediaServer *servidor = nullptr;
static MediaCapture *captura = nullptr;

MODULE_EXPORT const char *obs_module_description(void)
{
	return "GuestBridge: cada participante de una llamada de Discord como fuente separada";
}

bool obs_module_load(void)
{
	obs_log(LOG_INFO, "cargado (version %s)", PLUGIN_VERSION);
	MediaCapture::registrarSalida();
	OmtPersona::registrarSalida();
	Rotulos::registrar();
	return true;
}

static void alEvento(enum obs_frontend_event e, void *)
{
	if (e == OBS_FRONTEND_EVENT_FINISHED_LOADING || e == OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED)
		Control::corregirDirecciones();
}

void obs_module_post_load(void)
{
	servidor = new MediaServer(DBRIDGE_MEDIA_PORT);
	Control::traerAjustesAntiguos();
	Control::iniciar(servidor);
	obs_frontend_add_event_callback(alEvento, nullptr);
	captura = new MediaCapture(servidor);

	// Se crea al final, cuando OBS ya cargo todos los modulos (incluido obs-browser)
	BridgeDock *dock = new BridgeDock(captura);
	if (!obs_frontend_add_dock_by_id("guestbridge-dock", obs_module_text("DockTitle"), dock)) {
		obs_log(LOG_WARNING, "no se pudo agregar el panel");
		delete dock->invitados();
		delete dock;
		return;
	}
	if (!obs_frontend_add_dock_by_id("guestbridge-invitados", obs_module_text("RoomDockTitle"),
					 dock->invitados()))
		obs_log(LOG_WARNING, "no se pudo agregar el panel de invitados");
}

void obs_module_unload(void)
{
	obs_frontend_remove_event_callback(alEvento, nullptr);
	if (captura) {
		captura->detenerTodo();
		delete captura;
		captura = nullptr;
	}
	if (servidor) {
		servidor->detener();
		delete servidor;
		servidor = nullptr;
	}
	OmtPersona::apagarLibreria();
	obs_log(LOG_INFO, "descargado");
}
