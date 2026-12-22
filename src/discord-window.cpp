#include "discord-window.hpp"
#include "browser-panel.hpp"
#include "control.hpp"

#include <obs-module.h>
#include <plugin-support.h>
#include <util/platform.h>

#include <QCloseEvent>
#include <QColor>
#include <QFont>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPalette>
#include <QLabel>
#include <QMessageBox>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <cstdint>
#include <string>

static QCef *cef = nullptr;

static const char *DISCORD_URL = "https://discord.com/app";

DiscordWindow::DiscordWindow(QWidget *parent) : QWidget(parent, Qt::Window)
{
	setWindowTitle("GuestBridge - Discord");
	resize(1280, 800);

	layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);

	// Fondo oscuro (como Discord) mientras se prepara el navegador
	setAutoFillBackground(true);
	QPalette pal = palette();
	pal.setColor(QPalette::Window, QColor(0x31, 0x33, 0x38));
	pal.setColor(QPalette::WindowText, QColor(0xdb, 0xde, 0xe1));
	setPalette(pal);

	aviso = new QLabel(QString::fromUtf8(obs_module_text("Loading")), this);
	aviso->setAlignment(Qt::AlignCenter);
	QFont f = aviso->font();
	f.setPointSize(f.pointSize() + 4);
	aviso->setFont(f);
	layout->addWidget(aviso);
}

DiscordWindow::~DiscordWindow()
{
	if (cookies) {
		cookies->FlushStore();
		delete cookies;
		cookies = nullptr;
	}
}

void DiscordWindow::iniciar()
{
	if (!cef) {
		int version = obs_browser_qcef_version();
		obs_log(LOG_INFO, "obs-browser QCef version %d", version);
		cef = obs_browser_init_panel();
	}
	if (!cef) {
		obs_log(LOG_ERROR, "obs-browser no esta disponible");
		aviso->setText(QString::fromUtf8(obs_module_text("NoBrowser")));
		emit estadoCambiado(QString::fromUtf8(obs_module_text("NoBrowser")));
		return;
	}

	emit estadoCambiado(QString::fromUtf8(obs_module_text("Loading")));
	cef->init_browser();
	esperarCef(0);
}

// Espera sin bloquear OBS a que el navegador interno este listo
void DiscordWindow::esperarCef(int intentos)
{
	if (cef->initialized()) {
		crearNavegador();
		return;
	}
	if (intentos > 300) { // ~30 segundos
		obs_log(LOG_ERROR, "el navegador interno no se inicio a tiempo");
		aviso->setText(QString::fromUtf8(obs_module_text("NoBrowser")));
		return;
	}
	QTimer::singleShot(100, this, [this, intentos]() { esperarCef(intentos + 1); });
}

void DiscordWindow::crearNavegador()
{
	// Cookies propias: la sesion de Discord queda guardada entre aperturas
	cookies = cef->create_cookie_manager("guestbridge", true);

	cefWidget = cef->create_widget(this, DISCORD_URL, cookies);
	if (!cefWidget) {
		obs_log(LOG_ERROR, "no se pudo crear el navegador");
		aviso->setText(QString::fromUtf8(obs_module_text("NoBrowser")));
		return;
	}

	// Se ejecuta cada vez que termina de cargar la pagina principal de Discord
	std::string script = armarScript();
	if (script.empty()) {
		emit estadoCambiado(QString::fromUtf8(obs_module_text("NoScripts")));
	} else {
		cefWidget->setStartupScript(script);
		emit estadoCambiado(QString::fromUtf8(obs_module_text("Loading")));
	}

	layout->removeWidget(aviso);
	aviso->hide();
	layout->addWidget(cefWidget);

	// Mostrar la ventana recien ahora, con el navegador ya dentro (si no, CEF puede quedar sin pintar)
	mostrar();

	// El navegador de OBS a veces nace "dormido" (cree que su ventana no se ve y no dibuja).
	// Un vigia dentro de la pagina lo detecta y avisa cambiando el titulo:
	//   __dbridge_despertar__ -> esta dormido: minimizar/restaurar lo despierta
	//   __dbridge_ok__        -> esta dibujando bien
	connect(cefWidget, &QCefWidget::titleChanged, this, [this](const QString &titulo) {
		if (titulo == QLatin1String("__dbridge_despertar__")) {
			despertar();
		} else if (titulo == QLatin1String("__dbridge_ok__") && !cargado) {
			cargado = true;
			obs_log(LOG_INFO, "Discord cargado y dibujando");
			emit estadoCambiado(QString::fromUtf8(obs_module_text("StatusOpen")));
		}
	});
	// Respaldo por si el vigia no alcanza a avisar
	QTimer::singleShot(12000, this, [this]() {
		if (!cargado)
			despertar();
	});
}

void DiscordWindow::despertar()
{
	if (saliendo || !isVisible() || isMinimized())
		return; // si el usuario la minimizo, no tocar
	if (intentosDespertar >= 4)
		return;
	intentosDespertar++;
	obs_log(LOG_INFO, "despertando la ventana de Discord (intento %d)", intentosDespertar);
	showMinimized();
	QTimer::singleShot(250, this, [this]() {
		if (!saliendo) {
			showNormal();
			raise();
			activateWindow();
		}
	});
}

static std::string leerArchivoDeDatos(const char *nombre)
{
	char *ruta = obs_module_file(nombre);
	if (!ruta) {
		obs_log(LOG_ERROR, "no encontre %s en la carpeta data del plugin", nombre);
		return {};
	}
	char *texto = os_quick_read_utf8_file(ruta);
	bfree(ruta);
	if (!texto) {
		obs_log(LOG_ERROR, "no pude leer %s", nombre);
		return {};
	}
	std::string s(texto);
	bfree(texto);
	return s;
}

// Vigia: si requestAnimationFrame no corre, el navegador no esta dibujando ("dormido").
// Avisa al plugin cambiando el titulo un instante y vuelve a revisar.
static const char *VIGIA = R"JS(
(() => {
  if (window.__dbridgeVigia) return;
  window.__dbridgeVigia = true;
  const marcar = (t) => {
    const antes = document.title;
    document.title = t;
    setTimeout(() => { if (document.title === t) document.title = antes; }, 400);
  };
  let intentos = 0;
  const revisar = () => {
    let dibuja = false;
    requestAnimationFrame(() => { dibuja = true; });
    setTimeout(() => {
      if (dibuja) { marcar('__dbridge_ok__'); return; }
      marcar('__dbridge_despertar__');
      if (++intentos < 4) setTimeout(revisar, 2500);
    }, 1200);
  };
  revisar();
})();
)JS";

// Une: vigia + ruta de persona.html + discord-fix-pt.js + discord-capture.js
std::string DiscordWindow::armarScript()
{
	std::string fix = leerArchivoDeDatos("discord-fix-pt.js");
	std::string captura = leerArchivoDeDatos("discord-capture.js");
	std::string medios = leerArchivoDeDatos("discord-media.js");
	std::string audio = leerArchivoDeDatos("discord-audio.js");
	if (fix.empty() || captura.empty())
		return {};

	std::string personaUrl = Control::urlPersona();

	std::string s;
	s += VIGIA;
	s += "window.__DBRIDGE_PLUGIN = true;\n";
	s += "window.__DBRIDGE_PERSONA = \"" + personaUrl + "\";\n";
	// Nombres que se ven en OBS, en su idioma
	QJsonObject nombres;
	nombres["pantallas"] = QString::fromUtf8(obs_module_text("NameScreensScene"));
	nombres["sufijo"] = QString::fromUtf8(obs_module_text("NameScreenSuffix"));
	nombres["activo"] = QString::fromUtf8(obs_module_text("ActiveSource"));
	s += "window.__DBRIDGE_NOMBRES = " + QJsonDocument(nombres).toJson(QJsonDocument::Compact).toStdString() + ";\n";
	s += "window.__DBRIDGE_MEDIA_PORT = " + std::to_string(Control::puerto()) + ";\n";
	// La clave solo se entrega a Discord, y se borra apenas la leen los guiones
	s += "if (/(^|\\.)discord\\.com$/.test(location.hostname)) window.__DBRIDGE_CLAVE = \"" + Control::clave() + "\";\n";
	s += fix;
	s += "\n;\n";
	s += medios;
	s += "\n;\n";
	s += std::string("window.__DBRIDGE_SILENCIAR = ") + (silenciar ? "true" : "false") + ";\n";
	s += "window.__DBRIDGE_PANTALLAS = \"" + modoPantallas + "\";\n";
	s += std::string("window.__DBRIDGE_AUTOORDEN = ") + (autoOrden ? "true" : "false") + ";\n";
	s += "window.__DBRIDGE_PRODUCCION = " + produccion + ";\n";
	s += audio;
	s += "\n;\n";
	s += captura;
	s += "\n;\ndelete window.__DBRIDGE_CLAVE;\n";
	return s;
}

void DiscordWindow::setSilenciar(bool valor)
{
	silenciar = valor;
	if (cefWidget) {
		// Al instante en la pagina ya abierta (y el guion de inicio lo aplica en cada recarga)
		cefWidget->executeJavaScript(std::string("window.__dbridgeSilenciar && window.__dbridgeSilenciar(") +
					     (valor ? "true" : "false") + ");");
		std::string script = armarScript();
		if (!script.empty())
			cefWidget->setStartupScript(script);
	}
}

void DiscordWindow::setModoPantallas(const std::string &modo)
{
	modoPantallas = (modo == "otra") ? "otra" : "misma";
	if (cefWidget) {
		// Al instante (mueve las fuentes de pantalla) y en cada recarga de la pagina
		cefWidget->executeJavaScript("window.dbridge && window.dbridge.setModoPantallas && "
					     "window.dbridge.setModoPantallas('" +
					     modoPantallas + "');");
		std::string script = armarScript();
		if (!script.empty())
			cefWidget->setStartupScript(script);
	}
}

void DiscordWindow::setAutoOrden(bool valor)
{
	autoOrden = valor;
	if (cefWidget) {
		cefWidget->executeJavaScript(std::string("window.dbridge && window.dbridge.setAutoOrden && "
							 "window.dbridge.setAutoOrden(") +
					     (valor ? "true" : "false") + ");");
		std::string script = armarScript();
		if (!script.empty())
			cefWidget->setStartupScript(script);
	}
}

void DiscordWindow::setProduccion(const std::string &json)
{
	produccion = json;
	if (cefWidget) {
		cefWidget->executeJavaScript("window.dbridge && window.dbridge.setProduccion && "
					     "window.dbridge.setProduccion(" +
					     json + ");");
		std::string script = armarScript();
		if (!script.empty())
			cefWidget->setStartupScript(script);
	}
}

void DiscordWindow::ejecutarJS(const std::string &js)
{
	if (cefWidget)
		cefWidget->executeJavaScript(js);
}

void DiscordWindow::mostrar()
{
	showNormal();
	raise();
	activateWindow();
	if (cefWidget) {
		emit estadoCambiado(QString::fromUtf8(obs_module_text(cargado ? "StatusOpen" : "Loading")));
		// Si todavia no confirmo que dibuja (p. ej. se minimizo mientras cargaba), revisar de nuevo
		if (!cargado && intentosDespertar > 0) {
			intentosDespertar = 0;
			cefWidget->executeJavaScript(std::string("window.__dbridgeVigia = false;\n") + VIGIA);
		}
	}
}

// La X solo minimiza la ventana: Discord sigue conectado a la llamada
void DiscordWindow::closeEvent(QCloseEvent *event)
{
	if (saliendo) {
		event->accept();
		return;
	}
	event->ignore();

	// Ya minimizada (p. ej. la X de la vista previa de la barra de tareas): preguntar si cerrar de verdad
	if (isMinimized()) {
		QMessageBox caja(QMessageBox::Question, QString::fromUtf8(obs_module_text("CloseDiscord")),
				 QString::fromUtf8(obs_module_text("CloseConfirm")), QMessageBox::Yes | QMessageBox::No);
		caja.setDefaultButton(QMessageBox::No);
		caja.setWindowFlag(Qt::WindowStaysOnTopHint, true);
		if (caja.exec() == QMessageBox::Yes)
			QMetaObject::invokeMethod(this, [this]() { cerrarDeVerdad(); }, Qt::QueuedConnection);
		return;
	}

	// Esconder la ventana hace que el navegador deje de procesar el video;
	// minimizar no. Por eso la X minimiza.
	showMinimized();
	emit estadoCambiado(QString::fromUtf8(obs_module_text("StatusHidden")));
}

void DiscordWindow::cerrarDeVerdad()
{
	if (saliendo)
		return;
	saliendo = true;
	hide();
	if (cefWidget) {
		cefWidget->closeBrowser(); // espera a que CEF cierre el navegador
	}
	delete this;
}
