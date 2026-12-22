// ============================================================
// GuestBridge — mi cámara y mi micrófono desde OBS
// Agrega a Discord el dispositivo "OBS – GuestBridge" (cámara y micrófono).
// La imagen y el audio los manda el plugin por ws://127.0.0.1:<puerto>/video y /audio
// (lo que se elige en el panel "GuestBridge" de OBS).
// ============================================================
(() => {
  if (window.__dbridgeMedia) return;
  window.__dbridgeMedia = true;

  const PORT = window.__DBRIDGE_MEDIA_PORT || 4466;
  const CLAVE = window.__DBRIDGE_CLAVE || '';
  const NOMBRE = 'OBS – GuestBridge';
  const OrigWS = window.WebSocket;
  const log = (...a) => console.log('%c[DBridge-media]', 'color:#5865F2;font-weight:bold', ...a);
  const md = navigator.mediaDevices;
  if (!md || typeof MediaStreamTrackGenerator !== 'function') { log('este navegador no permite crear dispositivos'); return; }

  // Conexion al plugin que se reconecta sola mientras la pista siga viva
  function conectar(canal, alMensaje, vivo) {
    let ws = null, cerrado = false;
    const abrir = () => {
      if (cerrado || !vivo()) return;
      ws = new OrigWS(`ws://127.0.0.1:${PORT}/${canal}?clave=${CLAVE}`);
      ws.binaryType = 'arraybuffer';
      ws.onopen = () => log(`conectado a OBS (${canal})`);
      ws.onmessage = (e) => { try { alMensaje(e.data); } catch (err) { log('error', canal, err?.message); } };
      ws.onclose = () => { if (!cerrado && vivo()) setTimeout(abrir, 1000); };
      ws.onerror = () => {};
    };
    abrir();
    return () => { cerrado = true; try { ws && ws.close(); } catch (_) {} };
  }

  // Ajustes de la pista para que Discord no se confunda con una pista "generada"
  function prepararPista(gen, cerrar, ajustes) {
    const stop = gen.stop.bind(gen);
    gen.stop = () => { cerrar(); stop(); };
    gen.addEventListener('ended', cerrar);
    gen.applyConstraints = async () => {};
    gen.getSettings = () => ({ ...ajustes() });
    gen.getCapabilities = () => ({ deviceId: ajustes().deviceId, groupId: 'dbridge' });
    gen.getConstraints = () => ({});
    try { Object.defineProperty(gen, 'label', { get: () => NOMBRE }); } catch (_) {}
    return gen;
  }

  // canal 'video' = mi cámara; canal 'pantalla' = mi pantalla compartida
  function pistaVideo(canal = 'video') {
    const gen = new MediaStreamTrackGenerator({ kind: 'video' });
    const wr = gen.writable.getWriter();
    let ancho = canal === 'pantalla' ? 1920 : 1280, alto = canal === 'pantalla' ? 1080 : 720, n = 0;
    const cerrar = conectar(canal, (buf) => {
      if (gen.readyState === 'ended') return;
      if (wr.desiredSize !== null && wr.desiredSize <= 0) return; // atrasado: botar este cuadro
      const dv = new DataView(buf);
      if (dv.getUint8(0) !== 1) return;
      ancho = dv.getUint16(2, true); alto = dv.getUint16(4, true);
      const ts = Number(dv.getBigUint64(8, true));
      const f = new VideoFrame(new Uint8Array(buf, 16), {
        format: 'I420', codedWidth: ancho, codedHeight: alto, timestamp: ts,
        colorSpace: { primaries: 'bt709', transfer: 'bt709', matrix: 'bt709', fullRange: false },
      });
      wr.write(f).catch(() => {}).finally(() => f.close());
      if (++n === 1) log(`primera imagen de OBS (${canal}): ${ancho}x${alto}`);
    }, () => gen.readyState !== 'ended');
    if (canal === 'pantalla') {
      log('mi pantalla creada');
      try { gen.contentHint = 'detail'; } catch (_) {}
      return prepararPista(gen, cerrar, () => ({ deviceId: 'dbridge-pantalla', groupId: 'dbridge', width: ancho, height: alto,
        frameRate: 30, aspectRatio: ancho / alto, displaySurface: 'monitor', logicalSurface: true, cursor: 'always' }));
    }
    log('mi cámara creada');
    return prepararPista(gen, cerrar, () => ({ deviceId: 'dbridge-cam', groupId: 'dbridge', width: ancho, height: alto, frameRate: 30, aspectRatio: ancho / alto }));
  }

  // canal 'audio' = mi micrófono; canal 'pantalla-audio' = audio de mi pantalla compartida
  function pistaAudio(canal = 'audio') {
    const gen = new MediaStreamTrackGenerator({ kind: 'audio' });
    const wr = gen.writable.getWriter();
    let canales = 2, frec = 48000, n = 0;
    const cerrar = conectar(canal, (buf) => {
      if (gen.readyState === 'ended') return;
      const dv = new DataView(buf);
      if (dv.getUint8(0) !== 2) return;
      canales = dv.getUint8(1);
      const muestras = dv.getUint16(2, true);
      frec = dv.getUint32(4, true);
      const ts = Number(dv.getBigUint64(8, true));
      const a = new AudioData({
        format: 'f32-planar', sampleRate: frec, numberOfFrames: muestras, numberOfChannels: canales,
        timestamp: ts, data: new Float32Array(buf, 16, muestras * canales),
      });
      wr.write(a).catch(() => {}).finally(() => a.close());
      if (++n === 1) log(`primer audio de OBS (${canal}): ${canales} canales, ${frec} Hz`);
    }, () => gen.readyState !== 'ended');
    log(canal === 'audio' ? 'mi micrófono creado' : 'audio de mi pantalla creado');
    return prepararPista(gen, cerrar, () => ({ deviceId: canal === 'audio' ? 'dbridge-mic' : 'dbridge-pantalla-audio', groupId: 'dbridge', sampleRate: frec, channelCount: canales,
      echoCancellation: false, noiseSuppression: false, autoGainControl: false }));
  }

  // ---------- Dispositivos en la lista de Discord ----------
  const origEnum = md.enumerateDevices.bind(md);
  const DISPOSITIVOS = [
    { deviceId: 'dbridge-cam', kind: 'videoinput', label: NOMBRE, groupId: 'dbridge' },
    { deviceId: 'dbridge-mic', kind: 'audioinput', label: NOMBRE, groupId: 'dbridge' },
  ].map((d) => ({ ...d, toJSON() { return { deviceId: d.deviceId, kind: d.kind, label: d.label, groupId: d.groupId }; } }));

  md.enumerateDevices = async () => {
    let reales = [];
    try { reales = await origEnum(); } catch (_) {}
    // Las cámaras y micrófonos del equipo no se muestran: el navegador de OBS no los puede usar, y Discord
    // enseñaba uno de ellos como "predeterminado" aunque en realidad estaba usando el nuestro.
    return [...DISPOSITIVOS, ...reales.filter((d) => d.kind !== 'videoinput' && d.kind !== 'audioinput')];
  };

  // Pida el que pida (predeterminado, o uno del equipo que haya quedado elegido de antes), es el nuestro
  md.getUserMedia = async (c = {}) => {
    const pistas = [];
    if (c?.video) pistas.push(pistaVideo());
    if (c?.audio) pistas.push(pistaAudio());
    if (!pistas.length) throw new TypeError('At least one of audio and video must be requested');
    return new MediaStream(pistas);
  };

  // ---------- Compartir pantalla: Discord recibe la escena/fuente elegida en "Mi pantalla" ----------
  // (el navegador de OBS no puede capturar pantallas de Windows por su cuenta)
  md.getDisplayMedia = async (c = {}) => {
    log('Discord pide compartir pantalla' + (c.audio ? ' (con audio)' : ''));
    // Siempre con audio: el elegido en "Audio de mi pantalla" (si no hay ninguno, va en silencio)
    return new MediaStream([pistaVideo('pantalla'), pistaAudio('pantalla-audio')]);
  };

  if (navigator.permissions?.query) {
    const origQ = navigator.permissions.query.bind(navigator.permissions);
    navigator.permissions.query = async (d) => {
      if (d && (d.name === 'camera' || d.name === 'microphone'))
        return { name: d.name, state: 'granted', status: 'granted', onchange: null, addEventListener() {}, removeEventListener() {}, dispatchEvent() { return true; } };
      return origQ(d);
    };
  }
  log(`lista: en Ajustes > Voz y vídeo elige "${NOMBRE}" (puerto ${PORT})`);
})();
