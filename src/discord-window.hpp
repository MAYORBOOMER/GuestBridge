#pragma once

#include <QWidget>
#include <string>

class QCefWidget;
struct QCefCookieManager;
class QVBoxLayout;
class QLabel;

// Ventana aparte con Discord web (CEF de obs-browser) y los scripts de captura inyectados
class DiscordWindow : public QWidget {
	Q_OBJECT

public:
	explicit DiscordWindow(QWidget *parent = nullptr);
	~DiscordWindow() override;

	void iniciar();
	void mostrar();
	void cerrarDeVerdad(); // sale de Discord y destruye la ventana
	// true: las voces solo se oyen por las fuentes de OBS (la ventana no suena)
	void setSilenciar(bool silenciar);
	// "misma": las pantallas compartidas van en la escena "GuestBridge"; "otra": en su propia escena
	void setModoPantallas(const std::string &modo);
	// true: al aparecer una fuente se reacomoda toda la escena; false: se respeta el orden del usuario
	void setAutoOrden(bool valor);
	// Ajustes de "Produccion" (borde de quien habla y hablante activo), como objeto JSON
	void setProduccion(const std::string &json);
	// Direccion file:// de persona.html (vacia si falta el archivo)
	// Ejecuta JavaScript en la pagina de Discord (si ya esta cargada)
	void ejecutarJS(const std::string &js);

signals:
	void estadoCambiado(const QString &texto);

protected:
	void closeEvent(QCloseEvent *event) override;

private:
	void esperarCef(int intentos);
	void crearNavegador();
	void despertar();
	std::string armarScript();

	QVBoxLayout *layout = nullptr;
	QLabel *aviso = nullptr;
	QCefWidget *cefWidget = nullptr;
	QCefCookieManager *cookies = nullptr;
	bool saliendo = false;
	bool silenciar = false;
	std::string modoPantallas = "misma";
	bool autoOrden = true;
	std::string produccion = "{}";
	bool cargado = false;
	int intentosDespertar = 0;
};
