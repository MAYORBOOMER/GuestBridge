#include "bridge-dock.hpp"
#include "discord-window.hpp"
#include "media-capture.hpp"

#include <obs-module.h>
#include <plugin-support.h>
#include "control.hpp"
#include <util/platform.h>

#include <cstring>

#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QDialog>
#include <QDockWidget>
#include <QEvent>
#include <QFrame>
#include <QGroupBox>
#include <QScreen>
#include <QScrollArea>
#include <QTabWidget>
#include <QHBoxLayout>
#include <QSizePolicy>
#include <QFontComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <iterator>
#include <vector>

static QString texto(const char *clave)
{
	return QString::fromUtf8(obs_module_text(clave));
}

// Nuestras propias fuentes de participantes no se ofrecen (harian un circulo)
static bool esFuentePropia(const char *nombre)
{
	return nombre && strncmp(nombre, "Discord \xE2\x80\x93 ", 12) == 0;
}

static void aplicarModoAudio(bool mezcla);
static void mostrarHablantes(bool tambienBridge);

BridgeDock::BridgeDock(MediaCapture *cap, QWidget *parent) : QWidget(parent), capture(cap)
{
	auto *layout = new QVBoxLayout(this);

	// Atajos: se asignan en Ajustes > Atajos de OBS. Se guardan con los ajustes del plugin.
	atajoMiVoz = obs_hotkey_register_frontend(
		"dbridge_mi_voz", obs_module_text("HotkeyMe"),
		[](void *p, obs_hotkey_id, obs_hotkey_t *, bool pulsado) {
			auto *d = static_cast<BridgeDock *>(p);
			if (pulsado)
				QMetaObject::invokeMethod(d, [d]() { d->callarMiVoz(!d->miVozCallada); }, Qt::QueuedConnection);
		},
		this);
	atajoLlamada = obs_hotkey_register_frontend(
		"dbridge_llamada", obs_module_text("HotkeyCall"),
		[](void *p, obs_hotkey_id, obs_hotkey_t *, bool pulsado) {
			auto *d = static_cast<BridgeDock *>(p);
			if (pulsado)
				QMetaObject::invokeMethod(d, [d]() { d->callarLlamada(!d->llamadaCallada); },
							  Qt::QueuedConnection);
		},
		this);
	esperaAtajos = new QTimer(this);
	esperaAtajos->setSingleShot(true);
	connect(esperaAtajos, &QTimer::timeout, this, [this]() { guardarAjustes(); });

	botonAbrir = new QPushButton(this);
	botonAbrir->setMinimumHeight(32);
	connect(botonAbrir, &QPushButton::clicked, this, &BridgeDock::abrirDiscord);

	botonCerrar = new QPushButton(texto("CloseDiscord"), this);
	connect(botonCerrar, &QPushButton::clicked, this, &BridgeDock::cerrarDiscord);

	botonLimpiar = new QPushButton(texto("CleanSources"), this);
	botonLimpiar->setToolTip(texto("CleanSourcesTip"));
	connect(botonLimpiar, &QPushButton::clicked, this, &BridgeDock::limpiarFuentes);
	botonDeshacer = new QPushButton(texto("UndoClean"), this);
	botonDeshacer->setToolTip(texto("UndoCleanTip"));
	botonDeshacer->setVisible(false);
	connect(botonDeshacer, &QPushButton::clicked, this, &BridgeDock::deshacerLimpieza);

	estado = new QLabel(texto("StatusClosed"), this);
	estado->setWordWrap(true);
	avisoDoble = new QLabel(texto("DoubleAudio"), this);
	avisoDoble->setWordWrap(true);
	avisoDoble->setToolTip(texto("DoubleAudioTip"));
	avisoDoble->setStyleSheet("color: #e0a030;");
	avisoDoble->setVisible(false);

	comboCamara = new ComboFuentes(this);
	comboCamara->alAbrir = [this]() { llenarCamaras(); };
	connect(comboCamara, &QComboBox::currentIndexChanged, this, [this]() { elegirCamara(); });

	comboMic = new ComboFuentes(this);
	comboMic->alAbrir = [this]() { llenarMicrofonos(); };
	connect(comboMic, &QComboBox::currentIndexChanged, this, [this]() { elegirMicrofono(); });

	casillaSilenciar = new QCheckBox(texto("MuteWindow"), this);
	casillaSilenciar->setToolTip(texto("MuteWindowTip"));
	connect(casillaSilenciar, &QCheckBox::toggled, this, [this](bool v) {
		silenciarGuardado = v;
		revisarAudioDoble();
		if (ventana)
			ventana->setSilenciar(v || llamadaCallada);
		guardarAjustes();
	});

	comboPantalla = new ComboFuentes(this);
	comboPantalla->alAbrir = [this]() { llenarVideo(comboPantalla, pantallaGuardada); };
	connect(comboPantalla, &QComboBox::currentIndexChanged, this, [this]() { elegirPantalla(); });

	comboAudioPantalla = new ComboFuentes(this);
	comboAudioPantalla->alAbrir = [this]() { llenarAudio(comboAudioPantalla, audioPantallaGuardado); };
	connect(comboAudioPantalla, &QComboBox::currentIndexChanged, this, [this]() { elegirAudioPantalla(); });

	comboModoPantallas = new QComboBox(this);
	comboModoPantallas->addItem(texto("ScreensSameScene"), QString("misma"));
	comboModoPantallas->addItem(texto("ScreensOtherScene"), QString("otra"));
	connect(comboModoPantallas, &QComboBox::currentIndexChanged, this, [this]() {
		if (llenando)
			return;
		modoPantallasGuardado = comboModoPantallas->currentData().toString();
		if (ventana)
			ventana->setModoPantallas(modoPantallasGuardado.toStdString());
		guardarAjustes();
	});

	auto *ayuda = new QLabel(texto("MediaHelp"), this);
	ayuda->setWordWrap(true);
	ayuda->setStyleSheet("color: gray;");

	casillaAutoOrden = new QCheckBox(texto("AutoArrange"), this);
	casillaAutoOrden->setToolTip(texto("AutoArrangeTip"));
	connect(casillaAutoOrden, &QCheckBox::toggled, this, [this](bool v) {
		autoOrdenGuardado = v;
		if (ventana)
			ventana->setAutoOrden(v);
		guardarAjustes();
	});

	// ---- Panel (compacto): solo lo de uso diario ----
	botonConfig = new QPushButton(texto("Settings"), this);
	connect(botonConfig, &QPushButton::clicked, this, [this]() {
		if (QScreen *pantalla = screen()) {
			QRect zona = pantalla->availableGeometry();
			if (config->height() > zona.height() - 60 || config->width() > zona.width() - 60)
				config->resize(std::min(config->width(), zona.width() - 60),
					       std::min(config->height(), zona.height() - 60));
		}
		config->show();
		config->raise();
		config->activateWindow();
	});
	estado->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	layout->addWidget(botonAbrir);
	layout->addWidget(botonCerrar);
	// Panel aparte: quien esta en la llamada, y si sale por OBS o espera
	panelSala = new QWidget();
	auto *vs = new QVBoxLayout(panelSala);
	botonMiVoz = new QPushButton(panelSala);
	botonMiVoz->setToolTip(texto("MuteMeTip"));
	connect(botonMiVoz, &QPushButton::clicked, this, [this]() { callarMiVoz(!miVozCallada); });
	botonLlamada = new QPushButton(panelSala);
	botonLlamada->setToolTip(texto("MuteCallTip"));
	connect(botonLlamada, &QPushButton::clicked, this, [this]() { callarLlamada(!llamadaCallada); });
	vs->addWidget(botonMiVoz);
	vs->addWidget(botonLlamada);
	vs->addSpacing(4);
	vacioSala = new QLabel(texto("RoomEmpty"), panelSala);
	vacioSala->setWordWrap(true);
	vacioSala->setStyleSheet("color: gray;");
	vs->addWidget(vacioSala);
	zonaSala = new QScrollArea(panelSala);
	zonaSala->setWidgetResizable(true);
	zonaSala->setFrameShape(QFrame::NoFrame);
	zonaSala->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	auto *cont = new QWidget();
	filasSala = new QVBoxLayout(cont);
	filasSala->setContentsMargins(0, 0, 0, 0);
	filasSala->setSpacing(4);
	zonaSala->setWidget(cont);
	zonaSala->setVisible(false);
	vs->addWidget(zonaSala, 1);
	vs->addStretch(0);
	botonOlvidarPanel = new QPushButton(panelSala);
	botonOlvidarPanel->setToolTip(texto("RoomForgetTip"));
	botonOlvidarPanel->setVisible(false);
	connect(botonOlvidarPanel, &QPushButton::clicked, this, [this]() { botonOlvidar->click(); });
	vs->addWidget(botonOlvidarPanel);

	botonInvitados = new QPushButton(texto("RoomButton"), this);
	botonInvitados->setToolTip(texto("RoomButtonTip"));
	connect(botonInvitados, &QPushButton::clicked, this, &BridgeDock::mostrarInvitados);
	layout->addWidget(botonInvitados);
	layout->addWidget(botonConfig);
	layout->addWidget(botonLimpiar);
	layout->addWidget(botonDeshacer);
	layout->addWidget(estado);
	layout->addWidget(avisoDoble);
	layout->addStretch(1);
	setMinimumSize(0, 0);

	// ---- Ventana de configuracion aparte ----
	config = new QDialog(this, Qt::Window);
	config->setWindowTitle(texto("SettingsTitle"));
	config->setMinimumWidth(420);
	auto *cl = new QVBoxLayout(config);

	auto *grupoEnvio = new QGroupBox(texto("GroupSend"), config);
	auto *ge = new QVBoxLayout(grupoEnvio);
	ge->addWidget(new QLabel(texto("MyCamera"), grupoEnvio));
	ge->addWidget(comboCamara);
	ge->addWidget(new QLabel(texto("MyMicrophone"), grupoEnvio));
	ge->addWidget(comboMic);
	ge->addWidget(new QLabel(texto("MyScreen"), grupoEnvio));
	ge->addWidget(comboPantalla);
	ge->addWidget(new QLabel(texto("MyScreenAudio"), grupoEnvio));
	ge->addWidget(comboAudioPantalla);
	ge->addWidget(ayuda);

	auto *grupoRecibo = new QGroupBox(texto("GroupReceive"), config);
	auto *gr = new QVBoxLayout(grupoRecibo);
	gr->addWidget(new QLabel(texto("ScreensWhere"), grupoRecibo));
	gr->addWidget(comboModoPantallas);
	gr->addWidget(casillaAutoOrden);
	gr->addWidget(casillaSilenciar);
	gr->addSpacing(6);
	gr->addWidget(new QLabel(texto("AudioMode"), grupoRecibo));
	comboAudio = new QComboBox(grupoRecibo);
	comboAudio->addItem(texto("AudioSplit"), false);
	comboAudio->addItem(texto("AudioMix"), true);
	notaAudio = new QLabel(grupoRecibo);
	notaAudio->setWordWrap(true);
	gr->addWidget(comboAudio);
	gr->addWidget(notaAudio);
	gr->addSpacing(6);
	connect(comboAudio, &QComboBox::currentIndexChanged, this, [this]() {
		if (llenando)
			return;
		audioMezcla = comboAudio->currentData().toBool();
		mostrarModoAudio();
		aplicarProduccion(); // primero la captura, despues el audio de cada fuente
		aplicarSalidas();
	});
	casillaAviso = new QCheckBox(texto("ShareNotice"), grupoRecibo);
	casillaAviso->setToolTip(texto("ShareNoticeTip"));
	gr->addWidget(casillaAviso);
	connect(casillaAviso, &QCheckBox::toggled, this, [this](bool v) {
		if (llenando)
			return;
		avisoGuardado = v;
		if (!v && aviso)
			aviso->close();
		guardarAjustes();
	});

	auto *grupoSalidas = new QGroupBox(texto("GroupOutputs"), config);
	auto *gs = new QVBoxLayout(grupoSalidas);
	casillaPistas = new QCheckBox(texto("TrackPerPerson"), grupoSalidas);
	casillaPistas->setToolTip(texto("TrackPerPersonTip"));
	resumenPistas = new QLabel(grupoSalidas);
	resumenPistas->setWordWrap(true);
	resumenPistas->setStyleSheet("color: gray;");
	casillaNdi = new QCheckBox(texto("NdiPerPerson"), grupoSalidas);
	bool hayNdi = SalidasPersona::ndiDisponible();
	casillaNdi->setEnabled(hayNdi);
	casillaNdi->setToolTip(hayNdi ? texto("NdiPerPersonTip") : texto("NdiMissing"));
	auto *notaNdi = new QLabel(hayNdi ? texto("NdiNeeds") : texto("NdiMissing"), grupoSalidas);
	notaNdi->setWordWrap(true);
	notaNdi->setStyleSheet(hayNdi ? "color: gray;" : "color: #e0a030;");
	casillaOmt = new QCheckBox(texto("OmtPerPerson"), grupoSalidas);
	casillaOmt->setToolTip(texto("OmtPerPersonTip"));
	casillaOmt->setEnabled(OmtPersona::archivosPresentes());
	notaOmt = new QLabel(grupoSalidas);
	notaOmt->setWordWrap(true);
	auto *notaSalidas = new QLabel(texto("OutputsNote"), grupoSalidas);
	notaSalidas->setWordWrap(true);
	notaSalidas->setStyleSheet("color: gray;");
	// Que pistas se van usando automaticamente
	auto *filaPistas = new QWidget(grupoSalidas);
	auto *fp = new QHBoxLayout(filaPistas);
	fp->setContentsMargins(0, 0, 0, 0);
	fp->addWidget(new QLabel(texto("GuestTracks"), filaPistas));
	for (int i = 0; i < 5; i++) {
		casillasPista[i] = new QCheckBox(QString::number(i + 2), filaPistas);
		fp->addWidget(casillasPista[i]);
		connect(casillasPista[i], &QCheckBox::toggled, this, [this]() {
			if (llenando)
				return;
			leerPistasElegidas();
		});
	}
	fp->addStretch(1);
	auto *filaPant = new QWidget(grupoSalidas);
	auto *fpa = new QHBoxLayout(filaPant);
	fpa->setContentsMargins(0, 0, 0, 0);
	fpa->addWidget(new QLabel(texto("ScreenTrack"), filaPant));
	comboPistaPantallas = new QComboBox(filaPant);
	comboPistaPantallas->addItem(texto("ScreenTrackLikeGuests"), 0);
	for (int t = 2; t <= 6; t++)
		comboPistaPantallas->addItem(texto("TrackN").arg(t), t);
	fpa->addWidget(comboPistaPantallas, 1);
	connect(comboPistaPantallas, &QComboBox::currentIndexChanged, this, [this]() {
		if (llenando)
			return;
		leerPistasElegidas();
	});

	gs->addWidget(casillaPistas);
	gs->addWidget(filaPistas);
	gs->addWidget(filaPant);
	gs->addWidget(resumenPistas);
	gs->addWidget(casillaNdi);
	gs->addWidget(notaNdi);
	gs->addWidget(casillaOmt);
	gs->addWidget(notaOmt);
	gs->addWidget(notaSalidas);
	connect(casillaPistas, &QCheckBox::toggled, this, [this](bool v) {
		salidas.setPistas(v);
		resumenPistas->setVisible(v);
		aplicarSalidas();
		guardarAjustes();
	});
	connect(casillaNdi, &QCheckBox::toggled, this, [this](bool v) {
		salidas.setNdi(v);
		aplicarSalidas();
		guardarAjustes();
	});
	connect(casillaOmt, &QCheckBox::toggled, this, [this](bool v) {
		salidas.setOmt(v);
		aplicarSalidas();
		guardarAjustes();
	});

	auto *grupoWav = new QGroupBox(texto("GroupWav"), config);
	auto *gw = new QVBoxLayout(grupoWav);
	casillaWav = new QCheckBox(texto("RecPerPerson"), grupoWav);
	casillaWav->setToolTip(texto("RecPerPersonTip"));
	casillaWavMono = new QCheckBox(texto("RecMono"), grupoWav);
	casillaWavYo = new QCheckBox(texto("WavIncludeMe"), grupoWav);
	estadoWav = new QLabel(texto("RecNote"), grupoWav);
	estadoWav->setWordWrap(true);
	estadoWav->setStyleSheet("color: gray;");
	// Formato del archivo
	auto *filaFormato = new QWidget(grupoWav);
	auto *ff = new QHBoxLayout(filaFormato);
	ff->setContentsMargins(0, 0, 0, 0);
	ff->addWidget(new QLabel(texto("RecFormat"), filaFormato));
	comboFormato = new QComboBox(filaFormato);
	comboFormato->addItem(texto("FormatWav24"), (int)FormatoAudio::WAV24);
	comboFormato->addItem(texto("FormatWav32"), (int)FormatoAudio::WAV32F);
	comboFormato->addItem(texto("FormatFlac"), (int)FormatoAudio::FLAC);
	comboFormato->addItem(texto("FormatMp3"), (int)FormatoAudio::MP3);
	ff->addWidget(comboFormato, 1);
	filaBitrate = new QWidget(grupoWav);
	auto *fb = new QHBoxLayout(filaBitrate);
	fb->setContentsMargins(0, 0, 0, 0);
	fb->addWidget(new QLabel(texto("Mp3Bitrate"), filaBitrate));
	comboBitrate = new QComboBox(filaBitrate);
	for (int k : {96, 128, 160, 192, 256, 320})
		comboBitrate->addItem(QString::number(k) + " kbps", k);
	fb->addWidget(comboBitrate, 1);
	connect(comboFormato, &QComboBox::currentIndexChanged, this, [this]() {
		if (llenando)
			return;
		grabador.setFormato((FormatoAudio)comboFormato->currentData().toInt());
		filaBitrate->setVisible(grabador.formatoActual() == FormatoAudio::MP3);
		guardarAjustes();
	});
	connect(comboBitrate, &QComboBox::currentIndexChanged, this, [this]() {
		if (llenando)
			return;
		grabador.setBitrateMp3(comboBitrate->currentData().toInt());
		guardarAjustes();
	});

	gw->addWidget(casillaWav);
	gw->addWidget(filaFormato);
	gw->addWidget(filaBitrate);
	gw->addWidget(casillaWavMono);
	gw->addWidget(casillaWavYo);
	casillaGrabarEspera = new QCheckBox(texto("RecWaiting"), grupoWav);
	casillaGrabarEspera->setToolTip(texto("RecWaitingTip"));
	gw->addWidget(casillaGrabarEspera);
	connect(casillaGrabarEspera, &QCheckBox::toggled, this, [this](bool v) {
		if (llenando)
			return;
		sala.grabar = v;
		aplicarSala();
	});
	gw->addWidget(estadoWav);
	connect(casillaWav, &QCheckBox::toggled, this, [this](bool v) {
		grabador.setActivo(v);
		casillaWavMono->setEnabled(v);
		casillaWavYo->setEnabled(v);
		// Si OBS ya esta grabando, empezar/terminar ahora
		if (v && obs_frontend_recording_active())
			grabador.iniciar();
		if (!v)
			grabador.detener();
		casillaGrabarEspera->setEnabled(v);
		aplicarProduccion();
	});
	connect(casillaWavMono, &QCheckBox::toggled, this, [this](bool v) {
		grabador.setMonoInvitados(v);
		guardarAjustes();
	});
	connect(casillaWavYo, &QCheckBox::toggled, this, [this](bool v) {
		wavIncluirYo = v;
		actualizarGrabadorMic();
		guardarAjustes();
	});

	// ---- Produccion: plantilla de la escena "GuestBridge" ----
	auto *grupoPlantilla = new QGroupBox(texto("GroupLayout"), config);
	auto *gpl = new QVBoxLayout(grupoPlantilla);
	comboPlantilla = new QComboBox(grupoPlantilla);
	comboPlantilla->addItem(texto("LayoutGrid"), QString("cuadricula"));
	comboPlantilla->addItem(texto("LayoutSpeaker"), QString("hablante"));
	comboPlantilla->addItem(texto("LayoutSide"), QString("lateral"));
	auto *notaPlantilla = new QLabel(texto("LayoutNote"), grupoPlantilla);
	notaPlantilla->setWordWrap(true);
	notaPlantilla->setStyleSheet("color: gray;");
	gpl->addWidget(comboPlantilla);
	gpl->addWidget(notaPlantilla);
	connect(comboPlantilla, &QComboBox::currentIndexChanged, this, [this]() {
		if (llenando)
			return;
		plantillaGuardada = comboPlantilla->currentData().toString();
		plantillaPendiente = !ventana;
		aplicarProduccion();
	});

	// ---- Produccion: sala de espera ----
	auto *grupoSala = new QGroupBox(texto("GroupRoom"), grupoPlantilla->parentWidget());
	auto *gsa = new QVBoxLayout(grupoSala);
	comboSala = new QComboBox(grupoSala);
	comboSala->addItem(texto("RoomDirect"), false);
	comboSala->addItem(texto("RoomWait"), true);
	casillaAvisoSala = new QCheckBox(texto("RoomNotice"), grupoSala);
	botonOlvidar = new QPushButton(grupoSala);
	botonOlvidar->setToolTip(texto("RoomForgetTip"));
	auto *notaSala = new QLabel(texto("RoomNote"), grupoSala);
	notaSala->setWordWrap(true);
	notaSala->setStyleSheet("color: gray;");
	gsa->addWidget(new QLabel(texto("RoomNew"), grupoSala));
	gsa->addWidget(comboSala);
	gsa->addWidget(casillaAvisoSala);
	gsa->addWidget(botonOlvidar);
	gsa->addWidget(notaSala);
	connect(comboSala, &QComboBox::currentIndexChanged, this, [this]() {
		if (llenando)
			return;
		// Al activarla, quienes ya estan al aire siguen ahi, pero solo hasta que salgan de la llamada
		if (comboSala->currentData().toBool())
			for (auto &x : Rotulos::enLlamada())
				if (!sala.espera.count(x.first))
					sala.porAhora.insert(x.first);
		sala.nuevosEsperan = comboSala->currentData().toBool();
		aplicarSala();
	});
	connect(casillaAvisoSala, &QCheckBox::toggled, this, [this](bool v) {
		if (llenando)
			return;
		sala.avisar = v;
		if (!v && avisoSala)
			avisoSala->close();
		aplicarSala();
	});
	connect(botonOlvidar, &QPushButton::clicked, this, [this]() {
		// Se olvidan todos. A quien esta ahora al aire no se le corta, pero si sale tendra que esperar
		for (auto &x : Rotulos::enLlamada())
			if (sala.aprobados.count(x.first))
				sala.porAhora.insert(x.first);
		sala.aprobados.clear();
		aplicarSala();
	});

	// ---- Produccion: quien habla ----
	auto *grupoProd = new QGroupBox(texto("GroupProduction"), config);
	auto *gp = new QVBoxLayout(grupoProd);
	auto *filaBorde = new QWidget(grupoProd);
	auto *fbo = new QHBoxLayout(filaBorde);
	fbo->setContentsMargins(0, 0, 0, 0);
	casillaBorde = new QCheckBox(texto("SpeakBorder"), filaBorde);
	casillaBorde->setToolTip(texto("SpeakBorderTip"));
	botonColor = new QPushButton(texto("SpeakColor"), filaBorde);
	fbo->addWidget(casillaBorde, 1);
	fbo->addWidget(botonColor);

	auto *filaSens = new QWidget(grupoProd);
	auto *fse = new QHBoxLayout(filaSens);
	fse->setContentsMargins(0, 0, 0, 0);
	fse->addWidget(new QLabel(texto("SpeakSens"), filaSens));
	comboSensibilidad = new QComboBox(filaSens);
	comboSensibilidad->setToolTip(texto("SpeakSensTip"));
	comboSensibilidad->addItem(texto("SpeakSensHigh"), -55);
	comboSensibilidad->addItem(texto("SpeakSensNormal"), -45);
	comboSensibilidad->addItem(texto("SpeakSensLow"), -32);
	fse->addWidget(comboSensibilidad, 1);

	auto *filaEspera = new QWidget(grupoProd);
	auto *fes = new QHBoxLayout(filaEspera);
	fes->setContentsMargins(0, 0, 0, 0);
	fes->addWidget(new QLabel(texto("ActiveWait"), filaEspera));
	comboEspera = new QComboBox(filaEspera);
	comboEspera->setToolTip(texto("ActiveWaitTip"));
	comboEspera->addItem(texto("ActiveWaitFast"), 300);
	comboEspera->addItem(texto("ActiveWaitNormal"), 700);
	comboEspera->addItem(texto("ActiveWaitSlow"), 1500);
	fes->addWidget(comboEspera, 1);

	auto *botonActivo = new QPushButton(texto("ActiveAdd"), grupoProd);
	botonActivo->setToolTip(texto("ActiveAddTip"));
	notaActivo = new QLabel(texto("ActiveNote"), grupoProd);
	notaActivo->setWordWrap(true);
	notaActivo->setStyleSheet("color: gray;");

	gp->addWidget(filaBorde);
	gp->addWidget(filaSens);
	gp->addSpacing(8);
	casillaVoces = new QCheckBox(texto("ActiveVoices"), grupoProd);
	casillaVoces->setToolTip(texto("ActiveVoicesTip"));
	gp->addWidget(botonActivo);
	gp->addWidget(casillaVoces);
	gp->addWidget(filaEspera);
	gp->addWidget(notaActivo);

	connect(casillaBorde, &QCheckBox::toggled, this, [this](bool v) {
		if (llenando)
			return;
		bordeGuardado = v;
		aplicarProduccion();
	});
	connect(botonColor, &QPushButton::clicked, this, [this]() {
		QColor c = QColorDialog::getColor(QColor(colorBorde), config, texto("SpeakColor"));
		if (!c.isValid())
			return;
		colorBorde = c.name();
		pintarBotonColor();
		aplicarProduccion();
	});
	connect(comboSensibilidad, &QComboBox::currentIndexChanged, this, [this]() {
		if (llenando)
			return;
		umbralVoz = comboSensibilidad->currentData().toInt();
		aplicarProduccion();
	});
	connect(comboEspera, &QComboBox::currentIndexChanged, this, [this]() {
		if (llenando)
			return;
		esperaActivo = comboEspera->currentData().toInt();
		aplicarProduccion();
	});
	connect(botonActivo, &QPushButton::clicked, this, &BridgeDock::agregarHablanteActivo);

	auto *cerrarConfig = new QPushButton(texto("CloseSettings"), config);
	connect(cerrarConfig, &QPushButton::clicked, config, &QDialog::close);

	// Pestanas (cada una con barra de desplazamiento si no cabe)
	auto *pestanas = new QTabWidget(config);
	auto agregarPestana = [pestanas](QWidget *grupo, const QString &titulo, QWidget *segundo = nullptr) {
		auto *contenido = new QWidget();
		auto *v = new QVBoxLayout(contenido);
		v->addWidget(grupo);
		if (segundo)
			v->addWidget(segundo);
		v->addStretch(1);
		auto *scroll = new QScrollArea();
		scroll->setWidgetResizable(true);
		scroll->setFrameShape(QFrame::NoFrame);
		scroll->setWidget(contenido);
		pestanas->addTab(scroll, titulo);
	};
	agregarPestana(grupoEnvio, texto("TabSend"));
	agregarPestana(grupoRecibo, texto("TabReceive"));
	agregarPestana(grupoSalidas, texto("TabOutputs"));
	agregarPestana(grupoWav, texto("TabRecording"));
	auto *restoProd = new QWidget(config);
	auto *vrp = new QVBoxLayout(restoProd);
	vrp->setContentsMargins(0, 0, 0, 0);
	vrp->addWidget(grupoSala);
	vrp->addWidget(grupoProd);
	agregarPestana(grupoPlantilla, texto("TabProduction"), restoProd);
	agregarPestana(crearPestanaRotulos(), texto("TabLabels"));
	cl->addWidget(pestanas, 1);
	cl->addWidget(cerrarConfig, 0, Qt::AlignRight);

	// Tamano inicial razonable y nunca mas grande que la pantalla
	config->resize(540, 700);

	cargarAjustes();
	casillaSilenciar->blockSignals(true);
	casillaSilenciar->setChecked(silenciarGuardado);
	casillaSilenciar->blockSignals(false);
	casillaAutoOrden->blockSignals(true);
	casillaAutoOrden->setChecked(autoOrdenGuardado);
	casillaAutoOrden->blockSignals(false);
	casillaPistas->blockSignals(true);
	casillaPistas->setChecked(salidas.pistas());
	casillaPistas->blockSignals(false);
	resumenPistas->setVisible(salidas.pistas());
	casillaNdi->blockSignals(true);
	casillaNdi->setChecked(salidas.ndi());
	casillaNdi->blockSignals(false);
	casillaOmt->blockSignals(true);
	casillaOmt->setChecked(salidas.omt());
	casillaOmt->blockSignals(false);
	mostrarEstadoOmt();
	llenando = true;
	for (int i = 0; i < 5; i++) {
		bool usada = false;
		for (int p : salidas.invitados())
			usada |= (p == i + 2);
		casillasPista[i]->setChecked(usada);
	}
	comboPistaPantallas->setCurrentIndex(std::max(0, comboPistaPantallas->findData(salidas.pantallas())));
	casillaWav->setChecked(grabador.estaActivo());
	casillaWavMono->setChecked(grabador.mono());
	casillaWavYo->setChecked(wavIncluirYo);
	casillaWavMono->setEnabled(grabador.estaActivo());
	casillaWavYo->setEnabled(grabador.estaActivo());
	casillaGrabarEspera->setEnabled(grabador.estaActivo());
	casillaGrabarEspera->setChecked(sala.grabar);
	comboSala->setCurrentIndex(sala.nuevosEsperan ? 1 : 0);
	casillaAvisoSala->setChecked(sala.avisar);
	Sala::setEstado(sala);
	comboFormato->setCurrentIndex(std::max(0, comboFormato->findData((int)grabador.formatoActual())));
	comboBitrate->setCurrentIndex(std::max(0, comboBitrate->findData(grabador.bitrate())));
	filaBitrate->setVisible(grabador.formatoActual() == FormatoAudio::MP3);
	casillaBorde->setChecked(bordeGuardado);
	casillaAviso->setChecked(avisoGuardado);
	comboAudio->setCurrentIndex(audioMezcla ? 1 : 0);
	mostrarModoAudio();
	comboPlantilla->setCurrentIndex(std::max(0, comboPlantilla->findData(plantillaGuardada)));
	comboSensibilidad->setCurrentIndex(std::max(0, comboSensibilidad->findData(umbralVoz)));
	comboEspera->setCurrentIndex(std::max(0, comboEspera->findData(esperaActivo)));
	pintarBotonColor();
	llenando = false;
	Rotulos::setConfig(rotulos);
	mostrarRotulos();
	actualizarGrabadorMic();
	llenarCamaras();
	llenarMicrofonos();
	llenarVideo(comboPantalla, pantallaGuardada);
	llenarAudio(comboAudioPantalla, audioPantallaGuardado);
	llenando = true;
	comboModoPantallas->setCurrentIndex(modoPantallasGuardado == "otra" ? 1 : 0);
	llenando = false;
	actualizarBotones();

	// Cada 2 s: si la fuente elegida aparecio, cambio de tamano o se borro, rehacer la captura
	revision = new QTimer(this);
	connect(revision, &QTimer::timeout, this, [this]() {
		capture->revisar();
		aplicarSalidas();
		revisarAudioDoble();
		grabador.revisar(); // quien aparece durante la grabacion tambien queda grabado
	});
	revision->start(2000);

	// Cada 300 ms: OBS solo prepara mi camara mientras Discord la tenga encendida
	actividad = new QTimer(this);
	connect(actividad, &QTimer::timeout, this, [this]() {
		capture->actualizarActividad();
		revisarCompartidas();
		revisarSala();
		salidas.actualizarOmt(); // OMT solo trabaja mientras alguien reciba
	});
	actividad->start(300);

	pintarSilencios();
	signal_handler_connect(obs_get_signal_handler(), "hotkey_bindings_changed", alCambiarAtajos, this);
	obs_frontend_add_event_callback(eventoOBS, this);
}

BridgeDock::~BridgeDock()
{
	quitarAtajos();
	obs_frontend_remove_event_callback(eventoOBS, this);
	olvidarLimpieza();
}

/* ------------------------- Listas de fuentes ------------------------- */

void BridgeDock::llenarCamaras()
{
	llenarVideo(comboCamara, camaraGuardada);
}

// Lista de escenas y fuentes con imagen (para "mi camara" y "mi pantalla")
void BridgeDock::llenarVideo(ComboFuentes *combo, const QString &guardada)
{
	llenando = true;
	QString actual = combo->currentData().toString();
	if (actual.isEmpty())
		actual = guardada;
	combo->clear();
	combo->addItem(texto("None"), QString());

	obs_enum_scenes(
		[](void *p, obs_source_t *s) {
			auto *c = static_cast<ComboFuentes *>(p);
			const char *n = obs_source_get_name(s);
			if (n && *n)
				c->addItem(QString::fromUtf8(obs_module_text("ScenePrefix")) + QString::fromUtf8(n),
					   QString::fromUtf8(n));
			return true;
		},
		combo);
	obs_enum_sources(
		[](void *p, obs_source_t *s) {
			auto *c = static_cast<ComboFuentes *>(p);
			const char *n = obs_source_get_name(s);
			uint32_t f = obs_source_get_output_flags(s);
			if (n && *n && (f & OBS_SOURCE_VIDEO) && !esFuentePropia(n))
				c->addItem(QString::fromUtf8(n), QString::fromUtf8(n));
			return true;
		},
		combo);

	int i = combo->findData(actual);
	if (i < 0 && !actual.isEmpty()) {
		// La elegida no existe (todavia): mostrarla igual para no perderla
		combo->addItem(actual + " (?)", actual);
		i = combo->count() - 1;
	}
	combo->setCurrentIndex(i < 0 ? 0 : i);
	llenando = false;
}

void BridgeDock::llenarMicrofonos()
{
	llenarAudio(comboMic, micGuardado);
}

// Lista de fuentes con audio (para "mi microfono" y "audio de mi pantalla")
void BridgeDock::llenarAudio(ComboFuentes *combo, const QString &guardada)
{
	llenando = true;
	QString actual = combo->currentData().toString();
	if (actual.isEmpty())
		actual = guardada;
	combo->clear();
	combo->addItem(texto("None"), QString());

	obs_enum_sources(
		[](void *p, obs_source_t *s) {
			auto *c = static_cast<ComboFuentes *>(p);
			const char *n = obs_source_get_name(s);
			uint32_t f = obs_source_get_output_flags(s);
			if (n && *n && (f & OBS_SOURCE_AUDIO) && !esFuentePropia(n))
				c->addItem(QString::fromUtf8(n), QString::fromUtf8(n));
			return true;
		},
		combo);

	int i = combo->findData(actual);
	if (i < 0 && !actual.isEmpty()) {
		combo->addItem(actual + " (?)", actual);
		i = combo->count() - 1;
	}
	combo->setCurrentIndex(i < 0 ? 0 : i);
	llenando = false;
}

void BridgeDock::elegirCamara()
{
	if (llenando)
		return;
	camaraGuardada = comboCamara->currentData().toString();
	capture->setCamara(camaraGuardada.toStdString());
	guardarAjustes();
}

void BridgeDock::elegirPantalla()
{
	if (llenando)
		return;
	pantallaGuardada = comboPantalla->currentData().toString();
	capture->setPantalla(pantallaGuardada.toStdString());
	guardarAjustes();
}

void BridgeDock::elegirAudioPantalla()
{
	if (llenando)
		return;
	audioPantallaGuardado = comboAudioPantalla->currentData().toString();
	capture->setAudioPantalla(audioPantallaGuardado.toStdString());
	guardarAjustes();
}

void BridgeDock::elegirMicrofono()
{
	if (llenando)
		return;
	micGuardado = comboMic->currentData().toString();
	capture->setMicrofono(micGuardado.toStdString());
	actualizarGrabadorMic();
	guardarAjustes();
}

/* ------------------------- Ajustes guardados ------------------------- */

void BridgeDock::cargarAjustes()
{
	char *ruta = obs_module_config_path("ajustes.json");
	obs_data_t *d = ruta ? obs_data_create_from_json_file_safe(ruta, "bak") : nullptr;
	bfree(ruta);
	if (d) {
		camaraGuardada = QString::fromUtf8(obs_data_get_string(d, "camara"));
		micGuardado = QString::fromUtf8(obs_data_get_string(d, "microfono"));
		silenciarGuardado = obs_data_get_bool(d, "silenciar_ventana");
		primeraVezVista = obs_data_get_int(d, "primera_vez") >= 1;
		// Ajustes de una version anterior: ya conoce el panel, no abrirselo
		panelMostrado = !obs_data_has_user_value(d, "panel_mostrado") || obs_data_get_bool(d, "panel_mostrado");
		pantallaGuardada = QString::fromUtf8(obs_data_get_string(d, "pantalla"));
		audioPantallaGuardado = QString::fromUtf8(obs_data_get_string(d, "audio_pantalla"));
		if (strcmp(obs_data_get_string(d, "modo_pantallas"), "otra") == 0)
			modoPantallasGuardado = "otra";
		if (obs_data_has_user_value(d, "auto_orden"))
			autoOrdenGuardado = obs_data_get_bool(d, "auto_orden");
		audioMezcla = obs_data_get_bool(d, "audio_mezcla");
		for (auto &x : {std::make_pair(atajoMiVoz, "atajo_mi_voz"), std::make_pair(atajoLlamada, "atajo_llamada")}) {
			obs_data_array_t *teclas = obs_data_get_array(d, x.second);
			if (teclas)
				obs_hotkey_load(x.first, teclas);
			obs_data_array_release(teclas);
		}
		sala.nuevosEsperan = obs_data_get_bool(d, "sala_nuevos_esperan");
		sala.grabar = obs_data_get_bool(d, "sala_grabar");
		if (obs_data_has_user_value(d, "sala_avisar"))
			sala.avisar = obs_data_get_bool(d, "sala_avisar");
		if (obs_data_t *ap = obs_data_get_obj(d, "sala_aprobados")) {
			for (obs_data_item_t *it = obs_data_first(ap); it; obs_data_item_next(&it))
				sala.aprobados[obs_data_item_get_name(it)] = obs_data_item_get_string(it);
			obs_data_release(ap);
		}
		if (obs_data_has_user_value(d, "aviso_pantalla"))
			avisoGuardado = obs_data_get_bool(d, "aviso_pantalla");
		if (obs_data_has_user_value(d, "borde_habla"))
			bordeGuardado = obs_data_get_bool(d, "borde_habla");
		QColor color(QString::fromUtf8(obs_data_get_string(d, "color_habla")));
		if (color.isValid())
			colorBorde = color.name();
		QString plantilla = QString::fromUtf8(obs_data_get_string(d, "plantilla"));
		if (plantilla == "hablante" || plantilla == "lateral")
			plantillaGuardada = plantilla;
		plantillaPendiente = obs_data_get_bool(d, "plantilla_pendiente");
		if (obs_data_has_user_value(d, "umbral_voz"))
			umbralVoz = (int)obs_data_get_int(d, "umbral_voz");
		if (obs_data_has_user_value(d, "espera_activo"))
			esperaActivo = (int)obs_data_get_int(d, "espera_activo");
		salidas.setPistas(obs_data_get_bool(d, "pistas_por_persona"));
		salidas.setNdi(obs_data_get_bool(d, "ndi_por_persona"));
		salidas.setOmt(obs_data_get_bool(d, "omt_por_persona"));
		salidas.cargar(d);
		Rotulos::cargar(d, rotulos);
		grabador.setActivo(obs_data_get_bool(d, "wav_por_persona"));
		if (obs_data_has_user_value(d, "wav_mono"))
			grabador.setMonoInvitados(obs_data_get_bool(d, "wav_mono"));
		if (obs_data_has_user_value(d, "wav_incluir_yo"))
			wavIncluirYo = obs_data_get_bool(d, "wav_incluir_yo");
		if (obs_data_has_user_value(d, "grab_formato"))
			grabador.setFormato((FormatoAudio)obs_data_get_int(d, "grab_formato"));
		if (obs_data_has_user_value(d, "grab_bitrate_mp3"))
			grabador.setBitrateMp3((int)obs_data_get_int(d, "grab_bitrate_mp3"));
		obs_data_release(d);
	}
}

void BridgeDock::guardarAjustes()
{
	if (cerrando)
		return; // ya se guardo al cerrar; los atajos ya no existen y se perderian
	char *dir = obs_module_config_path("");
	if (dir) {
		os_mkdirs(dir);
		bfree(dir);
	}
	char *ruta = obs_module_config_path("ajustes.json");
	if (!ruta)
		return;
	obs_data_t *d = obs_data_create();
	obs_data_set_string(d, "camara", camaraGuardada.toUtf8().constData());
	obs_data_set_string(d, "microfono", micGuardado.toUtf8().constData());
	obs_data_set_bool(d, "silenciar_ventana", silenciarGuardado);
	obs_data_set_int(d, "primera_vez", primeraVezVista ? 1 : 0);
	obs_data_set_bool(d, "panel_mostrado", panelMostrado);
	obs_data_set_string(d, "pantalla", pantallaGuardada.toUtf8().constData());
	obs_data_set_string(d, "audio_pantalla", audioPantallaGuardado.toUtf8().constData());
	obs_data_set_string(d, "modo_pantallas", modoPantallasGuardado.toUtf8().constData());
	obs_data_set_bool(d, "auto_orden", autoOrdenGuardado);
	obs_data_set_bool(d, "audio_mezcla", audioMezcla);
	for (auto &x : {std::make_pair(atajoMiVoz, "atajo_mi_voz"), std::make_pair(atajoLlamada, "atajo_llamada")}) {
		obs_data_array_t *teclas = obs_hotkey_save(x.first);
		if (teclas)
			obs_data_set_array(d, x.second, teclas);
		obs_data_array_release(teclas);
	}
	obs_data_set_bool(d, "sala_nuevos_esperan", sala.nuevosEsperan);
	obs_data_set_bool(d, "sala_grabar", sala.grabar);
	obs_data_set_bool(d, "sala_avisar", sala.avisar);
	obs_data_t *aprobados = obs_data_create();
	for (auto &x : sala.aprobados)
		obs_data_set_string(aprobados, x.first.c_str(), x.second.c_str());
	obs_data_set_obj(d, "sala_aprobados", aprobados);
	obs_data_release(aprobados);
	obs_data_set_bool(d, "aviso_pantalla", avisoGuardado);
	obs_data_set_bool(d, "borde_habla", bordeGuardado);
	obs_data_set_string(d, "color_habla", colorBorde.toUtf8().constData());
	obs_data_set_string(d, "plantilla", plantillaGuardada.toUtf8().constData());
	obs_data_set_bool(d, "plantilla_pendiente", plantillaPendiente);
	obs_data_set_int(d, "umbral_voz", umbralVoz);
	obs_data_set_int(d, "espera_activo", esperaActivo);
	obs_data_set_bool(d, "pistas_por_persona", salidas.pistas());
	obs_data_set_bool(d, "ndi_por_persona", salidas.ndi());
	obs_data_set_bool(d, "omt_por_persona", salidas.omt());
	salidas.guardar(d);
	Rotulos::guardar(d, rotulos);
	obs_data_set_bool(d, "wav_por_persona", grabador.estaActivo());
	obs_data_set_bool(d, "wav_mono", grabador.mono());
	obs_data_set_bool(d, "wav_incluir_yo", wavIncluirYo);
	obs_data_set_int(d, "grab_formato", (int)grabador.formatoActual());
	obs_data_set_int(d, "grab_bitrate_mp3", grabador.bitrate());
	obs_data_save_json_safe(d, ruta, "tmp", "bak");
	obs_data_release(d);
	bfree(ruta);
}

// Al terminar de cargar OBS (o cambiar de coleccion de escenas) las fuentes ya existen
void BridgeDock::aplicarAjustes()
{
	llenarCamaras();
	llenarMicrofonos();
	capture->setCamara(camaraGuardada.toStdString());
	capture->setMicrofono(micGuardado.toStdString());
	llenarVideo(comboPantalla, pantallaGuardada);
	capture->setPantalla(pantallaGuardada.toStdString());
	llenarAudio(comboAudioPantalla, audioPantallaGuardado);
	capture->setAudioPantalla(audioPantallaGuardado.toStdString());
}

/* ------------------------- Ventana de Discord ------------------------- */

void BridgeDock::actualizarBotones()
{
	botonAbrir->setText(ventana ? texto("ShowDiscord") : texto("OpenDiscord"));
	botonCerrar->setEnabled(!ventana.isNull());
}

// OBS esta capturando la salida predeterminada del equipo ("Audio del escritorio"), donde tambien suena Discord
static bool capturaEscritorio()
{
	bool hay = false;
	obs_enum_sources(
		[](void *p, obs_source_t *s) {
			const char *id = obs_source_get_unversioned_id(s);
			if (!id || (strcmp(id, "wasapi_output_capture") != 0 && strcmp(id, "pulse_output_capture") != 0))
				return true;
			if (!obs_source_active(s) || obs_source_muted(s) || !obs_source_get_audio_mixers(s))
				return true;
			obs_data_t *a = obs_source_get_settings(s);
			const char *equipo = obs_data_get_string(a, "device_id");
			// Con otro equipo elegido a mano no se sabe si es el mismo de Discord: no molestar
			if (!*equipo || strcmp(equipo, "default") == 0)
				*static_cast<bool *>(p) = true;
			obs_data_release(a);
			return !*static_cast<bool *>(p);
		},
		&hay);
	return hay;
}

void BridgeDock::revisarAudioDoble()
{
	bool ver = ventana && !silenciarGuardado && !llamadaCallada && capturaEscritorio();
	if (avisoDoble->isVisibleTo(this) != ver)
		avisoDoble->setVisible(ver);
}

// Al abrir, OBS puede volver a colocar sus paneles cuando ya aviso que termino de cargar, y esconde los que
// no conoce. Por eso se vigila unos segundos; si lo cierra el usuario (llega un "Close"), se respeta.
void BridgeDock::mostrarPanelNuevo()
{
	if (panelMostrado)
		return;
	QWidget *w = parentWidget();
	while (w && !qobject_cast<QDockWidget *>(w))
		w = w->parentWidget();
	if (!w)
		return;
	panelMostrado = true;
	guardarAjustes();
	panelNuevo = w;
	w->installEventFilter(this);
	auto *vigia = new QTimer(this);
	connect(vigia, &QTimer::timeout, this, [this, vigia, vueltas = 0]() mutable {
		if (panelNuevo && panelNuevo->isHidden()) {
			panelNuevo->show();
			panelNuevo->raise();
		}
		if (!panelNuevo || ++vueltas >= 40) { // 10 segundos
			if (panelNuevo)
				panelNuevo->removeEventFilter(this);
			panelNuevo = nullptr;
			vigia->deleteLater();
		}
	});
	vigia->start(250);
}

bool BridgeDock::eventFilter(QObject *obj, QEvent *e)
{
	if (e->type() == QEvent::Close && obj == panelNuevo) {
		obj->removeEventFilter(this);
		panelNuevo = nullptr;
	}
	return QWidget::eventFilter(obj, e);
}

// Antes de abrir Discord por primera vez: que hace el plugin y por donde oir la llamada
bool BridgeDock::mostrarPrimeraVez()
{
	QDialog d(this);
	d.setWindowTitle("GuestBridge");
	auto *v = new QVBoxLayout(&d);
	v->setSpacing(10);
	auto agregar = [&](const char *clave, const char *estilo, int margen = 0) {
		auto *l = new QLabel(texto(clave), &d);
		l->setWordWrap(true);
		l->setStyleSheet(estilo);
		l->setContentsMargins(margen, 0, 0, 0);
		v->addWidget(l);
	};
	agregar("FirstTermsTitle", "font-weight: bold;");
	agregar("FirstTerms", "");
	v->addSpacing(8);
	agregar("FirstAudioTitle", "font-weight: bold;");
	auto *porEquipo = new QRadioButton(texto("FirstAudioSystem"), &d);
	auto *porObs = new QRadioButton(texto("FirstAudioObs"), &d);
	(silenciarGuardado ? porObs : porEquipo)->setChecked(true);
	v->addWidget(porEquipo);
	if (capturaEscritorio())
		agregar("FirstAudioSystemNow", "color: #e0a030;", 24);
	else
		agregar("FirstAudioSystemNote", "color: gray;", 24);
	v->addWidget(porObs);
	agregar("FirstAudioObsNote", "color: gray;", 24);
	v->addSpacing(8);
	agregar("FirstChange", "color: gray;");
	auto *fila = new QHBoxLayout();
	auto *cancelar = new QPushButton(texto("FirstCancel"), &d);
	auto *seguir = new QPushButton(texto("FirstAccept"), &d);
	seguir->setDefault(true);
	fila->addStretch(1);
	fila->addWidget(cancelar);
	fila->addWidget(seguir);
	v->addLayout(fila);
	connect(cancelar, &QPushButton::clicked, &d, &QDialog::reject);
	connect(seguir, &QPushButton::clicked, &d, &QDialog::accept);
	d.setMinimumWidth(500);
	if (d.exec() != QDialog::Accepted)
		return false;
	primeraVezVista = true;
	casillaSilenciar->setChecked(porObs->isChecked()); // tambien guarda si cambio
	guardarAjustes();
	return true;
}

void BridgeDock::abrirDiscord()
{
	if (ventana) {
		// Ya esta abierta (quiza minimizada): traerla al frente
		ventana->mostrar();
		return;
	}
	if (!primeraVezVista && !mostrarPrimeraVez())
		return;

	// Ventana independiente (sin "dueño"): asi no salta encima de OBS cada vez que se hace clic
	// en OBS y tiene su propio boton en la barra de tareas.
	auto *main = static_cast<QWidget *>(obs_frontend_get_main_window());
	ventana = new DiscordWindow(nullptr);
	ventana->setSilenciar(silenciarGuardado || llamadaCallada);
	ventana->setModoPantallas(modoPantallasGuardado.toStdString());
	ventana->setAutoOrden(autoOrdenGuardado);
	ventana->setProduccion(produccionJson());
	plantillaPendiente = false; // ya va en el guion de esta ventana
	guardarAjustes();
	if (main)
		ventana->setWindowIcon(main->windowIcon());
	connect(ventana, &DiscordWindow::estadoCambiado, estado, &QLabel::setText);
	connect(ventana, &QObject::destroyed, this, [this]() {
		estado->setText(texto("StatusClosed"));
		actualizarBotones();
	});
	// La ventana se muestra sola cuando el navegador interno esta listo
	ventana->iniciar();
	actualizarBotones();
}

void BridgeDock::cerrarDiscord()
{
	if (!ventana)
		return;

	auto r = QMessageBox::question(this, texto("CloseDiscord"), texto("CloseConfirm"),
				       QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
	if (r != QMessageBox::Yes)
		return;

	ventana->cerrarDeVerdad();
}

void BridgeDock::leerPistasElegidas()
{
	std::vector<int> lista;
	for (int i = 0; i < 5; i++)
		if (casillasPista[i]->isChecked())
			lista.push_back(i + 2);
	salidas.cambiarPistas(lista, comboPistaPantallas->currentData().toInt());
	aplicarSalidas();
	guardarAjustes();
}

void BridgeDock::actualizarGrabadorMic()
{
	grabador.setMiMicrofono(wavIncluirYo ? micGuardado.toStdString() : std::string());
}

// Pistas de audio y NDI por persona (cada 2 s y al cambiar las casillas)
void BridgeDock::aplicarSalidas()
{
	Sala::sincronizar();
	if (salidas.aplicar())
		guardarAjustes(); // se asigno una pista nueva: recordarla
	aplicarModoAudio(audioMezcla);
	// Despues de "Limpiar", cuando hay alguien en la llamada vuelve "Hablante activo" a las otras escenas
	if (os_gettime_ns() - limpiezaEn > 2000000000ULL && !Rotulos::enLlamada().empty())
		mostrarHablantes(false);
	Rotulos::sincronizar(); // despues de las salidas: el orden depende del filtro NDI
	if (resumenPistas)
		resumenPistas->setText(QString::fromUtf8(salidas.resumen().c_str()));
	mostrarEstadoOmt();
}

// Texto bajo la casilla de OMT: que falta, o quien esta siendo recibido
void BridgeDock::mostrarEstadoOmt()
{
	if (!notaOmt)
		return;
	QString t;
	bool aviso = true;
	if (!casillaOmt->isEnabled())
		t = texto("OmtMissing");
	else if (salidas.omt() && salidas.omtConError())
		t = texto("OmtError");
	else {
		aviso = false;
		std::string r = salidas.omt() ? salidas.resumenOmt() : std::string();
		t = r.empty() ? texto("OmtNote") : QString::fromUtf8(r.c_str());
	}
	if (notaOmt->text() == t)
		return;
	notaOmt->setStyleSheet(aviso ? "color: #e0a030;" : "color: gray;");
	notaOmt->setText(t);
}

/* ------------------------- Aviso de pantalla compartida ------------------------- */

// Alguien empezo a compartir y todavia no se esta viendo: avisar una vez. El usuario decide si la abre.
void BridgeDock::revisarCompartidas()
{
	std::vector<Rotulos::Compartida> lista;
	if (!Rotulos::compartiendo(lista)) {
		if (!ventana)
			avisadas.clear();
		return;
	}
	std::set<std::string> siguen;
	QStringList nuevas;
	bool quedaSinVer = false;
	for (auto &c : lista) {
		siguen.insert(c.id);
		if (Sala::enEspera(c.id))
			continue; // su pantalla tampoco sale
		if (!c.viendo)
			quedaSinVer = true;
		if (avisadas.insert(c.id).second && !c.viendo)
			nuevas << (c.nombre.empty() ? texto("ShareSomeone") : QString::fromStdString(c.nombre));
	}
	for (auto it = avisadas.begin(); it != avisadas.end();)
		it = siguen.count(*it) ? std::next(it) : avisadas.erase(it);
	if (!quedaSinVer && aviso)
		aviso->close(); // ya la abrio, o dejo de compartir
	if (avisoGuardado && !nuevas.isEmpty())
		mostrarAviso(aviso, texto("ShareTitle").arg(nuevas.join(", ")), texto("ShareText"), texto("ShareGo"),
			     [this]() {
				     if (ventana)
					     ventana->mostrar();
			     });
}

void BridgeDock::mostrarAviso(QPointer<QWidget> &cual, const QString &titulo, const QString &detalle,
			      const QString &boton, std::function<void()> accion)
{
	if (cual)
		cual->close();
	// Ventanita propia en la esquina: no roba el foco ni depende de las notificaciones de Windows
	auto *w = new QFrame(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
					      Qt::WindowDoesNotAcceptFocus);
	cual = w;
	w->setAttribute(Qt::WA_DeleteOnClose);
	w->setAttribute(Qt::WA_ShowWithoutActivating);
	w->setObjectName("dbridgeAviso");
	w->setStyleSheet("#dbridgeAviso { background: #2b2d31; border: 2px solid #23a55a; }"
			 "QLabel { color: #f2f3f5; }");
	auto *v = new QVBoxLayout(w);
	auto *t = new QLabel("<b>" + titulo.toHtmlEscaped() + "</b><br>" + detalle, w);
	t->setWordWrap(true);
	t->setMinimumWidth(300);
	auto *fila = new QHBoxLayout();
	auto *ir = new QPushButton(boton, w);
	auto *cerrar = new QPushButton(texto("CloseSettings"), w);
	fila->addWidget(ir, 1);
	fila->addWidget(cerrar);
	v->addWidget(t);
	v->addLayout(fila);
	connect(cerrar, &QPushButton::clicked, w, &QWidget::close);
	connect(ir, &QPushButton::clicked, w, [w, accion]() {
		accion();
		w->close();
	});
	QTimer::singleShot(20000, w, &QWidget::close);
	w->adjustSize();
	auto *main = static_cast<QWidget *>(obs_frontend_get_main_window());
	if (QScreen *s = main ? main->screen() : screen()) {
		QRect z = s->availableGeometry();
		int y = z.bottom() - w->height() - 16;
		// Si ya hay otro aviso, ponerse encima
		for (QWidget *otro : {aviso.data(), avisoSala.data()})
			if (otro && otro != w && otro->isVisible())
				y = std::min(y, otro->y() - w->height() - 10);
		w->move(z.right() - w->width() - 16, y);
	}
	w->show();
}

/* ------------------------- Silencios rapidos ------------------------- */

// Discord deja de oirme; mi fuente en OBS (transmision y grabacion) sigue igual
void BridgeDock::callarMiVoz(bool v)
{
	miVozCallada = v;
	capture->setMicrofonoCallado(v);
	pintarSilencios();
}

// Dejo de oir a todos los de la llamada, y tampoco salen por OBS. En Discord ellos no notan nada
void BridgeDock::callarLlamada(bool v)
{
	llamadaCallada = v;
	if (ventana)
		ventana->setSilenciar(silenciarGuardado || v);
	aplicarProduccion();
	pintarSilencios();
}

void BridgeDock::pintarSilencios()
{
	if (!panelSala)
		return;
	const QString rojo = "background-color: #c0392b; color: white;";
	botonMiVoz->setText(texto(miVozCallada ? "MuteMeOn" : "MuteMeOff"));
	botonMiVoz->setStyleSheet(miVozCallada ? rojo : QString());
	botonLlamada->setText(texto(llamadaCallada ? "MuteCallOn" : "MuteCallOff"));
	botonLlamada->setStyleSheet(llamadaCallada ? rojo : QString());
	revisarSala(true); // el boton "Invitados" del panel principal recuerda que hay algo en silencio
}

void BridgeDock::quitarAtajos()
{
	if (cerrando)
		return;
	guardarAjustes();
	cerrando = true;
	signal_handler_disconnect(obs_get_signal_handler(), "hotkey_bindings_changed", alCambiarAtajos, this);
	obs_hotkey_unregister(atajoMiVoz);
	obs_hotkey_unregister(atajoLlamada);
	atajoMiVoz = atajoLlamada = OBS_INVALID_HOTKEY_ID;
}

void BridgeDock::alCambiarAtajos(void *data, calldata_t *)
{
	auto *d = static_cast<BridgeDock *>(data);
	QMetaObject::invokeMethod(d, [d]() { d->esperaAtajos->start(500); }, Qt::QueuedConnection);
}

/* ------------------------- Sala de espera ------------------------- */

// Abre el panel de invitados (OBS lo agrega cerrado la primera vez)
void BridgeDock::mostrarInvitados()
{
	QWidget *w = panelSala;
	while (w && !qobject_cast<QDockWidget *>(w))
		w = w->parentWidget();
	if (!w)
		w = panelSala;
	if (!w)
		return;
	w->show();
	w->raise();
	if (w->isWindow())
		w->activateWindow();
}

void BridgeDock::aplicarSala()
{
	Sala::setEstado(sala);
	aplicarProduccion(); // la pagina de quien pasa a espera queda en blanco al instante
	aplicarSalidas();    // ocultar o mostrar, silencio, pistas, NDI y OMT
	revisarSala(true);
}

void BridgeDock::ponerAlAire(const std::vector<std::pair<std::string, std::string>> &quienes, bool alAire)
{
	for (auto &x : quienes) {
		if (alAire) {
			sala.espera.erase(x.first);
			sala.porAhora.erase(x.first);
			sala.aprobados[x.first] = x.second;
		} else {
			sala.aprobados.erase(x.first);
			sala.porAhora.erase(x.first);
			sala.espera.insert(x.first);
			avisadosSala.insert(x.first); // lo puso en espera el usuario: no avisar
		}
	}
	aplicarSala();
}

// Lista del panel y aviso de quienes llegaron a la sala de espera
void BridgeDock::revisarSala(bool forzar)
{
	auto gente = Rotulos::enLlamada();
	std::vector<bool> espera;
	std::vector<std::pair<std::string, std::string>> esperando;
	QStringList nuevos;
	std::set<std::string> presentes;
	for (auto &x : gente) {
		bool e = Sala::enEspera(x.first);
		espera.push_back(e);
		presentes.insert(x.first);
		if (!e) {
			avisadosSala.erase(x.first);
			continue;
		}
		esperando.push_back(x);
		// Esperar a tener el nombre para avisar
		if (!x.second.empty() && avisadosSala.insert(x.first).second)
			nuevos << QString::fromStdString(x.second);
	}
	for (auto it = avisadosSala.begin(); it != avisadosSala.end();)
		it = presentes.count(*it) ? std::next(it) : avisadosSala.erase(it);
	if (esperando.empty() && avisoSala)
		avisoSala->close();
	// Quien estaba al aire "por ahora" y salio de la llamada: la proxima vez espera
	bool salioAlguien = false;
	for (auto it = sala.porAhora.begin(); it != sala.porAhora.end();) {
		if (presentes.count(*it)) {
			++it;
		} else {
			it = sala.porAhora.erase(it);
			salioAlguien = true;
		}
	}
	if (salioAlguien) {
		Sala::setEstado(sala);
		aplicarProduccion();
		aplicarSalidas();
	}
	if (!panelSala)
		return; // OBS se esta cerrando
	if (sala.avisar && !nuevos.isEmpty())
		mostrarAviso(avisoSala, texto("RoomArrived").arg(nuevos.join(", ")), texto("RoomArrivedText"),
			     texto(nuevos.size() > 1 ? "RoomLetAll" : "RoomLet"), [this, esperando]() {
				     std::vector<std::pair<std::string, std::string>> siguen;
				     for (auto &x : esperando)
					     if (Sala::enEspera(x.first))
						     siguen.push_back(x);
				     ponerAlAire(siguen, true);
			     });

	botonOlvidar->setText(texto("RoomForget").arg(sala.aprobados.size()));
	botonOlvidar->setEnabled(!sala.aprobados.empty());
	if (panelSala) {
		botonOlvidarPanel->setText(botonOlvidar->text());
		botonOlvidarPanel->setVisible(sala.nuevosEsperan && !sala.aprobados.empty());
	}
	if (!forzar && gente == gentePintada && espera == esperaPintada)
		return;
	bool cambioGente = gente != gentePintada;
	gentePintada = gente;
	esperaPintada = espera;
	if (cambioGente)
		QTimer::singleShot(0, this, [this]() { aplicarSalidas(); }); // quien llega: ocultarlo ya
	while (QLayoutItem *i = filasSala->takeAt(0)) {
		if (i->widget()) {
			i->widget()->hide();
			i->widget()->deleteLater(); // puede ser la fila del boton recien pulsado
		}
		delete i;
	}
	for (size_t i = 0; i < gente.size(); i++) {
		auto quien = gente[i];
		bool e = espera[i];
		auto *fila = new QWidget(zonaSala->widget());
		auto *h = new QHBoxLayout(fila);
		h->setContentsMargins(0, 0, 0, 0);
		QString nombre = quien.second.empty() ? texto("ShareSomeone") : QString::fromStdString(quien.second);
		auto *l = new QLabel(nombre.toHtmlEscaped(), fila);
		l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		l->setToolTip(nombre);
		auto *b = new QPushButton(texto(e ? "RoomWaiting" : "RoomOnAir"), fila);
		b->setToolTip(texto(e ? "RoomWaitingTip" : "RoomOnAirTip"));
		b->setStyleSheet(e ? "background-color: #8a5a14; color: white;" : "background-color: #23a55a; color: white;");
		b->setMinimumWidth(90);
		connect(b, &QPushButton::clicked, this, [this, quien, e]() { ponerAlAire({quien}, e); });
		h->addWidget(l, 1);
		h->addWidget(b);
		filasSala->addWidget(fila);
	}
	filasSala->addStretch(1);
	zonaSala->setVisible(!gente.empty());
	vacioSala->setVisible(gente.empty());
	QString t = texto("RoomButton");
	if (!gente.empty())
		t += QString(" (%1)").arg(gente.size());
	if (!esperando.empty())
		t += " " + texto("RoomButtonWaiting").arg(esperando.size());
	if (miVozCallada || llamadaCallada)
		t += " \xF0\x9F\x94\x87";
	botonInvitados->setText(t);
}

/* ------------------------- Rotulos ------------------------- */

static void pintarMuestra(QPushButton *boton, uint32_t argb)
{
	QColor c = QColor::fromRgba(argb);
	c.setAlpha(255);
	boton->setStyleSheet(QString("background-color: %1; color: %2;")
				     .arg(c.name(), c.lightness() > 140 ? "black" : "white"));
}

QWidget *BridgeDock::crearPestanaRotulos()
{
	auto *todo = new QWidget(config);
	auto *v = new QVBoxLayout(todo);
	v->setContentsMargins(0, 0, 0, 0);

	// ---- General ----
	auto *general = new QGroupBox(texto("GroupLabels"), todo);
	auto *g = new QFormLayout(general);
	casillaRotuloInvitados = new QCheckBox(texto("LabelsGuests"), general);
	casillaRotuloHablante = new QCheckBox(texto("LabelsActive"), general);
	casillaRotuloPantallas = new QCheckBox(texto("LabelsScreens"), general);
	casillaRotuloBridge = new QCheckBox(texto("LabelsBridge"), general);
	casillaRotuloOtras = new QCheckBox(texto("LabelsOther"), general);
	casillaRotuloOtras->setToolTip(texto("LabelsOtherTip"));
	comboRotuloModo = new QComboBox(general);
	comboRotuloModo->addItem(texto("LabelsFixed"), false);
	comboRotuloModo->addItem(texto("LabelsAnimated"), true);
	comboRotuloModo->setToolTip(texto("LabelsAnimatedTip"));
	comboRotuloSeg = new QComboBox(general);
	for (int s : {3, 5, 8, 12})
		comboRotuloSeg->addItem(texto("Seconds").arg(s), s);
	casillaRotuloNdi = new QCheckBox(texto("LabelsNdi"), general);
	casillaRotuloOmt = new QCheckBox(texto("LabelsOmt"), general);
	auto *columnas = new QHBoxLayout();
	auto *quien = new QVBoxLayout(), *donde = new QVBoxLayout();
	quien->addWidget(new QLabel("<b>" + texto("LabelsWho") + "</b>", general));
	for (QCheckBox *c : {casillaRotuloInvitados, casillaRotuloHablante, casillaRotuloPantallas})
		quien->addWidget(c);
	quien->addStretch(1);
	donde->addWidget(new QLabel("<b>" + texto("LabelsWhere") + "</b>", general));
	for (QCheckBox *c : {casillaRotuloBridge, casillaRotuloOtras, casillaRotuloNdi, casillaRotuloOmt})
		donde->addWidget(c);
	columnas->addLayout(quien, 1);
	columnas->addLayout(donde, 1);
	g->addRow(columnas);
	g->addRow(texto("LabelsWhen"), comboRotuloModo);
	g->addRow(texto("LabelsTime"), comboRotuloSeg);

	// ---- Estilo del texto ----
	auto *estilo = new QGroupBox(texto("GroupLabelStyle"), todo);
	auto *e = new QHBoxLayout(estilo);
	auto *fe = new QFormLayout();
	comboRotuloLetra = new QFontComboBox(estilo);
	// Posicion: cuadro de 3x3
	auto *cuadro = new QWidget(estilo);
	auto *gq = new QGridLayout(cuadro);
	gq->setSpacing(2);
	gq->setContentsMargins(0, 0, 0, 0);
	posiciones = new QButtonGroup(this);
	posiciones->setExclusive(true);
	const char *flechas[9] = {"\xE2\x86\x96", "\xE2\x86\x91", "\xE2\x86\x97", "\xE2\x86\x90", "\xE2\x80\xA2",
				  "\xE2\x86\x92", "\xE2\x86\x99", "\xE2\x86\x93", "\xE2\x86\x98"};
	for (int i = 0; i < 9; i++) {
		auto *b = new QPushButton(QString::fromUtf8(flechas[i]), cuadro);
		b->setCheckable(true);
		b->setFixedSize(34, 28);
		b->setStyleSheet("QPushButton { padding: 0; } QPushButton:checked { background-color: #23a55a; color: white; }");
		posiciones->addButton(b, i);
		gq->addWidget(b, i / 3, i % 3);
	}
	botonRotuloFondo = new QPushButton(texto("LabelsBack"), estilo);
	botonRotuloTexto = new QPushButton(texto("LabelsText"), estilo);
	comboRotuloTam = new QComboBox(estilo);
	comboRotuloTam->addItem(texto("LabelsSmall"), 42);
	comboRotuloTam->addItem(texto("LabelsMedium"), 55);
	comboRotuloTam->addItem(texto("LabelsLarge"), 72);
	auto *colores = new QHBoxLayout();
	colores->addWidget(botonRotuloFondo);
	colores->addWidget(botonRotuloTexto);
	fe->addRow(texto("LabelsFont"), comboRotuloLetra);
	fe->addRow(texto("LabelsSize"), comboRotuloTam);
	fe->addRow(colores);
	auto *ladoPos = new QVBoxLayout();
	ladoPos->addWidget(new QLabel(texto("LabelsPosition"), estilo), 0, Qt::AlignHCenter);
	ladoPos->addWidget(cuadro, 0, Qt::AlignHCenter);
	ladoPos->addStretch(1);
	e->addLayout(fe, 1);
	e->addLayout(ladoPos);

	// ---- Por persona ----
	auto *persona = new QGroupBox(texto("GroupLabelPerson"), todo);
	auto *p = new QVBoxLayout(persona);
	comboRotuloPersona = new ComboFuentes(persona);
	comboRotuloPersona->alAbrir = [this]() { llenarPersonasRotulo(); };
	comboRotuloTipo = new QComboBox(persona);
	comboRotuloTipo->addItem(texto("LabelTypeText"), false);
	comboRotuloTipo->addItem(texto("LabelTypeSource"), true);
	filaRotuloTexto = new QWidget(persona);
	auto *ft = new QFormLayout(filaRotuloTexto);
	ft->setContentsMargins(0, 0, 0, 0);
	editoTitulo = new QLineEdit(filaRotuloTexto);
	editoLinea2 = new QLineEdit(filaRotuloTexto);
	editoLinea2->setPlaceholderText(texto("LabelLine2Hint"));
	ft->addRow(texto("LabelName"), editoTitulo);
	ft->addRow(texto("LabelLine2"), editoLinea2);
	filaRotuloFuente = new QWidget(persona);
	auto *ff = new QVBoxLayout(filaRotuloFuente);
	ff->setContentsMargins(0, 0, 0, 0);
	comboRotuloFuente = new ComboFuentes(filaRotuloFuente);
	comboRotuloFuente->alAbrir = [this]() { llenarFuentesRotulo(comboRotuloFuente->currentData().toString()); };
	auto *notaFuente = new QLabel(texto("LabelSourceNote"), filaRotuloFuente);
	notaFuente->setWordWrap(true);
	notaFuente->setStyleSheet("color: gray;");
	ff->addWidget(comboRotuloFuente);
	ff->addWidget(notaFuente);
	p->addWidget(comboRotuloPersona);
	p->addWidget(comboRotuloTipo);
	p->addWidget(filaRotuloTexto);
	p->addWidget(filaRotuloFuente);

	v->addWidget(general);
	v->addWidget(estilo);
	v->addWidget(persona);

	// Guardar poco despues del ultimo cambio (y no con cada letra)
	esperaRotulos = new QTimer(this);
	esperaRotulos->setSingleShot(true);
	connect(esperaRotulos, &QTimer::timeout, this, [this]() { aplicarProduccion(); });

	auto cambio = [this]() {
		if (!llenando)
			leerRotulos();
	};
	for (QCheckBox *c : {casillaRotuloInvitados, casillaRotuloHablante, casillaRotuloPantallas, casillaRotuloBridge,
			     casillaRotuloOtras, casillaRotuloNdi, casillaRotuloOmt})
		connect(c, &QCheckBox::toggled, this, cambio);
	for (QComboBox *c : {comboRotuloModo, comboRotuloSeg, comboRotuloTam, comboRotuloTipo,
			     static_cast<QComboBox *>(comboRotuloFuente)})
		connect(c, &QComboBox::currentIndexChanged, this, cambio);
	connect(comboRotuloLetra, &QFontComboBox::currentFontChanged, this, cambio);
	connect(posiciones, &QButtonGroup::idClicked, this, cambio);
	for (QLineEdit *c : {editoTitulo, editoLinea2})
		connect(c, &QLineEdit::textEdited, this, cambio);
	connect(comboRotuloPersona, &QComboBox::currentIndexChanged, this, [this]() {
		if (!llenando)
			mostrarPersonaRotulo();
	});
	auto elegirColor = [this](uint32_t *color, bool transparencia, const char *titulo) {
		QColorDialog::ColorDialogOptions op;
		if (transparencia)
			op |= QColorDialog::ShowAlphaChannel;
		QColor c = QColorDialog::getColor(QColor::fromRgba(*color), config, texto(titulo), op);
		if (!c.isValid())
			return;
		*color = c.rgba();
		pintarMuestra(botonRotuloFondo, rotulos.fondo);
		pintarMuestra(botonRotuloTexto, rotulos.texto);
		leerRotulos();
	};
	connect(botonRotuloFondo, &QPushButton::clicked, this,
		[this, elegirColor]() { elegirColor(&rotulos.fondo, true, "LabelsBack"); });
	connect(botonRotuloTexto, &QPushButton::clicked, this,
		[this, elegirColor]() { elegirColor(&rotulos.texto, false, "LabelsText"); });
	return todo;
}

void BridgeDock::mostrarRotulos()
{
	llenando = true;
	casillaRotuloInvitados->setChecked(rotulos.invitados);
	casillaRotuloHablante->setChecked(rotulos.hablante);
	casillaRotuloPantallas->setChecked(rotulos.pantallas);
	casillaRotuloBridge->setChecked(rotulos.enBridge);
	casillaRotuloOtras->setChecked(rotulos.enOtras);
	comboRotuloModo->setCurrentIndex(rotulos.animado ? 1 : 0);
	comboRotuloSeg->setCurrentIndex(std::max(0, comboRotuloSeg->findData(rotulos.segundos)));
	comboRotuloSeg->setEnabled(rotulos.animado);
	comboRotuloTam->setCurrentIndex(std::max(0, comboRotuloTam->findData(rotulos.tamano)));
	comboRotuloLetra->setCurrentFont(QFont(QString::fromStdString(rotulos.letra)));
	posiciones->button(rotulos.posicion)->setChecked(true);
	casillaRotuloNdi->setChecked(rotulos.enNdi);
	casillaRotuloOmt->setChecked(rotulos.enOmt);
	pintarMuestra(botonRotuloFondo, rotulos.fondo);
	pintarMuestra(botonRotuloTexto, rotulos.texto);
	llenando = false;
	llenarPersonasRotulo();
	mostrarPersonaRotulo();
}

// Quienes estan en la llamada y, despues, los que ya tienen un rotulo guardado
void BridgeDock::llenarPersonasRotulo()
{
	bool antes = llenando;
	llenando = true;
	QString actual = comboRotuloPersona->currentData().toString();
	comboRotuloPersona->clear();
	comboRotuloPersona->addItem(texto("LabelChoose"), QString());
	for (auto &x : Rotulos::enLlamada()) {
		QString id = QString::fromStdString(x.first);
		comboRotuloPersona->addItem(x.second.empty() ? id : QString::fromStdString(x.second), id);
	}
	for (auto &x : rotulos.personas) {
		QString id = QString::fromStdString(x.first);
		if (comboRotuloPersona->findData(id) >= 0 || (x.second.vacia() && id != actual))
			continue;
		QString nombre = QString::fromStdString(!x.second.visto.empty() ? x.second.visto : x.first);
		comboRotuloPersona->addItem(texto("LabelAbsent").arg(nombre), id);
	}
	comboRotuloPersona->setCurrentIndex(std::max(0, comboRotuloPersona->findData(actual)));
	llenando = antes;
}

void BridgeDock::mostrarPersonaRotulo()
{
	bool antes = llenando;
	llenando = true;
	QString id = comboRotuloPersona->currentData().toString();
	bool hay = !id.isEmpty();
	Rotulos::Persona p;
	auto it = rotulos.personas.find(id.toStdString());
	if (it != rotulos.personas.end())
		p = it->second;
	comboRotuloTipo->setEnabled(hay);
	filaRotuloTexto->setEnabled(hay);
	comboRotuloTipo->setCurrentIndex(p.usaFuente ? 1 : 0);
	editoTitulo->setText(QString::fromStdString(p.titulo));
	editoTitulo->setPlaceholderText(hay ? comboRotuloPersona->currentText() : QString());
	editoLinea2->setText(QString::fromStdString(p.linea2));
	llenarFuentesRotulo(QString::fromStdString(p.fuente));
	filaRotuloTexto->setVisible(!p.usaFuente);
	filaRotuloFuente->setVisible(p.usaFuente);
	llenando = antes;
}

// Todas las escenas y fuentes con imagen, menos las del propio plugin (se dibujarian a si mismas)
void BridgeDock::llenarFuentesRotulo(const QString &guardada)
{
	bool antes = llenando;
	comboRotuloFuente->blockSignals(true);
	comboRotuloFuente->clear();
	llenarVideo(comboRotuloFuente, guardada);
	for (int i = comboRotuloFuente->count() - 1; i > 0; i--)
		if (comboRotuloFuente->itemData(i).toString().startsWith("GuestBridge"))
			comboRotuloFuente->removeItem(i);
	comboRotuloFuente->blockSignals(false);
	llenando = antes;
}

void BridgeDock::leerRotulos()
{
	rotulos.invitados = casillaRotuloInvitados->isChecked();
	rotulos.hablante = casillaRotuloHablante->isChecked();
	rotulos.pantallas = casillaRotuloPantallas->isChecked();
	rotulos.enBridge = casillaRotuloBridge->isChecked();
	rotulos.enOtras = casillaRotuloOtras->isChecked();
	rotulos.animado = comboRotuloModo->currentData().toBool();
	rotulos.segundos = comboRotuloSeg->currentData().toInt();
	rotulos.tamano = comboRotuloTam->currentData().toInt();
	rotulos.letra = comboRotuloLetra->currentFont().family().toStdString();
	rotulos.posicion = std::clamp(posiciones->checkedId(), 0, 8);
	rotulos.enNdi = casillaRotuloNdi->isChecked();
	rotulos.enOmt = casillaRotuloOmt->isChecked();
	comboRotuloSeg->setEnabled(rotulos.animado);

	std::string id = comboRotuloPersona->currentData().toString().toStdString();
	if (!id.empty()) {
		Rotulos::Persona &p = rotulos.personas[id];
		p.usaFuente = comboRotuloTipo->currentData().toBool();
		p.titulo = editoTitulo->text().trimmed().toStdString();
		p.linea2 = editoLinea2->text().trimmed().toStdString();
		p.fuente = comboRotuloFuente->currentData().toString().toStdString();
		for (auto &x : Rotulos::enLlamada())
			if (x.first == id && !x.second.empty())
				p.visto = x.second;
		filaRotuloTexto->setVisible(!p.usaFuente);
		filaRotuloFuente->setVisible(p.usaFuente);
	}
	Rotulos::setConfig(rotulos);
	Rotulos::sincronizar();
	esperaRotulos->start(600);
}

/* ------------------------- Produccion ------------------------- */

void BridgeDock::pintarBotonColor()
{
	QColor c(colorBorde);
	botonColor->setStyleSheet(QString("background-color: %1; color: %2;")
					  .arg(colorBorde, c.lightness() > 140 ? "black" : "white"));
}

std::string BridgeDock::produccionJson() const
{
	// Nombres elegidos en los rotulos: la tarjeta con foto (sin camara) muestra los mismos
	QJsonObject nombres;
	if (rotulos.alguno())
		for (auto &x : rotulos.personas)
			if (!x.second.usaFuente && !x.second.vacia())
				nombres[QString::fromStdString(x.first)] =
					QJsonArray{QString::fromStdString(x.second.titulo),
						   QString::fromStdString(x.second.linea2)};
	QJsonObject o{{"borde", bordeGuardado},   {"color", colorBorde},           {"umbral", umbralVoz},
		      {"espera", esperaActivo}, {"plantilla", plantillaGuardada}, {"nombres", nombres}};
	o["mezcla"] = audioMezcla;
	o["callar"] = llamadaCallada;
	QJsonArray aire, esperan;
	for (auto &x : sala.aprobados)
		aire.append(QString::fromStdString(x.first));
	for (auto &x : sala.porAhora)
		aire.append(QString::fromStdString(x));
	for (auto &x : sala.espera)
		esperan.append(QString::fromStdString(x));
	o["sala"] = sala.nuevosEsperan;
	o["aire"] = aire;
	o["enEspera"] = esperan;
	o["grabarEspera"] = sala.grabar && grabador.estaActivo();
	if (plantillaPendiente)
		o["forzar"] = true;
	return QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString();
}

void BridgeDock::aplicarProduccion()
{
	if (ventana)
		ventana->setProduccion(produccionJson());
	guardarAjustes();
}

// Voces para una escena que solo tiene "Hablante activo": agrega "GuestBridge" (y la de pantallas,
// si se usa) fuera del lienzo: no se ve, pero suena. Devuelve lo que hay que contarle al usuario.
QString BridgeDock::agregarVoces(obs_source_t *escena)
{
	obs_scene_t *sc = obs_scene_from_source(escena);
	const char *principal = "GuestBridge", *pantallas = obs_module_text("NameScreensScene");
	const char *actual = obs_source_get_name(escena);
	if (strcmp(actual, principal) == 0 || strcmp(actual, pantallas) == 0)
		return texto("VoicesAlready");
	// Si los invitados ya estan aqui, agregarlos otra vez los haria sonar dobles
	bool yaSuenan = false;
	obs_scene_enum_items(
		sc,
		[](obs_scene_t *, obs_sceneitem_t *it, void *p) {
			if (esFuentePropia(obs_source_get_name(obs_sceneitem_get_source(it))))
				*static_cast<bool *>(p) = true;
			return true;
		},
		&yaSuenan);
	if (yaSuenan || obs_scene_find_source(sc, principal))
		return texto("VoicesAlready");

	struct obs_video_info vi;
	float ancho = obs_get_video_info(&vi) ? (float)vi.base_width : 1920.0f;
	bool agregada = false;
	for (const char *nombre : {principal, pantallas}) {
		if (nombre == pantallas && modoPantallasGuardado != "otra")
			continue;
		obs_source_t *s = obs_get_source_by_name(nombre);
		obs_sceneitem_t *it = nullptr;
		if (s && obs_scene_from_source(s) && !obs_scene_find_source(sc, nombre))
			it = obs_scene_add(sc, s); // nulo si una escena contiene a la otra
		if (it) {
			struct vec2 pos;
			vec2_set(&pos, ancho + 200.0f, 0.0f);
			obs_sceneitem_set_pos(it, &pos);
			obs_sceneitem_set_order(it, OBS_ORDER_MOVE_BOTTOM);
			agregada = agregada || nombre == principal;
		}
		obs_source_release(s);
	}
	return texto(agregada ? "VoicesAdded" : "VoicesMissing");
}

// Agrega a la escena actual la fuente "Hablante activo" (una sola: en otras escenas se reutiliza).
// Su direccion lleva "activo=1" en vez de "user=": asi pistas, NDI, OMT, grabacion y
// "Limpiar fuentes" no la toman como un participante.
void BridgeDock::agregarHablanteActivo()
{
	obs_source_t *escena = obs_frontend_preview_program_mode_active() ? obs_frontend_get_current_preview_scene()
									  : obs_frontend_get_current_scene();
	obs_scene_t *sc = escena ? obs_scene_from_source(escena) : nullptr;
	std::string base = Control::urlPersona();
	if (!sc || base.empty()) {
		obs_source_release(escena);
		notaActivo->setText(texto("ActiveError"));
		return;
	}

	QByteArray nombre = texto("ActiveSource").toUtf8();
	std::string url = base + "?activo=1&name=Hablante%20activo";
	obs_data_t *aj = obs_data_create();
	obs_data_set_string(aj, "url", url.c_str());
	obs_data_set_int(aj, "width", 1920);
	obs_data_set_int(aj, "height", 1080);
	obs_data_set_bool(aj, "reroute_audio", audioMezcla); // sin la mezcla no lleva sonido
	obs_data_set_bool(aj, "shutdown", false);
	obs_data_set_bool(aj, "restart_when_active", false);
	obs_data_set_bool(aj, "fps_custom", false);

	// Buscarla por su direccion (el usuario puede haberle cambiado el nombre)
	obs_source_t *fuente = nullptr;
	obs_enum_sources(
		[](void *p, obs_source_t *s) {
			const char *id = obs_source_get_unversioned_id(s);
			if (!id || strcmp(id, "browser_source") != 0)
				return true;
			obs_data_t *a = obs_source_get_settings(s);
			bool es = strstr(obs_data_get_string(a, "url"), "persona.html?activo=1") != nullptr;
			obs_data_release(a);
			if (es)
				*static_cast<obs_source_t **>(p) = obs_source_get_ref(s);
			return !es;
		},
		&fuente);
	if (!fuente)
		fuente = obs_get_source_by_name(nombre.constData());
	const char *tipo = fuente ? obs_source_get_unversioned_id(fuente) : nullptr;
	if (fuente && (!tipo || strcmp(tipo, "browser_source") != 0)) {
		// Hay otra cosa con ese nombre: no tocarla
		obs_source_release(fuente);
		fuente = nullptr;
	} else if (fuente) {
		obs_data_t *actual = obs_source_get_settings(fuente);
		if (url != obs_data_get_string(actual, "url"))
			obs_source_update(fuente, aj);
		obs_data_release(actual);
	}
	if (!fuente)
		fuente = obs_source_create("browser_source", nombre.constData(), aj, nullptr);
	obs_data_release(aj);

	if (!fuente) {
		notaActivo->setText(texto("ActiveError"));
	} else if (obs_scene_find_source(sc, obs_source_get_name(fuente))) {
		notaActivo->setText(texto("ActiveAlready").arg(QString::fromUtf8(obs_source_get_name(escena))));
	} else {
		obs_sceneitem_t *it = obs_scene_add(sc, fuente);
		struct obs_video_info vi;
		if (it && obs_get_video_info(&vi)) {
			// Del tamano del lienzo; despues el usuario la mueve o la achica como quiera
			struct vec2 pos, limites;
			vec2_set(&pos, 0.0f, 0.0f);
			vec2_set(&limites, (float)vi.base_width, (float)vi.base_height);
			obs_sceneitem_set_pos(it, &pos);
			obs_sceneitem_set_bounds_type(it, OBS_BOUNDS_SCALE_INNER);
			obs_sceneitem_set_bounds(it, &limites);
		}
		obs_log(LOG_INFO, "hablante activo agregado a la escena '%s'", obs_source_get_name(escena));
		notaActivo->setText(texto("ActiveAdded").arg(QString::fromUtf8(obs_source_get_name(escena))));
	}
	if (fuente && casillaVoces->isChecked() && !audioMezcla)
		notaActivo->setText(notaActivo->text() + " " + agregarVoces(escena));
	obs_source_release(fuente);
	obs_source_release(escena);
}

// Borra una fuente de verdad. OBS solo suelta las fuentes borradas de las escenas que se estan dibujando:
// si estaba ademas en otra escena, seguia viva, ocupando su nombre, y no se podia volver a crear.
static void borrarFuente(obs_source_t *s)
{
	struct Busqueda {
		obs_source_t *fuente;
		std::vector<obs_sceneitem_t *> items;
	} b{s, {}};
	obs_enum_scenes(
		[](void *p, obs_source_t *escena) {
			auto revisar = [](obs_scene_t *, obs_sceneitem_t *it, void *p2) {
				auto *b2 = static_cast<Busqueda *>(p2);
				if (obs_sceneitem_get_source(it) == b2->fuente) {
					obs_sceneitem_addref(it);
					b2->items.push_back(it);
				}
				return true;
			};
			obs_scene_enum_items(obs_scene_from_source(escena), revisar, p);
			return true;
		},
		&b);
	// Las que estan dentro de un grupo
	obs_enum_all_sources(
		[](void *p, obs_source_t *g) {
			if (obs_scene_t *grupo = obs_group_from_source(g))
				obs_scene_enum_items(
					grupo,
					[](obs_scene_t *, obs_sceneitem_t *it, void *p2) {
						auto *b2 = static_cast<Busqueda *>(p2);
						if (obs_sceneitem_get_source(it) == b2->fuente) {
							obs_sceneitem_addref(it);
							b2->items.push_back(it);
						}
						return true;
					},
					p);
			return true;
		},
		&b);
	// Dejar libre el nombre al instante, aunque algo mas la retenga un momento
	std::string temporal = std::string(obs_source_get_name(s)) + " (borrada)";
	obs_source_set_name(s, temporal.c_str());
	for (obs_sceneitem_t *it : b.items) {
		obs_sceneitem_remove(it);
		obs_sceneitem_release(it);
	}
	obs_source_remove(s);
}

static const char *MARCA_OCULTO = "dbridge_oculto";

static bool esHablanteActivo(obs_source_t *s)
{
	obs_data_t *aj = obs_source_get_settings(s);
	bool es = strstr(obs_data_get_string(aj, "url"), "persona.html?activo=1") != nullptr;
	obs_data_release(aj);
	return es;
}

static void cadaHablanteActivo(const std::function<void(obs_source_t *, obs_sceneitem_t *)> &hacer)
{
	struct Paso {
		const std::function<void(obs_source_t *, obs_sceneitem_t *)> *hacer;
		obs_source_t *escena;
	} paso{&hacer, nullptr};
	obs_enum_scenes(
		[](void *p, obs_source_t *escena) {
			static_cast<Paso *>(p)->escena = escena;
			obs_scene_enum_items(
				obs_scene_from_source(escena),
				[](obs_scene_t *, obs_sceneitem_t *it, void *p2) {
					auto *x = static_cast<Paso *>(p2);
					if (esHablanteActivo(obs_sceneitem_get_source(it)))
						(*x->hacer)(x->escena, it);
					return true;
				},
				p);
			return true;
		},
		&paso);
}

// "Limpiar": oculta "Hablante activo" en todas las escenas. Se oculta en vez de borrarse para no perder su
// lugar, sus filtros ni su nombre. En "GuestBridge" lo vuelve a mostrar la captura, segun la plantilla;
// en las demas queda una marca (se guarda con la escena) para mostrarlo cuando vuelva a haber alguien.
// Devuelve true si lo oculto en "GuestBridge"
static bool ocultarHablantes()
{
	bool enBridge = false;
	cadaHablanteActivo([&enBridge](obs_source_t *escena, obs_sceneitem_t *it) {
		if (!obs_sceneitem_visible(it))
			return;
		obs_sceneitem_set_visible(it, false);
		if (strcmp(obs_source_get_name(escena), "GuestBridge") == 0) {
			enBridge = true;
			return;
		}
		obs_data_t *priv = obs_sceneitem_get_private_settings(it);
		obs_data_set_bool(priv, MARCA_OCULTO, true);
		obs_data_release(priv);
	});
	return enBridge;
}

static void mostrarHablantes(bool tambienBridge)
{
	cadaHablanteActivo([tambienBridge](obs_source_t *escena, obs_sceneitem_t *it) {
		obs_data_t *priv = obs_sceneitem_get_private_settings(it);
		bool marcado = obs_data_get_bool(priv, MARCA_OCULTO);
		if (marcado)
			obs_data_erase(priv, MARCA_OCULTO);
		obs_data_release(priv);
		if (marcado || (tambienBridge && strcmp(obs_source_get_name(escena), "GuestBridge") == 0))
			obs_sceneitem_set_visible(it, true);
	});
}

// Deja en cada fuente del plugin el audio que corresponde: la que no suena no aparece en el mezclador.
// Con esto apagado la pagina ademas esta en silencio, asi que tampoco suena por los parlantes.
static void aplicarModoAudio(bool mezcla)
{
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
		const char *url = obs_data_get_string(aj, "url");
		bool activo = strstr(url, "persona.html?activo=1") != nullptr;
		bool persona = strstr(url, "persona.html?user=") != nullptr;
		bool suena = activo ? mezcla : !mezcla;
		// (una version anterior las dejaba a 60 fps y saturaba el navegador)
		if ((activo || persona) &&
		    (obs_data_get_bool(aj, "reroute_audio") != suena || obs_data_get_bool(aj, "fps_custom"))) {
			obs_data_t *n = obs_data_create();
			obs_data_set_bool(n, "reroute_audio", suena);
			obs_data_set_bool(n, "fps_custom", false);
			obs_source_update(s, n);
			obs_data_release(n);
		}
		obs_data_release(aj);
		obs_source_release(s);
	}
}

void BridgeDock::mostrarModoAudio()
{
	notaAudio->setText(texto(audioMezcla ? "AudioMixNote" : "AudioSplitNote"));
	notaAudio->setStyleSheet(audioMezcla ? "color: #e0a030;" : "color: gray;");
	casillaVoces->setEnabled(!audioMezcla); // la mezcla ya trae todas las voces
	notaActivo->setText(texto(audioMezcla ? "ActiveNoteMix" : "ActiveNote"));
}

// Borra todas las fuentes "Discord – ..." (las de persona.html), incluidas las reservadas de
// sesiones anteriores; la captura vuelve a crear las de quienes siguen en la llamada.
// Antes se guarda una copia completa (ajustes, filtros, pistas y su lugar en cada escena)
// para que "Deshacer limpieza" deje todo como estaba.
void BridgeDock::limpiarFuentes()
{
	std::vector<obs_source_t *> borrar;
	obs_enum_sources(
		[](void *p, obs_source_t *s) {
			auto *lista = static_cast<std::vector<obs_source_t *> *>(p);
			const char *id = obs_source_get_unversioned_id(s);
			if (!id || strcmp(id, "browser_source") != 0)
				return true;
			obs_data_t *aj = obs_source_get_settings(s);
			const char *url = obs_data_get_string(aj, "url");
			bool nuestra = url && strstr(url, "persona.html") && strstr(url, "user=");
			obs_data_release(aj);
			if (nuestra)
				lista->push_back(obs_source_get_ref(s));
			return true;
		},
		&borrar);
	// Vuelve solo si queda alguien en la llamada y la plantilla lo usa
	bool oculto = ocultarHablantes();
	limpiezaEn = os_gettime_ns();
	if (borrar.empty()) {
		estado->setText(texto("CleanDone").arg(0));
		return;
	}

	olvidarLimpieza();
	activoOculto = oculto;
	struct obs_frontend_source_list escenas = {};
	obs_frontend_get_scenes(&escenas);
	for (obs_source_t *s : borrar) {
		FuenteGuardada g;
		g.datos = obs_save_source(s);
		g.nombre = obs_source_get_name(s);
		g.uuid = obs_source_get_uuid(s);
		for (size_t i = 0; i < escenas.sources.num; i++) {
			obs_source_t *escena = escenas.sources.array[i];
			struct Busqueda {
				obs_source_t *fuente;
				std::string escena;
				std::vector<ItemGuardado> *items;
				int indice;
			} b{s, obs_source_get_uuid(escena), &g.items, 0};
			obs_scene_enum_items(
				obs_scene_from_source(escena),
				[](obs_scene_t *, obs_sceneitem_t *it, void *p) {
					auto *b = static_cast<Busqueda *>(p);
					if (obs_sceneitem_get_source(it) == b->fuente) {
						ItemGuardado ig;
						ig.escena = b->escena;
						obs_sceneitem_get_pos(it, &ig.pos);
						obs_sceneitem_get_scale(it, &ig.escala);
						obs_sceneitem_get_bounds(it, &ig.limites);
						ig.rot = obs_sceneitem_get_rot(it);
						ig.alin = obs_sceneitem_get_alignment(it);
						ig.limitesAlin = obs_sceneitem_get_bounds_alignment(it);
						ig.limitesTipo = obs_sceneitem_get_bounds_type(it);
						obs_sceneitem_get_crop(it, &ig.recorte);
						ig.visible = obs_sceneitem_visible(it);
						ig.bloqueado = obs_sceneitem_locked(it);
						ig.orden = b->indice;
						b->items->push_back(ig);
					}
					b->indice++;
					return true;
				},
				&b);
		}
		limpiadas.push_back(std::move(g));
	}
	obs_frontend_source_list_free(&escenas);

	for (obs_source_t *s : borrar) {
		borrarFuente(s);
		obs_source_release(s);
	}
	obs_log(LOG_INFO, "limpieza: %d fuente(s) de Discord borradas", (int)borrar.size());

	if (ventana)
		ventana->ejecutarJS("window.dbridge && window.dbridge.reiniciar && window.dbridge.reiniciar();");
	estado->setText(texto("CleanDone").arg(borrar.size()));
	botonDeshacer->setVisible(true);
}

void BridgeDock::olvidarLimpieza()
{
	for (auto &g : limpiadas)
		obs_data_release(g.datos);
	limpiadas.clear();
	activoOculto = false;
	if (botonDeshacer)
		botonDeshacer->setVisible(false);
}

// Devuelve las fuentes borradas tal como estaban. Si la captura ya creo de nuevo la de alguien
// (mismo nombre), esa nueva se quita y vuelve la original.
void BridgeDock::deshacerLimpieza()
{
	if (limpiadas.empty())
		return;
	int restauradas = 0;
	for (auto &g : limpiadas) {
		if (obs_source_t *nueva = obs_get_source_by_name(g.nombre.c_str())) {
			borrarFuente(nueva);
			obs_source_release(nueva);
		}
		if (obs_source_t *viva = obs_get_source_by_uuid(g.uuid.c_str())) {
			obs_data_erase(g.datos, "uuid"); // la original aun existe en memoria: crear otra
			obs_source_release(viva);
		}
		obs_source_t *s = obs_load_source(g.datos);
		if (!s) {
			obs_log(LOG_WARNING, "deshacer limpieza: no pude recrear %s", g.nombre.c_str());
			continue;
		}
		std::vector<ItemGuardado> items = g.items;
		std::sort(items.begin(), items.end(),
			  [](const ItemGuardado &a, const ItemGuardado &b) { return a.orden < b.orden; });
		for (auto &ig : items) {
			obs_source_t *escena = obs_get_source_by_uuid(ig.escena.c_str());
			obs_scene_t *sc = escena ? obs_scene_from_source(escena) : nullptr;
			if (sc) {
				obs_sceneitem_t *it = obs_scene_add(sc, s);
				if (it) {
					obs_sceneitem_set_pos(it, &ig.pos);
					obs_sceneitem_set_scale(it, &ig.escala);
					obs_sceneitem_set_rot(it, ig.rot);
					obs_sceneitem_set_alignment(it, ig.alin);
					obs_sceneitem_set_bounds_type(it, ig.limitesTipo);
					obs_sceneitem_set_bounds_alignment(it, ig.limitesAlin);
					obs_sceneitem_set_bounds(it, &ig.limites);
					obs_sceneitem_set_crop(it, &ig.recorte);
					obs_sceneitem_set_visible(it, ig.visible);
					obs_sceneitem_set_locked(it, ig.bloqueado);
					obs_sceneitem_set_order_position(it, ig.orden);
				}
			}
			obs_source_release(escena);
		}
		obs_source_release(s);
		restauradas++;
	}
	mostrarHablantes(activoOculto);
	olvidarLimpieza();
	obs_log(LOG_INFO, "deshacer limpieza: %d fuente(s) restauradas", restauradas);
	if (ventana)
		ventana->ejecutarJS("window.dbridge && window.dbridge.reiniciar && window.dbridge.reiniciar();");
	estado->setText(texto("UndoCleanDone").arg(restauradas));
}

void BridgeDock::eventoOBS(enum obs_frontend_event event, void *data)
{
	auto *dock = static_cast<BridgeDock *>(data);
	switch (event) {
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
		Control::renombrarAntiguo(); // antes que nada: lo demas busca por nombre
		dock->mostrarPanelNuevo();
		dock->aplicarAjustes();
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		Control::renombrarAntiguo();
		dock->aplicarAjustes();
		break;
	case OBS_FRONTEND_EVENT_RECORDING_STARTED:
		dock->grabador.iniciar();
		if (dock->grabador.grabando())
			dock->estadoWav->setText(texto("WavRecording").arg(QString::fromUtf8(dock->grabador.carpeta().c_str())));
		break;
	case OBS_FRONTEND_EVENT_RECORDING_STOPPING:
	case OBS_FRONTEND_EVENT_RECORDING_STOPPED:
		if (dock->grabador.grabando()) {
			dock->grabador.detener();
			dock->estadoWav->setText(texto("WavDone").arg(QString::fromUtf8(dock->grabador.carpeta().c_str())));
		}
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
		dock->capture->detenerTodo(); // las fuentes van a desaparecer
		dock->salidas.detenerOmt();
		dock->olvidarLimpieza();      // lo guardado era de la otra coleccion
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		dock->esperaAtajos->stop();
		dock->esperaRotulos->stop();
		dock->quitarAtajos();
		if (dock->aviso)
			dock->aviso->close();
		if (dock->avisoSala)
			dock->avisoSala->close();
		dock->grabador.detener();
		dock->revision->stop();
		dock->actividad->stop();
		dock->capture->detenerTodo();
		dock->salidas.detenerOmt();
		// Cerrar el navegador antes de que OBS apague obs-browser
		if (dock->ventana)
			dock->ventana->cerrarDeVerdad();
		break;
	default:
		break;
	}
}
