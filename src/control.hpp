#pragma once

#include "media-server.hpp"

#include <string>

// Canal de control entre OBS y las paginas (discord-capture.js y persona.html), por el servidor propio.
// Los pedidos a OBS se resuelven dentro del mismo OBS, con la API interna de obs-websocket: funciona
// aunque el usuario tenga el servidor WebSocket de OBS apagado, en otro puerto o con contrasena.
namespace Control {
void iniciar(MediaServer *servidor); // obs_module_post_load: abre el servidor y prepara persona.html
std::string clave();                 // cambia en cada sesion de OBS
uint16_t puerto();
std::string urlPersona();     // copia de persona.html en la carpeta de configuracion del plugin
void traerAjustesAntiguos();  // de cuando se llamaba "Discord Bridge": ajustes.json
void renombrarAntiguo();      // y sus escenas, filtros y "Hablante activo"; tambien si cambio el idioma de OBS
void corregirDirecciones();   // fuentes guardadas que apuntan a otra copia de persona.html
} // namespace Control
