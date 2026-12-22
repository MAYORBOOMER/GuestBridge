#include "media-server.hpp"

#include <obs-module.h>
#include <plugin-support.h>

#include <condition_variable>
#include <cstring>
#include <deque>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET sock_t;
#define CERRAR_SOCKET closesocket
#define SOCKET_MALO INVALID_SOCKET
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int sock_t;
#define CERRAR_SOCKET close
#define SOCKET_MALO (-1)
#endif

/* ---------------- SHA-1 + base64 (para el saludo WebSocket) ---------------- */

static uint32_t rotl(uint32_t x, int n)
{
	return (x << n) | (x >> (32 - n));
}

static void sha1(const std::string &msg, uint8_t out[20])
{
	uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
	std::vector<uint8_t> d(msg.begin(), msg.end());
	uint64_t bits = (uint64_t)d.size() * 8;
	d.push_back(0x80);
	while (d.size() % 64 != 56)
		d.push_back(0);
	for (int i = 7; i >= 0; i--)
		d.push_back((uint8_t)(bits >> (i * 8)));
	for (size_t off = 0; off < d.size(); off += 64) {
		uint32_t w[80];
		for (int i = 0; i < 16; i++)
			w[i] = (uint32_t)d[off + i * 4] << 24 | (uint32_t)d[off + i * 4 + 1] << 16 |
			       (uint32_t)d[off + i * 4 + 2] << 8 | d[off + i * 4 + 3];
		for (int i = 16; i < 80; i++)
			w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
		uint32_t a = h[0], b = h[1], c = h[2], e4 = h[3], e = h[4];
		for (int i = 0; i < 80; i++) {
			uint32_t f, k;
			if (i < 20) {
				f = (b & c) | (~b & e4);
				k = 0x5A827999;
			} else if (i < 40) {
				f = b ^ c ^ e4;
				k = 0x6ED9EBA1;
			} else if (i < 60) {
				f = (b & c) | (b & e4) | (c & e4);
				k = 0x8F1BBCDC;
			} else {
				f = b ^ c ^ e4;
				k = 0xCA62C1D6;
			}
			uint32_t t = rotl(a, 5) + f + e + k + w[i];
			e = e4;
			e4 = c;
			c = rotl(b, 30);
			b = a;
			a = t;
		}
		h[0] += a;
		h[1] += b;
		h[2] += c;
		h[3] += e4;
		h[4] += e;
	}
	for (int i = 0; i < 5; i++)
		for (int j = 0; j < 4; j++)
			out[i * 4 + j] = (uint8_t)(h[i] >> (24 - j * 8));
}

static std::string base64(const uint8_t *p, size_t n)
{
	static const char *T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string s;
	for (size_t i = 0; i < n; i += 3) {
		uint32_t v = (uint32_t)p[i] << 16 | (i + 1 < n ? (uint32_t)p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
		s += T[(v >> 18) & 63];
		s += T[(v >> 12) & 63];
		s += i + 1 < n ? T[(v >> 6) & 63] : '=';
		s += i + 2 < n ? T[v & 63] : '=';
	}
	return s;
}

/* ---------------- Cliente ---------------- */

struct MediaServer::Cliente {
	sock_t sock = SOCKET_MALO;
	MediaServer::Canal canal = VIDEO;
	std::mutex mtx;
	std::condition_variable cv;
	std::deque<std::shared_ptr<std::vector<uint8_t>>> cola;
	std::atomic<bool> vivo{true};
	std::atomic<bool> listo{false}; // saludo hecho y con hilo de envio
	std::atomic<bool> cerrado{false};
	void cerrar()
	{
		if (!cerrado.exchange(true)) {
			shutdown(sock, 2); // despierta al hilo que este esperando en recv()
			CERRAR_SOCKET(sock);
		}
	}
	std::thread hiloEnvio, hiloLectura;
};

static bool enviarTodo(sock_t s, const uint8_t *p, size_t n)
{
	while (n > 0) {
		int r = send(s, (const char *)p, (int)(n > 1 << 20 ? 1 << 20 : n), 0);
		if (r <= 0)
			return false;
		p += r;
		n -= (size_t)r;
	}
	return true;
}

static bool enviarFrame(sock_t s, const std::vector<uint8_t> &m, bool texto)
{
	uint8_t cab[10];
	size_t nc = 0;
	cab[nc++] = (uint8_t)(texto ? 0x81 : 0x82); // FIN + texto o binario
	size_t n = m.size();
	if (n < 126) {
		cab[nc++] = (uint8_t)n;
	} else if (n < 65536) {
		cab[nc++] = 126;
		cab[nc++] = (uint8_t)(n >> 8);
		cab[nc++] = (uint8_t)n;
	} else {
		cab[nc++] = 127;
		for (int i = 7; i >= 0; i--)
			cab[nc++] = (uint8_t)((uint64_t)n >> (i * 8));
	}
	return enviarTodo(s, cab, nc) && enviarTodo(s, m.data(), n);
}

/* ---------------- Servidor ---------------- */

MediaServer::MediaServer(uint16_t puerto) : puerto_(puerto) {}

MediaServer::~MediaServer()
{
	detener();
}

bool MediaServer::iniciar()
{
#ifdef _WIN32
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
	sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == SOCKET_MALO)
		return false;
	int si = 1;
#ifdef _WIN32
	setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&si, sizeof(si));
#else
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&si, sizeof(si));
#endif
	sockaddr_in dir = {};
	dir.sin_family = AF_INET;
	dir.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // solo este PC
	bool abierto = false;
	for (int i = 0; i < 10 && !abierto; i++) { // ocupado (p. ej. otro OBS abierto): probar el siguiente
		dir.sin_port = htons((uint16_t)(puerto_ + i));
		if (bind(s, (sockaddr *)&dir, sizeof(dir)) == 0) {
			abierto = true;
			puerto_ = (uint16_t)(puerto_ + i);
		}
	}
	if (!abierto || listen(s, 16) != 0) {
		obs_log(LOG_ERROR, "no pude abrir un puerto local desde el %d", puerto_);
		CERRAR_SOCKET(s);
		return false;
	}
	escucha_ = (intptr_t)s;
	activo_ = true;
	hiloAceptar_ = std::thread(&MediaServer::bucleAceptar, this);
	obs_log(LOG_INFO, "servidor local en 127.0.0.1:%d", puerto_);
	return true;
}

void MediaServer::detener()
{
	if (!activo_.exchange(false))
		return;
	shutdown((sock_t)escucha_, 2); // despierta a accept()
	CERRAR_SOCKET((sock_t)escucha_);
	escucha_ = -1;
	if (hiloAceptar_.joinable())
		hiloAceptar_.join();

	std::vector<std::shared_ptr<Cliente>> todos;
	{
		std::lock_guard<std::mutex> l(mtx_);
		todos.swap(clientes_);
	}
	for (auto &c : todos) {
		c->vivo = false;
		c->cv.notify_all();
		c->cerrar();
		if (c->hiloLectura.joinable())
			c->hiloLectura.join();
		if (c->hiloEnvio.joinable())
			c->hiloEnvio.join();
	}
}

void MediaServer::bucleAceptar()
{
	while (activo_) {
		sock_t c = accept((sock_t)escucha_, nullptr, nullptr);
		if (c == SOCKET_MALO) {
			if (!activo_)
				break;
			continue;
		}
		int si = 1;
		setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char *)&si, sizeof(si));
		auto cli = std::make_shared<Cliente>();
		cli->sock = c;
		// El saludo y la atencion van en su propio hilo
		cli->hiloLectura = std::thread(&MediaServer::atender, this, cli);
		// Sacar a los que ya se fueron. Se espera a sus hilos sin el candado: pueden estar usandolo
		std::vector<std::shared_ptr<Cliente>> muertos;
		{
			std::lock_guard<std::mutex> l(mtx_);
			for (auto it = clientes_.begin(); it != clientes_.end();) {
				if (!(*it)->vivo) {
					muertos.push_back(*it);
					it = clientes_.erase(it);
				} else {
					++it;
				}
			}
			clientes_.push_back(cli);
		}
		for (auto &m : muertos) {
			m->cerrar(); // por si su hilo de lectura sigue esperando datos
			if (m->hiloLectura.joinable())
				m->hiloLectura.join();
			if (m->hiloEnvio.joinable())
				m->hiloEnvio.join();
		}
	}
}

void MediaServer::atender(std::shared_ptr<Cliente> c)
{
	// 1) Leer la peticion HTTP de actualizacion a WebSocket
	std::string req;
	char buf[4096];
	while (req.find("\r\n\r\n") == std::string::npos && req.size() < 16384) {
		int r = recv(c->sock, buf, sizeof(buf), 0);
		if (r <= 0) {
			c->vivo = false;
			c->cerrar();
			return;
		}
		req.append(buf, (size_t)r);
	}
	std::string clave;
	size_t p = req.find("Sec-WebSocket-Key:");
	if (p == std::string::npos)
		p = req.find("sec-websocket-key:");
	if (p != std::string::npos) {
		size_t a = p + 18, b = req.find("\r\n", a);
		clave = req.substr(a, b - a);
		while (!clave.empty() && clave.front() == ' ')
			clave.erase(0, 1);
		while (!clave.empty() && clave.back() == ' ')
			clave.pop_back();
	}
	if (clave.empty() || req.compare(0, 4, "GET ") != 0) {
		const char *no = "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n";
		enviarTodo(c->sock, (const uint8_t *)no, strlen(no));
		c->vivo = false;
		c->cerrar();
		return;
	}
	if (req.substr(0, req.find("\r\n")).find("clave=" + clave_ + " ") == std::string::npos) {
		const char *no = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n\r\n";
		enviarTodo(c->sock, (const uint8_t *)no, strlen(no));
		c->vivo = false;
		c->cerrar();
		return;
	}
	if (req.compare(4, 8, "/control") == 0)
		c->canal = CONTROL;
	else if (req.compare(4, 6, "/audio") == 0)
		c->canal = AUDIO;
	else if (req.compare(4, 15, "/pantalla-audio") == 0)
		c->canal = PANTALLA_AUDIO;
	else if (req.compare(4, 9, "/pantalla") == 0)
		c->canal = PANTALLA;
	else
		c->canal = VIDEO;

	uint8_t h[20];
	sha1(clave + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", h);
	std::string resp = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
			   "Sec-WebSocket-Accept: " +
			   base64(h, 20) + "\r\n\r\n";
	if (!enviarTodo(c->sock, (const uint8_t *)resp.data(), resp.size())) {
		c->vivo = false;
		c->cerrar();
		return;
	}
	static const char *nombres[] = {"camara", "microfono", "pantalla", "audio de pantalla", "control"};
	if (c->canal != CONTROL)
		obs_log(LOG_INFO, "Discord conectado a mi %s", nombres[c->canal]);

	// 2) Hilo de envio: saca mensajes de la cola y los manda
	c->hiloEnvio = std::thread([c]() {
		while (c->vivo) {
			std::shared_ptr<std::vector<uint8_t>> m;
			{
				std::unique_lock<std::mutex> l(c->mtx);
				c->cv.wait(l, [&]() { return !c->cola.empty() || !c->vivo; });
				if (!c->vivo)
					break;
				m = c->cola.front();
				c->cola.pop_front();
			}
			if (!enviarFrame(c->sock, *m, c->canal == CONTROL)) {
				c->vivo = false;
				break;
			}
		}
	});

	if (c->canal == CONTROL)
		encolar(c, saludo_);
	c->listo = true;

	// 3) Este hilo lee lo que mande la pagina (solo nos importa detectar el cierre)
	if (c->canal == CONTROL)
		leerControl(c);
	while (c->vivo && c->canal != CONTROL) {
		int r = recv(c->sock, buf, sizeof(buf), 0);
		if (r <= 0)
			break;
		if (r >= 1 && ((uint8_t)buf[0] & 0x0F) == 0x8) // frame de cierre
			break;
	}
	c->vivo = false;
	c->cv.notify_all();
	c->cerrar();
	if (c->canal != CONTROL)
		obs_log(LOG_INFO, "Discord desconectado de mi %s", nombres[c->canal]);
}

void MediaServer::setControl(const std::string &clave, const std::string &saludo, AlRecibir alRecibir)
{
	clave_ = clave;
	saludo_ = saludo;
	alRecibir_ = std::move(alRecibir);
}

void MediaServer::encolar(const std::shared_ptr<Cliente> &c, const std::string &texto)
{
	{
		std::lock_guard<std::mutex> l(c->mtx);
		if (c->cola.size() > 2000) // pagina colgada: no juntar mensajes para siempre
			return;
		c->cola.push_back(std::make_shared<std::vector<uint8_t>>(texto.begin(), texto.end()));
	}
	c->cv.notify_one();
}

// Lee mensajes de texto WebSocket (los del navegador siempre vienen enmascarados)
void MediaServer::leerControl(std::shared_ptr<Cliente> c)
{
	const uint64_t MAXIMO = 4 << 20;
	auto leer = [&](uint8_t *p, size_t n) {
		while (n > 0) {
			int r = recv(c->sock, (char *)p, (int)n, 0);
			if (r <= 0)
				return false;
			p += r;
			n -= (size_t)r;
		}
		return true;
	};
	std::string mensaje;
	while (c->vivo) {
		uint8_t h[2], ext[8], masc[4];
		if (!leer(h, 2))
			return;
		uint64_t n = h[1] & 0x7F;
		if (n >= 126) {
			int bytes = n == 126 ? 2 : 8;
			if (!leer(ext, (size_t)bytes))
				return;
			n = 0;
			for (int i = 0; i < bytes; i++)
				n = n << 8 | ext[i];
		}
		if (!(h[1] & 0x80) || n > MAXIMO || mensaje.size() + n > MAXIMO || !leer(masc, 4))
			return;
		std::string parte((size_t)n, '\0');
		if (n && !leer((uint8_t *)&parte[0], (size_t)n))
			return;
		for (size_t i = 0; i < parte.size(); i++)
			parte[i] = (char)((uint8_t)parte[i] ^ masc[i & 3]);
		uint8_t tipo = h[0] & 0x0F;
		if (tipo == 0x8)
			return;
		if (tipo > 0x8)
			continue; // ping o pong
		mensaje += parte;
		if (!(h[0] & 0x80))
			continue; // falta el resto
		Respuesta r = alRecibir_ ? alRecibir_(mensaje) : Respuesta();
		mensaje.clear();
		if (r.texto.empty())
			continue;
		if (!r.aTodos) {
			encolar(c, r.texto);
			continue;
		}
		std::lock_guard<std::mutex> l(mtx_);
		for (auto &otro : clientes_)
			if (otro != c && otro->vivo && otro->listo && otro->canal == CONTROL)
				encolar(otro, r.texto);
	}
}

void MediaServer::enviar(Canal canal, std::shared_ptr<std::vector<uint8_t>> mensaje)
{
	std::lock_guard<std::mutex> l(mtx_);
	for (auto &c : clientes_) {
		if (!c->vivo || !c->listo || c->canal != canal)
			continue;
		{
			std::lock_guard<std::mutex> lc(c->mtx);
			// Si la pagina va atrasada, botar lo mas viejo (video: max 2; audio: max ~1 s)
			size_t max = (canal == AUDIO || canal == PANTALLA_AUDIO) ? 50 : 2;
			while (c->cola.size() >= max)
				c->cola.pop_front();
			c->cola.push_back(mensaje);
		}
		c->cv.notify_one();
	}
}

int MediaServer::clientes(Canal canal)
{
	std::lock_guard<std::mutex> l(mtx_);
	int n = 0;
	for (auto &c : clientes_)
		if (c->vivo && c->listo && c->canal == canal)
			n++;
	return n;
}
