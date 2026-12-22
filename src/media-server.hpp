#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// Servidor WebSocket minimo (solo 127.0.0.1) para entregar imagen y audio de OBS
// a la ventana de Discord. Rutas: /video, /audio, /pantalla y /pantalla-audio. Mensajes binarios con cabecera de 16 bytes.
// Ruta /control: mensajes de texto en ambos sentidos (ver control.hpp).
// Todas piden ?clave=...: sin ella, cualquier pagina web abierta en este PC podria ver la camara.
class MediaServer {
public:
	enum Canal { VIDEO = 0, AUDIO = 1, PANTALLA = 2, PANTALLA_AUDIO = 3, CONTROL = 4 };

	struct Respuesta {
		std::string texto;    // vacio: no contestar
		bool aTodos = false; // repartir a los demas en vez de contestar a quien lo mando
	};
	using AlRecibir = std::function<Respuesta(const std::string &)>;

	explicit MediaServer(uint16_t puerto);
	~MediaServer();

	// Antes de iniciar(). "saludo" se manda a cada pagina que se conecta a /control
	void setControl(const std::string &clave, const std::string &saludo, AlRecibir alRecibir);
	bool iniciar(); // si el puerto esta ocupado prueba los siguientes
	void detener();
	uint16_t puerto() const { return puerto_; }

	// Envia un mensaje binario a todos los clientes de ese canal (seguro desde cualquier hilo)
	void enviar(Canal canal, std::shared_ptr<std::vector<uint8_t>> mensaje);
	int clientes(Canal canal);

private:
	struct Cliente;
	void bucleAceptar();
	void atender(std::shared_ptr<Cliente> c);
	void leerControl(std::shared_ptr<Cliente> c);
	static void encolar(const std::shared_ptr<Cliente> &c, const std::string &texto);

	uint16_t puerto_;
	std::string clave_, saludo_;
	AlRecibir alRecibir_;
	intptr_t escucha_ = -1;
	std::atomic<bool> activo_{false};
	std::thread hiloAceptar_;
	std::mutex mtx_;
	std::vector<std::shared_ptr<Cliente>> clientes_;
};
