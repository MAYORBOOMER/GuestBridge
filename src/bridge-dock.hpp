#pragma once

#include <QComboBox>
#include <QPointer>
#include <QWidget>

#include <functional>
#include <set>
#include <string>
#include <vector>

#include <obs.h>

#include <obs-frontend-api.h>

#include "salidas-persona.hpp"
#include "grabador-personas.hpp"
#include "rotulo.hpp"
#include "sala.hpp"

class QButtonGroup;
class QCheckBox;
class QFontComboBox;
class QDialog;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QTimer;
class QVBoxLayout;
class DiscordWindow;
class MediaCapture;

// Lista desplegable que se rellena justo antes de abrirse (asi siempre esta al dia)
class ComboFuentes : public QComboBox {
	Q_OBJECT
public:
	using QComboBox::QComboBox;
	std::function<void()> alAbrir;
	void showPopup() override
	{
		if (alAbrir)
			alAbrir();
		QComboBox::showPopup();
	}
};

// Panel "GuestBridge" dentro de OBS
class BridgeDock : public QWidget {
	Q_OBJECT

public:
	BridgeDock(MediaCapture *capture, QWidget *parent = nullptr);
	~BridgeDock() override;
	// Panel aparte con la lista de invitados (lo agrega plugin-main; OBS queda como dueno)
	QWidget *invitados() const { return panelSala; }

private slots:
	void abrirDiscord();
	void cerrarDiscord();
	void limpiarFuentes();
	void deshacerLimpieza();
	void aplicarSalidas();
	void leerPistasElegidas();
	void agregarHablanteActivo();
	void actualizarGrabadorMic();

private:
	void actualizarBotones();
	void llenarCamaras();
	void llenarMicrofonos();
	void llenarAudio(ComboFuentes *combo, const QString &guardada);
	void llenarVideo(ComboFuentes *combo, const QString &guardada);
	void elegirCamara();
	void elegirMicrofono();
	void elegirPantalla();
	void elegirAudioPantalla();
	void cargarAjustes();
	void guardarAjustes();
	void aplicarAjustes();
	static void eventoOBS(enum obs_frontend_event event, void *data);

	MediaCapture *capture;
	QLabel *estado = nullptr;
	QPushButton *botonAbrir = nullptr;
	QPushButton *botonCerrar = nullptr;
	QPushButton *botonLimpiar = nullptr;
	QPushButton *botonDeshacer = nullptr;
	// Copia de lo borrado por "Limpiar fuentes", para poder deshacerlo
	struct ItemGuardado {
		std::string escena; // uuid de la escena
		struct vec2 pos, escala, limites;
		float rot = 0;
		uint32_t alin = 0, limitesAlin = 0;
		enum obs_bounds_type limitesTipo = OBS_BOUNDS_NONE;
		struct obs_sceneitem_crop recorte = {};
		bool visible = true, bloqueado = false;
		int orden = 0;
	};
	struct FuenteGuardada {
		obs_data_t *datos = nullptr;
		std::string nombre, uuid;
		std::vector<ItemGuardado> items;
	};
	std::vector<FuenteGuardada> limpiadas;
	void olvidarLimpieza();
	bool activoOculto = false; // la limpieza oculto "Hablante activo" en la escena GuestBridge
	ComboFuentes *comboCamara = nullptr;
	ComboFuentes *comboMic = nullptr;
	ComboFuentes *comboPantalla = nullptr;
	ComboFuentes *comboAudioPantalla = nullptr;
	QComboBox *comboModoPantallas = nullptr;
	QCheckBox *casillaSilenciar = nullptr;
	QCheckBox *casillaAutoOrden = nullptr;
	QCheckBox *casillaPistas = nullptr;
	QCheckBox *casillaNdi = nullptr;
	QCheckBox *casillaOmt = nullptr;
	QLabel *notaOmt = nullptr;
	void mostrarEstadoOmt();
	QLabel *resumenPistas = nullptr;
	SalidasPersona salidas;
	GrabadorPersonas grabador;
	QCheckBox *casillasPista[5] = {};
	QComboBox *comboPistaPantallas = nullptr;
	QCheckBox *casillaWav = nullptr;
	QCheckBox *casillaWavMono = nullptr;
	QCheckBox *casillaWavYo = nullptr;
	QComboBox *comboFormato = nullptr;
	QComboBox *comboBitrate = nullptr;
	QWidget *filaBitrate = nullptr;
	QLabel *estadoWav = nullptr;
	bool wavIncluirYo = true;
	// Pestana "Produccion"
	QCheckBox *casillaBorde = nullptr;
	QComboBox *comboPlantilla = nullptr;
	QCheckBox *casillaVoces = nullptr;
	QString plantillaGuardada = "cuadricula";
	bool plantillaPendiente = false; // se cambio con Discord cerrado
	QString agregarVoces(obs_source_t *escena);
	QPushButton *botonColor = nullptr;
	QComboBox *comboSensibilidad = nullptr;
	QComboBox *comboEspera = nullptr;
	QLabel *notaActivo = nullptr;
	bool bordeGuardado = true;
	QString colorBorde = "#23a55a";
	int umbralVoz = -45;       // dB: sobre este nivel se considera que habla
	int esperaActivo = 700;    // ms hablando antes de pasar a "Hablante activo"
	void pintarBotonColor();
	std::string produccionJson() const;
	void aplicarProduccion();
	// Pestana "Rotulos"
	Rotulos::Config rotulos;
	QCheckBox *casillaRotuloInvitados = nullptr;
	QCheckBox *casillaRotuloHablante = nullptr;
	QCheckBox *casillaRotuloPantallas = nullptr;
	QCheckBox *casillaRotuloBridge = nullptr;
	QCheckBox *casillaRotuloOtras = nullptr;
	QComboBox *comboRotuloModo = nullptr;
	QComboBox *comboRotuloSeg = nullptr;
	QComboBox *comboRotuloTam = nullptr;
	QFontComboBox *comboRotuloLetra = nullptr;
	QButtonGroup *posiciones = nullptr;
	QPushButton *botonRotuloFondo = nullptr;
	QPushButton *botonRotuloTexto = nullptr;
	QCheckBox *casillaRotuloNdi = nullptr;
	QCheckBox *casillaRotuloOmt = nullptr;
	ComboFuentes *comboRotuloPersona = nullptr;
	QComboBox *comboRotuloTipo = nullptr;
	QLineEdit *editoTitulo = nullptr;
	QLineEdit *editoLinea2 = nullptr;
	ComboFuentes *comboRotuloFuente = nullptr;
	QWidget *filaRotuloTexto = nullptr;
	QWidget *filaRotuloFuente = nullptr;
	QTimer *esperaRotulos = nullptr;
	QWidget *crearPestanaRotulos();
	void mostrarRotulos();        // de la configuracion a los controles
	// Aviso cuando alguien comparte pantalla
	QCheckBox *casillaAviso = nullptr;
	bool avisoGuardado = true;
	std::set<std::string> avisadas; // a quienes ya se aviso
	QPointer<QWidget> aviso;
	void revisarCompartidas();
	// Audio: separado por persona, o una sola mezcla en "Hablante activo"
	QComboBox *comboAudio = nullptr;
	QLabel *notaAudio = nullptr;
	bool audioMezcla = false;
	void mostrarModoAudio();
	uint64_t limpiezaEn = 0;
	QPointer<QWidget> avisoSala;
	void mostrarAviso(QPointer<QWidget> &cual, const QString &titulo, const QString &detalle, const QString &boton,
			  std::function<void()> accion);
	// Sala de espera
	QPointer<QWidget> panelSala;
	QLabel *vacioSala = nullptr;
	QPushButton *botonInvitados = nullptr;
	void mostrarInvitados();
	QPushButton *botonOlvidarPanel = nullptr;
	// Silencios rapidos (botones del panel de invitados y atajos de OBS). No se recuerdan al cerrar OBS
	QPushButton *botonMiVoz = nullptr;
	QPushButton *botonLlamada = nullptr;
	bool miVozCallada = false, llamadaCallada = false;
	void callarMiVoz(bool v);
	void callarLlamada(bool v);
	void pintarSilencios();
	obs_hotkey_id atajoMiVoz = OBS_INVALID_HOTKEY_ID, atajoLlamada = OBS_INVALID_HOTKEY_ID;
	QTimer *esperaAtajos = nullptr;
	bool cerrando = false;
	void quitarAtajos();
	static void alCambiarAtajos(void *data, calldata_t *cd);
	QVBoxLayout *filasSala = nullptr;
	QScrollArea *zonaSala = nullptr;
	QComboBox *comboSala = nullptr;
	QCheckBox *casillaAvisoSala = nullptr;
	QCheckBox *casillaGrabarEspera = nullptr;
	QPushButton *botonOlvidar = nullptr;
	Sala::Estado sala;
	std::vector<std::pair<std::string, std::string>> gentePintada;
	std::vector<bool> esperaPintada;
	std::set<std::string> avisadosSala;
	void revisarSala(bool forzar = false);
	void ponerAlAire(const std::vector<std::pair<std::string, std::string>> &quienes, bool alAire);
	void aplicarSala();
	void leerRotulos();           // de los controles a la configuracion
	void llenarPersonasRotulo();
	void mostrarPersonaRotulo();
	void llenarFuentesRotulo(const QString &guardada);
	QPushButton *botonConfig = nullptr;
	QDialog *config = nullptr;
	QTimer *revision = nullptr;
	QTimer *actividad = nullptr;
	QPointer<DiscordWindow> ventana;
	QString camaraGuardada, micGuardado, pantallaGuardada, audioPantallaGuardado;
	QString modoPantallasGuardado = "misma";
	bool llenando = false;
	bool silenciarGuardado = false;
	bool primeraVezVista = false; // ya acepto la ventana de primera vez
	bool panelMostrado = false;   // OBS deja ocultos los paneles nuevos: abrir el nuestro una sola vez
	void mostrarPanelNuevo();
	QPointer<QWidget> panelNuevo; // mientras se vigila que OBS no lo esconda
	bool eventFilter(QObject *obj, QEvent *e) override;
	bool mostrarPrimeraVez();     // false: el usuario cancelo
	QLabel *avisoDoble = nullptr; // los invitados podrian oirse dobles en la transmision
	void revisarAudioDoble();
	bool autoOrdenGuardado = true;
};
