#include "grabador-personas.hpp"
#include "sala.hpp"

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <plugin-support.h>
#include <media-io/audio-io.h>
#include <util/platform.h>

#include <cstring>
#include <ctime>
#include <vector>

// Discord no envia nada mientras alguien no habla. Esos silencios se rellenan de a poco (cada
// ~2 s, desde revisar()), con este margen detras del reloj real para no pisar audio en camino.
// Asi nunca se escriben grandes bloques de una vez y cada archivo dura toda la grabacion.
static const uint64_t MARGEN_RELLENO_MS = 1000;
// Si el primer audio de quien aparecio tarde llega mucho despues, el archivo empieza ahi
static const uint64_t MOVER_INICIO_S = 10;

/* ---------------- Una persona (fuente) y su archivo actual ---------------- */

struct GrabadorPersonas::Persona {
	std::string clave; // ID de Discord (vacio: mi microfono)
	GrabadorPersonas *dueno = nullptr;
	obs_weak_source_t *fuente = nullptr;
	std::string nombreBase; // ruta sin extension: ".../Ana"
	uint32_t canales = 1, frecuencia = 48000;
	int numero = 0; // 1 = "Ana", 2 = "Ana (2)", ...
	std::mutex mtx;

	// Archivo (segmento) actual
	std::unique_ptr<EscritorAudio> escritor;
	size_t registro = 0;      // indice en dueno->registros
	uint64_t inicio = 0;      // muestras desde el inicio de la grabacion
	uint64_t escritas = 0;    // muestras por canal escritas en este archivo
	bool recibio = false;     // ya llego audio a este archivo
	bool resincronizar = false; // se relleno silencio: el proximo audio se ubica por la hora de llegada
	uint64_t baseTs = 0, baseEscritas = 0; // referencia en el reloj propio de la fuente
	std::vector<float> buf;

	uint64_t offsetDe(uint64_t ns) const
	{
		return ns > dueno->inicioNs ? (ns - dueno->inicioNs) * frecuencia / 1000000000ull : 0;
	}
	bool abrir(uint64_t desde)
	{
		std::string ruta;
		do {
			numero++;
			ruta = nombreBase + (numero > 1 ? " (" + std::to_string(numero) + ")" : "") +
			       EscritorAudio::extension(dueno->formatoEnCurso);
		} while (os_file_exists(ruta.c_str()));
		escritor = crearEscritor(dueno->formatoEnCurso, dueno->bitrateEnCurso);
		if (!escritor->abrir(ruta, frecuencia, canales)) {
			obs_log(LOG_ERROR, "grabacion por persona: no pude crear %s", ruta.c_str());
			escritor.reset();
			return false;
		}
		inicio = desde;
		escritas = 0;
		recibio = false;
		resincronizar = false;
		{
			std::lock_guard<std::mutex> l(dueno->mtxMarcas);
			const char *barra = strrchr(ruta.c_str(), '/');
			dueno->registros.push_back({barra ? barra + 1 : ruta, inicio, 0, canales, true});
			registro = dueno->registros.size() - 1;
		}
		obs_log(LOG_INFO, "grabacion por persona: %s (%s)", ruta.c_str(), canales == 1 ? "mono" : "estereo");
		return true;
	}
	void cerrar()
	{
		if (!escritor)
			return;
		escritor->cerrar(inicio); // la marca BWF: donde empieza este archivo
		escritor.reset();
		std::lock_guard<std::mutex> l(dueno->mtxMarcas);
		dueno->registros[registro].muestras = escritas;
		dueno->registros[registro].abierto = false;
	}
	void silencio(uint64_t n)
	{
		std::vector<float> cero(4096 * canales, 0.0f);
		while (n > 0) {
			uint32_t k = (uint32_t)(n > 4096 ? 4096 : n);
			escritor->escribir(cero.data(), k);
			escritas += k;
			n -= k;
		}
	}
	// Completa con silencio hasta "posicion" (muestras desde el inicio de la grabacion)
	void rellenarHasta(uint64_t posicion)
	{
		if (!escritor || posicion <= inicio + escritas)
			return;
		silencio(posicion - inicio - escritas);
		resincronizar = true;
	}
};

GrabadorPersonas::GrabadorPersonas() {}

GrabadorPersonas::~GrabadorPersonas()
{
	detener();
}

static std::string limpiarNombreArchivo(std::string s)
{
	for (char &c : s)
		if (strchr("\\/:*?\"<>|", c) || (unsigned char)c < 32)
			c = '_';
	while (!s.empty() && (s.back() == ' ' || s.back() == '.'))
		s.pop_back();
	return s.empty() ? std::string("sin nombre") : s;
}

static std::string tiempoTexto(uint64_t muestras, uint32_t frecuencia)
{
	uint64_t ms = muestras * 1000 / frecuencia;
	char t[32];
	snprintf(t, sizeof(t), "%02llu:%02llu:%02llu.%03llu", (unsigned long long)(ms / 3600000),
		 (unsigned long long)(ms / 60000 % 60), (unsigned long long)(ms / 1000 % 60),
		 (unsigned long long)(ms % 1000));
	return t;
}

void GrabadorPersonas::iniciar()
{
	if (!activo || enCurso)
		return;
	inicioNs = os_gettime_ns();
	frecuencia = audio_output_get_sample_rate(obs_get_audio());
	formatoEnCurso = formato;
	bitrateEnCurso = bitrateMp3;

	// Carpeta: junto a la grabacion de OBS, "GuestBridge AAAA-MM-DD HH-MM-SS"
	char *base = obs_frontend_get_current_record_output_path();
	std::string dir = base && *base ? base : ".";
	bfree(base);
	char fecha[64], fechaLarga[64];
	time_t t = time(nullptr);
	strftime(fecha, sizeof(fecha), "%Y-%m-%d %H-%M-%S", localtime(&t));
	strftime(fechaLarga, sizeof(fechaLarga), "%Y-%m-%d %H:%M:%S", localtime(&t));
	inicioTexto = fechaLarga;
	carpetaActual = dir + "/GuestBridge " + fecha;
	if (os_mkdirs(carpetaActual.c_str()) == MKDIR_ERROR) {
		obs_log(LOG_ERROR, "grabacion por persona: no pude crear la carpeta %s", carpetaActual.c_str());
		return;
	}
	{
		std::lock_guard<std::mutex> l(mtxMarcas);
		registros.clear();
	}
	enCurso = true;
	obs_log(LOG_INFO, "grabacion por persona: archivos en %s", carpetaActual.c_str());
	revisar();
	escribirMarcas();
}

void GrabadorPersonas::revisar()
{
	if (!enCurso)
		return;
	struct Candidata {
		obs_source_t *src;
		std::string nombre;
		bool pantalla;
		std::string clave;
	};
	std::vector<Candidata> lista;

	// Fuentes "Discord – ..." del plugin
	obs_enum_sources(
		[](void *p, obs_source_t *s) {
			auto *l = static_cast<std::vector<Candidata> *>(p);
			const char *id = obs_source_get_unversioned_id(s);
			if (!id || strcmp(id, "browser_source") != 0)
				return true;
			obs_data_t *aj = obs_source_get_settings(s);
			std::string url = obs_data_get_string(aj, "url");
			obs_data_release(aj);
			if (url.find("persona.html") == std::string::npos || url.find("user=") == std::string::npos)
				return true;
			std::string nombre = obs_source_get_name(s);
			const std::string pre = "Discord \xE2\x80\x93 ";
			if (nombre.compare(0, pre.size(), pre) == 0)
				nombre = nombre.substr(pre.size());
			bool pantalla = url.find("-pantalla&") != std::string::npos;
			size_t u = url.find("user=") + 5, fin = url.find('&', u);
			std::string clave = url.substr(u, fin == std::string::npos ? std::string::npos : fin - u);
			l->push_back({obs_source_get_ref(s), nombre, pantalla, clave});
			return true;
		},
		&lista);

	// Mi microfono (el elegido en el panel)
	if (!miMicrofono.empty()) {
		obs_source_t *m = obs_get_source_by_name(miMicrofono.c_str());
		if (m)
			lista.push_back({m, std::string(obs_module_text("MarkMe")) + " - " + miMicrofono, false, std::string()});
	}

	bool alInicio = os_gettime_ns() - inicioNs < 3000000000ull; // primeros 3 s: "ya estaban"
	bool nuevos = false;
	for (auto &c : lista) {
		std::string uuid = obs_source_get_uuid(c.src);
		bool existe;
		{
			std::lock_guard<std::mutex> l(mtx);
			existe = personas.count(uuid) > 0;
		}
		// En la sala de espera no se graba, salvo que se pida: su archivo empieza al salir al aire
		if (!existe && (!Sala::enEspera(c.clave) || Sala::grabarEspera())) {
			agregar(c.src, c.nombre, c.clave, c.pantalla, alInicio);
			nuevos = true;
		}
		obs_source_release(c.src);
	}
	rellenarSilencios(false);
	if (nuevos)
		escribirMarcas();
}

// Silencio de quienes estan en la llamada sin hablar (o con el micro apagado).
// alFinal = al detener: hasta el final exacto, para que todos los archivos terminen juntos.
void GrabadorPersonas::rellenarSilencios(bool alFinal)
{
	uint64_t ahoraNs = os_gettime_ns();
	uint64_t margen = alFinal ? 0 : MARGEN_RELLENO_MS * 1000000ull;
	if (ahoraNs < inicioNs + margen)
		return;
	uint64_t pos = (ahoraNs - margen - inicioNs) * frecuencia / 1000000000ull;
	bool cambios = false;
	std::lock_guard<std::mutex> l(mtx);
	for (auto it = personas.begin(); it != personas.end();) {
		Persona *p = it->second.get();
		obs_source_t *src = alFinal ? nullptr : obs_weak_source_get_source(p->fuente);
		if (!alFinal && !src) {
			// La fuente se borro (p. ej. "Limpiar fuentes"): su archivo termina aqui
			{
				std::lock_guard<std::mutex> lp(p->mtx);
				p->rellenarHasta(pos);
				p->cerrar();
			}
			obs_weak_source_release(p->fuente);
			it = personas.erase(it);
			cambios = true;
			continue;
		}
		obs_source_release(src);
		{
			std::lock_guard<std::mutex> lp(p->mtx);
			p->rellenarHasta(pos);
		}
		++it;
	}
	if (cambios)
		escribirMarcas();
}

void GrabadorPersonas::agregar(obs_source_t *src, const std::string &nombre, const std::string &clave, bool pantalla,
			       bool alInicio)
{
	auto p = std::make_unique<Persona>();
	p->clave = clave;
	p->dueno = this;
	p->frecuencia = frecuencia;
	// Pantallas compartidas siempre en estereo; invitados (y yo) en mono si asi se eligio
	p->canales = (pantalla || !monoInvitados) ? 2 : 1;
	p->nombreBase = carpetaActual + "/" + limpiarNombreArchivo(nombre);
	// Quienes ya estaban al pulsar Grabar: su archivo existe desde el inicio (marca 0).
	// Quien aparece despues, y toda pantalla compartida (la fuente de una pantalla vieja sigue
	// existiendo, oculta): su archivo empieza cuando llegue su primer audio.
	if (alInicio && !pantalla && !p->abrir(0))
		return;
	p->fuente = obs_source_get_weak_source(src);
	Persona *ptr = p.get();
	{
		std::lock_guard<std::mutex> l(mtx);
		personas[obs_source_get_uuid(src)] = std::move(p);
	}
	obs_source_add_audio_capture_callback(src, &GrabadorPersonas::alRecibirAudio, ptr);
}

void GrabadorPersonas::alRecibirAudio(void *param, obs_source_t *, const struct audio_data *audio, bool muted)
{
	auto *p = static_cast<Persona *>(param);
	if (!audio->frames)
		return;
	// En espera la fuente esta silenciada para OBS; al archivo va su voz solo si se pidio (si no, silencio)
	if (Sala::enEspera(p->clave))
		muted = !Sala::grabarEspera();
	const uint64_t llegada = os_gettime_ns();
	const uint32_t n = audio->frames;
	const uint64_t rate = p->frecuencia;

	std::lock_guard<std::mutex> l(p->mtx);
	if (!p->dueno->enCurso)
		return;

	// Donde cae este bloque (muestras desde el inicio de la grabacion). La marca de tiempo del
	// audio solo sirve si esta en el reloj de OBS; las fuentes de Discord traen el del navegador.
	uint64_t ts = audio->timestamp;
	bool tsValido = ts > p->dueno->inicioNs && ts <= llegada + 1000000000ull &&
			llegada - (ts < llegada ? ts : llegada) < 10000000000ull;
	uint64_t ahora = p->offsetDe(tsValido ? ts : llegada);

	if (p->escritor && p->recibio && p->resincronizar) {
		// Despues de un silencio ya rellenado: este audio va donde indica su hora de llegada
		uint64_t pos = p->offsetDe(llegada);
		if (pos > p->inicio + p->escritas)
			p->silencio(pos - p->inicio - p->escritas); // lo que falto (menos de ~3 s)
		p->baseTs = ts;
		p->baseEscritas = p->escritas;
		p->resincronizar = false;
	} else if (p->escritor && p->recibio) {
		// Hueco corto segun el reloj propio de la fuente (con tope: nunca mas que la grabacion real)
		uint64_t esperado = p->baseEscritas;
		if (ts >= p->baseTs)
			esperado += (ts - p->baseTs) * rate / 1000000000ull;
		uint64_t maxReal = p->offsetDe(llegada) >= p->inicio ? p->offsetDe(llegada) - p->inicio : 0;
		if (esperado > maxReal)
			esperado = maxReal;
		uint64_t hueco = esperado > p->escritas ? esperado - p->escritas : 0;
		if (hueco > rate / 50)
			p->silencio(hueco); // mantener la sincronia
	}
	if (!p->escritor) {
		if (!p->abrir(ahora))
			return;
		p->dueno->escribirMarcas();
	}
	if (!p->recibio) {
		// Primer audio de este archivo: completar hasta su lugar;
		// si el archivo sigue vacio y es mucho, mover su inicio
		uint64_t desdeInicio = ahora > p->inicio ? ahora - p->inicio : 0;
		if (p->escritas == 0 && desdeInicio > MOVER_INICIO_S * rate) {
			p->inicio = ahora;
			std::lock_guard<std::mutex> lm(p->dueno->mtxMarcas);
			p->dueno->registros[p->registro].inicio = ahora;
		} else if (desdeInicio > p->escritas) {
			p->silencio(desdeInicio - p->escritas);
		}
		p->recibio = true;
		p->baseTs = ts;
		p->baseEscritas = p->escritas;
	}

	// Convertir a intercalado (mono = promedio de L y R) y escribir
	const float *L = reinterpret_cast<const float *>(audio->data[0]);
	const float *R = reinterpret_cast<const float *>(audio->data[1] ? audio->data[1] : audio->data[0]);
	p->buf.resize((size_t)n * p->canales);
	for (uint32_t i = 0; i < n; i++) {
		float a = (muted || !L) ? 0.0f : L[i];
		float b = (muted || !R) ? 0.0f : R[i];
		if (p->canales == 1) {
			p->buf[i] = 0.5f * (a + b);
		} else {
			p->buf[2 * i] = a;
			p->buf[2 * i + 1] = b;
		}
	}
	p->escritor->escribir(p->buf.data(), n);
	p->escritas += n;
	if (ts < p->baseTs) { // el reloj de la fuente retrocedio: nueva referencia
		p->baseTs = ts;
		p->baseEscritas = p->escritas;
	}
}

// marcas.txt (markers.txt en ingles): donde empieza y termina cada archivo respecto del inicio de la grabacion
void GrabadorPersonas::escribirMarcas()
{
	if (carpetaActual.empty())
		return;
	std::vector<Registro> copia;
	{
		std::lock_guard<std::mutex> l(mtxMarcas);
		copia = registros;
	}
	auto txt = [](const char *clave) {
		return std::string(obs_module_text(clave));
	};
	static const char *nombresFormato[] = {"FormatWav24", "FormatWav32", "FormatFlac", "FormatMp3"};
	std::string t;
	t += txt("MarkTitle") + "\r\n";
	t += txt("MarkStart") + " " + inicioTexto + "\r\n";
	t += txt("RecFormat") + " " + txt(nombresFormato[(int)formatoEnCurso]) +
	     (formatoEnCurso == FormatoAudio::MP3 ? " " + std::to_string(bitrateEnCurso) + " kbps" : "") + ", " +
	     std::to_string(frecuencia) + " Hz\r\n\r\n";
	t += txt("MarkTimes") + "\r\n" + txt("MarkSync") + "\r\n";
	if (formatoEnCurso == FormatoAudio::WAV24 || formatoEnCurso == FormatoAudio::WAV32F)
		t += txt("MarkDaw") + "\r\n";
	t += "\r\n" + txt("MarkColStart") + "\t\t" + txt("MarkColEnd") + "\t\t" + txt("MarkColLength") + "\t" +
	     txt("MarkColChannels") + "\t" + txt("MarkColFile") + "\r\n";
	for (auto &r : copia) {
		std::string termina = r.abierto ? txt("MarkOpen") : tiempoTexto(r.inicio + r.muestras, frecuencia);
		std::string dura = r.abierto ? "" : tiempoTexto(r.muestras, frecuencia);
		t += tiempoTexto(r.inicio, frecuencia) + "\t" + termina + "\t" + dura + "\t" +
		     (r.canales == 1 ? "mono" : txt("MarkStereo")) + "\t" + r.archivo + "\r\n";
	}
	std::string ruta = carpetaActual + "/" + txt("MarkFile");
	FILE *f = os_fopen(ruta.c_str(), "wb");
	if (f) {
		fwrite("\xEF\xBB\xBF", 1, 3, f); // UTF-8 con BOM (acentos bien en el Bloc de notas)
		fwrite(t.data(), 1, t.size(), f);
		fclose(f);
	}
}

void GrabadorPersonas::detener()
{
	if (!enCurso)
		return;
	// Quitar la recepcion de audio y completar a todos hasta el final
	{
		std::lock_guard<std::mutex> l(mtx);
		for (auto &par : personas) {
			obs_source_t *src = obs_weak_source_get_source(par.second->fuente);
			if (src) {
				obs_source_remove_audio_capture_callback(src, &GrabadorPersonas::alRecibirAudio,
									  par.second.get());
				obs_source_release(src);
			}
		}
	}
	rellenarSilencios(true);
	enCurso = false;
	std::map<std::string, std::unique_ptr<Persona>> todas;
	{
		std::lock_guard<std::mutex> l(mtx);
		todas.swap(personas);
	}
	for (auto &par : todas) {
		Persona *p = par.second.get();
		obs_weak_source_release(p->fuente);
		std::lock_guard<std::mutex> l(p->mtx);
		p->cerrar();
	}
	escribirMarcas();
	obs_log(LOG_INFO, "grabacion por persona: %d archivo(s) terminados en %s", (int)registros.size(),
		carpetaActual.c_str());
}
