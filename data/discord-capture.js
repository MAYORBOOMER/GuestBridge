// ============================================================
// GuestBridge — captura v2 (inyectada en la ventana de Discord del plugin, o en la fuente/Chrome del prototipo)
// - Separa audio y video por usuario y los envía por WebRTC local a persona.html
// - NUEVO: obtiene el nombre de cada usuario
// - NUEVO: crea automáticamente la fuente "Discord – Nombre" en la escena
//          "GuestBridge" y ordena las fuentes en cuadrícula
// Señalización y control de OBS por el servidor del plugin (src/control.cpp), con los mensajes de obs-websocket v5.
// ============================================================
(() => {
  if (window.__dbridgeCapture) return;
  window.__dbridgeCapture = true;

  const PORT = window.__DBRIDGE_MEDIA_PORT || 4466;
  const CLAVE = window.__DBRIDGE_CLAVE || '';
  const ESCENA = 'GuestBridge';
  // Nombres en el idioma de OBS (los manda el plugin)
  const NOMBRES = { pantallas: 'GuestBridge – Screens', sufijo: '(screen)', activo: 'GuestBridge – Active speaker', ...window.__DBRIDGE_NOMBRES };
  const ESCENA_PANTALLAS = NOMBRES.pantallas;
  // "misma": las pantallas compartidas van en ESCENA (grandes, cámaras al costado); "otra": en ESCENA_PANTALLAS
  let modoPantallas = window.__DBRIDGE_PANTALLAS === 'otra' ? 'otra' : 'misma';
  // true: al aparecer una fuente se reacomoda toda la escena; false: solo se coloca la nueva (en un hueco)
  let autoOrden = window.__DBRIDGE_AUTOORDEN !== false;
  const porColocar = new Set(); // fuentes nuevas o movidas que todavía no tienen lugar
  const PERSONA = window.__DBRIDGE_PERSONA || 'file:///C:/OBS33/dbridge/persona.html';
  // Las fuentes dibujan a los fps de OBS. A 60 se saturaba el proceso gráfico del navegador (medido: codificar
  // cada cuadro pasó de 12 a 50-170 ms). Los cuadros que llegan muy juntos los separa persona.html.
  const FPS = { fps_custom: false, fps: 30 };
  const OrigPC = window.RTCPeerConnection;
  const users = new Map();   // userId -> { audio, video, viewers:Set, name, fuente }
  const peers = new Map();   // viewerId -> { pc, user, ta, tv }
  const pending = new Map(); // viewerId -> userId
  const log = (...a) => console.log('%c[DBridge]', 'color:#3BA55C;font-weight:bold', ...a);

  // ---------- Nombres (UserStore interno de Discord, con respaldo en el DOM) ----------
  let UserStore = null, GuildMemberStore = null, intentos = 0;
  function buscarStores() {
    if (UserStore || intentos > 20) return;
    intentos++;
    try {
      let req;
      window.webpackChunkdiscord_app.push([[Symbol('dbridge')], {}, (r) => { req = r; }]);
      window.webpackChunkdiscord_app.pop();
      const nombreStore = (x) => { try { return typeof x?.getName === 'function' ? x.getName() : null; } catch (_) { return null; } };
      for (const m of Object.values(req?.c || {})) {
        const e = m?.exports;
        if (!e || typeof e !== 'object' && typeof e !== 'function') continue;
        let cands = [e, e.default];
        try { for (const k of Object.keys(e)) { try { cands.push(e[k]); } catch (_) {} } } catch (_) {}
        for (const x of cands) {
          if (!x) continue;
          const n = nombreStore(x) || nombreStore(x.constructor) || x.constructor?.displayName;
          if (!UserStore && (n === 'UserStore' || (typeof x.getUser === 'function' && typeof x.getCurrentUser === 'function'))) UserStore = x;
          if (!GuildMemberStore && (n === 'GuildMemberStore' || (typeof x.getNick === 'function' && typeof x.getMember === 'function'))) GuildMemberStore = x;
        }
        if (UserStore && GuildMemberStore) break;
      }
      if (UserStore) log('nombres: UserStore encontrado', GuildMemberStore ? '+ GuildMemberStore' : '');
    } catch (e) { log('nombres: no pude leer los stores de Discord', e?.message); }
  }
  function guildActual() {
    const m = location.pathname.match(/^\/channels\/(\d+)\//);
    return m ? m[1] : null;
  }
  function nombreDe(id) {
    buscarStores();
    try {
      const g = guildActual();
      const nick = g && GuildMemberStore?.getNick?.(g, id);
      if (nick) return nick;
      const u = UserStore?.getUser?.(id);
      const n = u?.globalName || u?.global_name || u?.username;
      if (n) return n;
    } catch (_) {}
    // Respaldo 1: datos de React en la interfaz (cada participante visible lleva su objeto "user")
    const n2 = nombrePorReact(id);
    if (n2) return n2;
    // Respaldo 2: SOLO el texto de la propia foto de perfil (que lleva el ID en la URL)
    for (const img of document.querySelectorAll(`img[src*="/avatars/${id}/"]`)) {
      const t = (img.getAttribute('aria-label') || img.getAttribute('alt') || '').split(',')[0].trim();
      if (t && !/^(avatar|image|imagen)$/i.test(t)) return t;
    }
    return null;
  }
  function nombrePorReact(id) {
    const sel = '[class*="voiceUser"],[class*="tile"],[class*="participant"],[class*="avatar"],[class*="username"],[class*="member"]';
    let els;
    try { els = document.querySelectorAll(sel); } catch (_) { return null; }
    for (const el of els) {
      let k;
      try { k = Object.keys(el).find((x) => x.startsWith('__reactFiber$')); } catch (_) { continue; }
      let f = k && el[k];
      for (let i = 0; f && i < 20; i++, f = f.return) {
        const p = f.memoizedProps;
        if (!p || typeof p !== 'object') continue;
        const u = p.user || p.participant?.user || p.voiceState?.user;
        if (u && u.id === id) return p.nick || p.participant?.nick || u.globalName || u.global_name || u.username || null;
        if (p.userId === id && (p.nick || p.username)) return p.nick || p.username;
      }
    }
    return null;
  }
  const limpiar = (s) => s.replace(/[\u0000-\u001f]/g, '').trim().slice(0, 60);
  // Clave de cada fuente: "ID" (cámara y voz) o "ID-pantalla" (pantalla compartida / Go Live)
  const idReal = (k) => String(k).split('-')[0];
  const esPantalla = (k) => String(k).endsWith('-pantalla');

  // ---------- Foto de perfil (para mostrarla cuando alguien no tiene cámara) ----------
  const avatares = new Map(); // id -> url
  function avatarDe(id) {
    // 1) Una foto visible en la interfaz (la URL lleva el ID)
    for (const img of document.querySelectorAll(`img[src*="/avatars/${id}/"]`)) {
      const src = img.getAttribute('src') || '';
      if (src.includes('cdn.discordapp.com')) {
        const url = src.replace(/\?.*$/, '').replace(/\.(webp|gif|png|jpg)$/, '.png') + '?size=512';
        avatares.set(id, url);
        return url;
      }
    }
    if (avatares.has(id)) return avatares.get(id);
    // 2) El objeto "user" de React (campo avatar)
    const sel = '[class*="voiceUser"],[class*="tile"],[class*="participant"],[class*="avatar"],[class*="member"]';
    try {
      for (const el of document.querySelectorAll(sel)) {
        const k = Object.keys(el).find((x) => x.startsWith('__reactFiber$'));
        let f = k && el[k];
        for (let i = 0; f && i < 20; i++, f = f.return) {
          const p = f.memoizedProps;
          const u = p && typeof p === 'object' && (p.user || p.participant?.user || p.voiceState?.user);
          if (u && u.id === id && u.avatar) {
            const url = `https://cdn.discordapp.com/avatars/${id}/${u.avatar}.png?size=512`;
            avatares.set(id, url);
            return url;
          }
        }
      }
    } catch (_) {}
    // 3) Avatar por defecto de Discord (el de colores)
    try { return `https://cdn.discordapp.com/embed/avatars/${Number((BigInt(id) >> 22n) % 6n)}.png`; }
    catch (_) { return 'https://cdn.discordapp.com/embed/avatars/0.png'; }
  }

  // Estado real de la ventana (antes de ocultárselo a Discord), para el diagnóstico
  const leerOculta = Object.getOwnPropertyDescriptor(Document.prototype, 'hidden')?.get;
  // ---------- 0) Que Discord crea que su ventana siempre está visible ----------
  // Al minimizar, Discord deja de pedir el video (y Chrome lo frena). Lo evitamos.
  try {
    Object.defineProperty(Document.prototype, 'visibilityState', { get: () => 'visible', configurable: true });
    Object.defineProperty(Document.prototype, 'hidden', { get: () => false, configurable: true });
    Document.prototype.hasFocus = () => true;
    const bloquear = (e) => e.stopImmediatePropagation();
    for (const t of ['visibilitychange', 'webkitvisibilitychange', 'pagehide', 'freeze']) {
      window.addEventListener(t, bloquear, true);
      document.addEventListener(t, bloquear, true);
    }
    window.addEventListener('blur', bloquear, true);
  } catch (e) {}

  // Además, pedir siempre todos los videos a calidad completa (op 15 "media sink wants")
  const OrigSend = WebSocket.prototype.send;
  const videoSsrcs = new Set();
  WebSocket.prototype.send = function (data) {
    try {
      if (typeof data === 'string' && this.url && this.url.includes('discord.media')) {
        const m = JSON.parse(data);
        // Conexión de "Go Live": Discord la identifica con streams de tipo "screen"
        if (m.op === 0 && Array.isArray(m.d?.streams) && m.d.streams.some((x) => x.type === 'screen')) this.__dbPantalla = true;
        if (m.op === 0 && m.d?.user_id) miId = String(m.d.user_id);
        if (m.op === 15 && m.d) {
          for (const s of videoSsrcs) m.d[s] = 100;
          for (const k of Object.keys(m.d)) if (k !== 'any') m.d[k] = 100;
          data = JSON.stringify(m);
        }
      }
    } catch (e) {}
    return OrigSend.call(this, data);
  };
  let pantallaPendiente = 0;
  const conexiones = new Set(); // conexiones de voz abiertas (la llamada y cada pantalla que se ve)
  let miId = null;
  const OrigAddListener = WebSocket.prototype.addEventListener;
  const OrigWS = window.WebSocket;
  window.WebSocket = function (...a) {
    const w = new OrigWS(...a);
    if (String(a[0]).includes('discord.media')) {
      // Al cerrarse una conexión de pantalla, esa transmisión terminó (dejó de compartir o dejé de verla)
      // Si se corta la conexión de voz y no se abre otra, yo salí de la llamada: ya no hay nadie
      conexiones.add(w);
      OrigAddListener.call(w, 'close', (ev) => {
        conexiones.delete(w);
        diag(`Discord cerro la conexion de ${w.__dbPantalla ? 'pantalla' : 'la llamada'} (codigo ${ev.code})`);
        if (!w.__dbPantalla) setTimeout(() => {
          if ([...conexiones].some((x) => !x.__dbPantalla)) return;
          for (const u of users.values()) u.enLlamada = false;
          avisarPlugin();
        }, 4000);
      });
      OrigAddListener.call(w, 'close', () => { if (w.__dbPantalla && w.__dbDuenio) terminarPantalla(`${w.__dbDuenio}-pantalla`); });
      OrigAddListener.call(w, 'message', (ev) => {
        try {
          if (typeof ev.data !== 'string') return;
          const m = JSON.parse(ev.data);
          if (m.op === 12 && m.d?.streams) for (const st of m.d.streams) if (st.ssrc) videoSsrcs.add(String(st.ssrc));
          // Tras el op 2 Discord crea la RTCPeerConnection de esta conexión: si es de pantalla, la siguiente PC lo es
          if (m.op === 2 && w.__dbPantalla) pantallaPendiente = Date.now();
          // De quién es esta transmisión (la conexión de pantalla trae el user_id en op 12/18)
          if (w.__dbPantalla && (m.op === 12 || m.op === 18) && m.d?.user_id && String(m.d.user_id) !== miId) w.__dbDuenio = String(m.d.user_id);
          // Quién está en la llamada aunque no hable ni tenga cámara:
          // op 11 = usuarios conectados, op 18 = flags de un usuario, op 12 = video, op 5 = habla
          if (!w.__dbPantalla) {
            if (m.op === 11 && Array.isArray(m.d?.user_ids)) m.d.user_ids.forEach((u) => registrarUsuario(u));
            if ((m.op === 18 || m.op === 12 || m.op === 5) && m.d?.user_id) registrarUsuario(m.d.user_id);
            // op 13 = alguien salió de la llamada
            if (m.op === 13 && m.d?.user_id) { const u = users.get(String(m.d.user_id)); if (u) { u.enLlamada = false; avisarPlugin(); } }
          }
        } catch (_) {}
      });
    }
    return w;
  };
  window.WebSocket.prototype = OrigWS.prototype;
  Object.assign(window.WebSocket, { CONNECTING: 0, OPEN: 1, CLOSING: 2, CLOSED: 3 });

  // Crea la entrada (y la fuente "Discord – Nombre") de un participante aunque todavía
  // no tenga audio ni video; las pistas se conectan solas cuando lleguen.
  function registrarUsuario(uid) {
    const id = String(uid);
    if (!/^\d{15,}$/.test(id) || id === miId) return;
    if (users.has(id)) { users.get(id).enLlamada = true; return; }
    users.set(id, { audio: null, video: null, viewers: new Set(), name: null, fuente: null, enLlamada: true });
    for (const [v, quien] of [...pending]) if (quien === id) { pending.delete(v); crearPeer(v, id); }
    log(`participante en la llamada: ${id}`);
    asegurarFuente(id);
    anunciar();
  }

  // Chrome no decodifica una voz remota hasta que algo en esta pagina la reproduce, y sin eso a OBS le
  // llega silencio. Discord puede tardar en reproducirla (p. ej. si la persona entra sin camara), asi
  // que la reproducimos nosotros en un <audio> silenciado: no se oye, solo mantiene viva la voz.
  const voces = new Map(); // id -> { el, track }
  function mantenerVoz(id, track) {
    let r = voces.get(id);
    if (!r) { r = { el: new Audio(), track: null }; r.el.autoplay = true; voces.set(id, r); }
    r.el.muted = true;
    if (r.track !== track) { r.track = track; r.el.srcObject = new MediaStream([track]); }
    r.el.play().catch(() => {});
  }
  setInterval(() => {
    for (const [id, r] of voces) {
      if (r.track.readyState !== 'live') { r.el.srcObject = null; voces.delete(id); }
      else if (r.el.paused) mantenerVoz(id, r.track);
    }
  }, 2000);

  // ---------- 1) Capturar las pistas de Discord ----------
  function DiscordPC(...args) {
    const pc = new OrigPC(...args);
    const dePantalla = Date.now() - pantallaPendiente < 15000;
    if (dePantalla) { pantallaPendiente = 0; log('conexión de pantalla compartida (Go Live)'); }
    pc.addEventListener('connectionstatechange', () => {
      if (['connected', 'disconnected', 'failed'].includes(pc.connectionState)) diag(`conexion de Discord (${dePantalla ? 'pantalla' : 'llamada'}): ${pc.connectionState}`);
    });
    pc.addEventListener('track', (ev) => {
      const uid = (ev.streams[0]?.id || '').split('-')[0];
      if (!/^\d{15,}$/.test(uid)) return;
      const id = dePantalla ? `${uid}-pantalla` : uid;
      let u = users.get(id);
      if (!u) { u = { audio: null, video: null, viewers: new Set(), name: null, fuente: null }; users.set(id, u); }
      u.enLlamada = true;
      if (dePantalla) { const e = pantallaActiva.get(id); if (e) { e.terminada = e.porLista = false; e.desde = Date.now(); } setTimeout(() => revisarPantallas(), 300); }
      u[ev.track.kind] = ev.track;
      if (ev.track.kind === 'audio') {
        mantenerVoz(id, ev.track);
        mezclar();
        // Discord puede reutilizar una pista para otra persona: que no cuente para las dos
        for (const x of users.values()) if (x === u || x.voz?.track === ev.track) { x.voz?.lector?.cancel().catch(() => {}); x.voz = null; }
        if (!dePantalla) u.voz = escucharVoz(ev.track);
      }
      if (ev.track.kind === 'video') for (const t of ['mute', 'unmute', 'ended']) ev.track.addEventListener(t, () => {
        anunciar();
        if (u.video === ev.track) diag(`imagen de ${u.name || id}: ${{ mute: 'se apago', unmute: 'llego', ended: 'termino' }[t]}`);
      });
      log(`pista ${ev.track.kind} de ${id}${dePantalla ? ' (pantalla)' : ''}`);
      for (const v of u.viewers) { const p = peers.get(v); if (p) actualizar(p, u); }
      if (id === activo) actualizarActivo();
      for (const [v, uid] of pending) if (uid === id) { pending.delete(v); crearPeer(v, id); }
      asegurarFuente(id);
      anunciar();
    });
    return pc;
  }
  DiscordPC.prototype = OrigPC.prototype;
  Object.setPrototypeOf(DiscordPC, OrigPC);
  window.RTCPeerConnection = DiscordPC;

  // ---------- 1b) Quién habla y "Hablante activo" ----------
  // Se mide el nivel de la voz que ya llegó. No se le pide nada a Discord.
  const ACTIVO = 'activo';           // pseudo-usuario de la fuente "Hablante activo" (persona.html?activo=1)
  const prod = { borde: true, color: '#23a55a', umbral: -45, espera: 700, plantilla: 'cuadricula', mezcla: false };
  Object.assign(prod, window.__DBRIDGE_PRODUCCION || {});
  let activo = null, activoDesde = 0;
  // Normalmente solo lleva imagen (la voz sale por la fuente de cada persona y aquí se oiría doble).
  // Con prod.mezcla es al revés: todas las voces van aquí, en una sola señal, y las demás fuentes callan.
  const usuarioActivo = { viewers: new Set(), name: 'Hablante activo',
    get audio() { return prod.mezcla ? pistaMezcla() : null; },
    get video() { return users.get(activo)?.video || null; } };
  // Sala de espera: quien espera no sale por OBS (ni imagen, ni voz, ni nombre). La pantalla sigue a su dueño.
  const enEspera = (id) => {
    const r = idReal(id);
    return !!prod.enEspera?.includes(r) || (!!prod.sala && !prod.aire?.includes(r));
  };
  const usuarioDe = (id) => (id === ACTIVO ? usuarioActivo : users.get(id));
  const hablan = () => prod.callar ? [] : [...users].filter(([id, u]) => u.voz?.habla && !enEspera(id)).map(([id]) => id);

  // Escucha una voz y guarda el máximo desde la última revisión. Se leen las muestras de la pista porque
  // las estadísticas de WebRTC (audioLevel, totalAudioEnergy) se miden después del volumen: con la ventana
  // silenciada dan siempre cero.
  function escucharVoz(track) {
    const z = { track, lector: null, pico: 0, cuadros: 0, nivel: -40, seguidas: 0, ultima: 0, desde: 0, habla: false };
    try { z.lector = new MediaStreamTrackProcessor({ track }).readable.getReader(); }
    catch (e) { log('no puedo medir la voz', e?.message); return z; }
    (async () => {
      let datos = new Float32Array(480);
      for (;;) {
        const { value, done } = await z.lector.read();
        if (done) break;
        try {
          const n = value.numberOfFrames;
          if (datos.length < n) datos = new Float32Array(n);
          value.copyTo(datos, { planeIndex: 0, format: 'f32-planar' });
          for (let i = 0; i < n; i += 4) { const x = Math.abs(datos[i]); if (x > z.pico) z.pico = x; }
          z.cuadros++;
        } finally { value.close(); }
      }
    })().catch(() => {});
    return z;
  }
  // Nivel (dB, 0 = máximo) desde la medición anterior; null = no llegó nada nuevo
  function medir(z) {
    if (!z.cuadros) return null;
    const db = 20 * Math.log10(z.pico + 1e-5);
    z.pico = 0; z.cuadros = 0;
    return db;
  }
  function revisarVoces() {
    let cambio = false;
    for (const [id, u] of users) {
      const z = u.voz;
      if (!z) continue;
      const viva = u.enLlamada !== false && u.audio?.readyState === 'live';
      const db = viva ? medir(z) : null;
      const t = Date.now();
      if (db !== null && db > prod.umbral) {
        z.ultima = t;
        z.nivel += (db - z.nivel) * 0.1;
        // Dos mediciones seguidas: un clic o un golpe suelto no cuenta
        if (++z.seguidas >= 2 && !z.habla) { z.habla = true; z.desde = t; cambio = true; }
      } else {
        if (db !== null) z.seguidas = 0;
        // Las pausas cortas entre palabras no apagan el borde
        if (z.habla && (!viva || t - z.ultima > 450)) { z.habla = false; cambio = true; }
      }
    }
    if (elegirActivo()) cambio = true;
    if (cambio) { enviar({ type: 'voz', ...estadoVoz() }); avisarPlugin(); }
  }
  // Decide quién va en "Hablante activo". Si nadie habla, se queda el último.
  function elegirActivo() {
    if (prod.callar && users.has(activo) && !enEspera(activo) && users.get(activo).enLlamada !== false) return false; // llamada en silencio: no ir saltando
    const t = Date.now();
    const gente = [...users].filter(([id, u]) => !esPantalla(id) && u.enLlamada !== false && !enEspera(id));
    const actual = gente.find(([id]) => id === activo)?.[1];
    const hablando = gente.filter(([id, u]) => id !== activo && u.voz?.habla).sort((a, b) => a[1].voz.desde - b[1].voz.desde);
    let nuevo = null;
    if (!actual) nuevo = (hablando[0] || gente[0])?.[0] ?? null;
    else if (t - activoDesde >= 1500) {
      if (!actual.voz?.habla) nuevo = hablando.find(([, u]) => t - u.voz.desde >= prod.espera)?.[0] ?? null;
      // Alguien con el micrófono ruidoso no se queda pegado: gana quien lleva 3 s hablando bastante más fuerte
      else nuevo = hablando.find(([, u]) => t - u.voz.desde >= 3000 && u.voz.nivel > actual.voz.nivel + 8)?.[0] ?? null;
    }
    if (nuevo === null ? !!actual || activo === null : nuevo === activo) return false;
    activo = nuevo; activoDesde = t;
    actualizarActivo();
    log(`hablante activo: ${users.get(activo)?.name || activo || '(nadie)'}`);
    return true;
  }
  // ---------- Una sola mezcla con las voces de todos ----------
  let ctxMezcla = null, salidaMezcla = null;
  const enMezcla = new Map(); // id -> { track, nodo }
  function pistaMezcla() {
    if (!ctxMezcla) {
      ctxMezcla = new AudioContext({ sampleRate: 48000 });
      salidaMezcla = ctxMezcla.createMediaStreamDestination();
    }
    mezclar();
    return salidaMezcla.stream.getAudioTracks()[0];
  }
  function mezclar() {
    if (!ctxMezcla) return;
    for (const [id, m] of enMezcla) {
      const u = users.get(id);
      if (!prod.mezcla || enEspera(id) || u?.audio !== m.track || m.track.readyState !== 'live') { try { m.nodo.disconnect(); } catch (_) {} enMezcla.delete(id); }
    }
    if (!prod.mezcla) { if (ctxMezcla.state === 'running') ctxMezcla.suspend(); return; }
    if (ctxMezcla.state !== 'running') ctxMezcla.resume().catch(() => {});
    for (const [id, u] of users) {
      if (enMezcla.has(id) || enEspera(id) || !u.audio || u.audio.readyState !== 'live') continue;
      const nodo = ctxMezcla.createMediaStreamSource(new MediaStream([u.audio]));
      nodo.connect(salidaMezcla);
      enMezcla.set(id, { track: u.audio, nodo });
    }
  }
  setInterval(mezclar, 2000);
  // Si nadie ve una fuente hace rato (está en otra escena), no gastar procesador en mandarle video
  const ocultos = new Set();
  function actualizarActivo() {
    for (const v of usuarioActivo.viewers) { const p = peers.get(v); if (p) actualizar(p, usuarioActivo); }
  }
  // ---------- Quién está compartiendo pantalla (aunque no la estemos viendo) ----------
  // Solo se lee lo que Discord ya sabe; abrir la transmisión lo hace el usuario.
  let modulosLeidos = 0, proximoIntento = 0;
  let StreamStore = null, intentosStream = 0, transmiten = new Set(), comoTransmiten = '';
  function buscarStreamStore() {
    // Solo con alguien en la llamada (antes Discord no ha cargado esa parte), y cada vez más espaciado
    if (StreamStore || intentosStream > 12 || Date.now() < proximoIntento) return;
    proximoIntento = Date.now() + 3000 * ++intentosStream;
    try {
      const reqs = [];   // puede responder más de un cargador de módulos
      window.webpackChunkdiscord_app.push([[Symbol('dbridge')], {}, (r) => { reqs.push(r); }]);
      window.webpackChunkdiscord_app.pop();
      const modulos = reqs.flatMap((r) => Object.values(r?.c || {}));
      modulosLeidos = modulos.length;
      for (const m of modulos) {
        const e = m?.exports;
        if (!e || typeof e !== 'object' && typeof e !== 'function') continue;
        let cands = [e];
        try { for (const k of Object.keys(e)) { try { cands.push(e[k]); } catch (_) {} } } catch (_) {}
        for (const x of cands) {
          try {
            // Algunos módulos responden que sí a cualquier nombre: comprobar que devuelva una lista
            if (x && typeof x.getAnyStreamForUser === 'function' && typeof x.getAllApplicationStreams === 'function'
              && Array.isArray(x.getAllApplicationStreams())) { StreamStore = x; return; }
          } catch (_) {}
        }
      }
    } catch (_) {}
  }
  // Respaldo: los datos de cada participante visible en la ventana
  function transmitenPorReact() {
    const r = new Set();
    try {
      for (const el of document.querySelectorAll('[class*="voiceUser"],[class*="tile"],[class*="participant"]')) {
        const k = Object.keys(el).find((x) => x.startsWith('__reactFiber$'));
        let f = k && el[k];
        for (let i = 0; f && i < 20; i++, f = f.return) {
          const p = f.memoizedProps;
          if (!p || typeof p !== 'object') continue;
          const vs = p.voiceState || p.participant?.voiceState;
          if (vs?.selfStream) r.add(String(vs.userId || p.user?.id || p.participant?.user?.id));
          const st = p.stream || p.participant?.stream;
          if (st?.ownerId) r.add(String(st.ownerId));
        }
      }
    } catch (_) {}
    return r;
  }
  function revisarTransmisiones() {
    const gente = [...users].filter(([id, u]) => !esPantalla(id) && u.enLlamada !== false).map(([id]) => id);
    if (gente.length) buscarStreamStore();
    let r = new Set(), como = '';
    if (StreamStore) {
      como = 'store';
      for (const id of gente) {
        let sigue;
        try { sigue = !!StreamStore.getAnyStreamForUser(id); } catch (_) { continue; }
        if (sigue) r.add(id);
        revisarFin(id, sigue);
      }
    } else {
      como = 'interfaz';
      const vistos = transmitenPorReact();
      for (const id of gente) if (vistos.has(id)) r.add(id);
    }
    // Las que ya estamos viendo cuentan siempre
    for (const id of gente) if (viendoPantalla(id)) r.add(id);
    if (gente.length && como !== comoTransmiten) {
      comoTransmiten = como;
      diag(`aviso de pantalla compartida: se detecta por ${como} (modulos leidos ${modulosLeidos}, nombres por ${UserStore ? 'store' : 'interfaz'})`);
    }
    if (r.size !== transmiten.size || [...r].some((x) => !transmiten.has(x))) { transmiten = r; avisarPlugin(); }
  }
  // Si la persona deja de compartir, a veces Discord mantiene abierta la conexión (queda el aviso de
  // transmisión terminada) y la pista nunca se apaga: la fuente quedaba pegada mostrando la foto.
  function revisarFin(id, sigue) {
    const clave = `${id}-pantalla`, u = users.get(clave);
    if (!u) return;
    if (sigue) {
      u.enLista = true; u.faltas = 0;
      const e = pantallaActiva.get(clave);
      if (e?.porLista) { e.porLista = e.terminada = false; e.desde = Date.now(); revisarPantallas(); }
    } else if (u.enLista && ++u.faltas >= 2) {   // dos revisiones seguidas (2 a 4 s)
      u.enLista = false;
      if (pantallaActiva.get(clave)?.terminada) return;
      terminarPantalla(clave);
      pantallaActiva.get(clave).porLista = true;
      diag(`${u.name || clave}: dejo de compartir, pero Discord mantuvo la conexion abierta; se oculta igual`);
    }
  }
  function viendoPantalla(id) {
    const v = users.get(`${id}-pantalla`)?.video;
    return !!v && v.readyState === 'live' && !v.muted && !pantallaActiva.get(`${id}-pantalla`)?.terminada;
  }
  setInterval(revisarTransmisiones, 2000);

  // Avisar al plugin quién está, si tiene cámara y si habla (lo usan los rótulos con el nombre)
  function avisarPlugin() {
    const personas = [...users].filter(([, u]) => u.enLlamada !== false).map(([id, u]) => {
      const video = !!u.video && u.video.readyState === 'live' && !u.video.muted;
      const s = video ? u.video.getSettings() : {};
      return { id, nombre: u.name || nombreDe(idReal(id)) || '', video, habla: !prod.callar && !!users.get(idReal(id))?.voz?.habla,
        comparte: transmiten.has(id), viendo: !esPantalla(id) && viendoPantalla(id), ancho: s.width || 0, alto: s.height || 0 };
    });
    obs('CallVendorRequest', { vendorName: 'guestbridge', requestType: 'estado', requestData: { personas, activo: activo || '' } });
  }
  const estadoVoz = () => ({ callar: !!prod.callar, mezcla: !!prod.mezcla, espera: [...users.keys()].filter(enEspera), grabarEspera: !!prod.grabarEspera, hablan: hablan(), activo, borde: prod.borde ? prod.color : '' });
  function setProduccion(o) {
    const antes = prod.plantilla, mezclaAntes = !!prod.mezcla;
    const quienes = () => JSON.stringify([[...users.keys()].filter(enEspera), !!prod.grabarEspera]);
    const esperaAntes = quienes();
    Object.assign(prod, o || {});
    if (quienes() !== esperaAntes) {
      elegirActivo();
      mezclar();
      for (const [id, u] of users) {
        for (const v of u.viewers) { const p = peers.get(v); if (p) actualizar(p, u); }
        asegurarFuente(id);
      }
      revisarPantallas(true);
      ordenar();
    }
    anunciar();
    if (!!prod.mezcla !== mezclaAntes) {
      mezclar();
      actualizarActivo();
      log(prod.mezcla ? 'audio: una sola mezcla en Hablante activo' : 'audio: separado por persona');
      if (prod.plantilla === antes) ordenar();
    }
    if (prod.plantilla !== antes) cambiarPlantilla();
  }
  // Reloj de 100 ms. Con la ventana minimizada el navegador puede frenar los relojes de la página;
  // los de un Worker no. Si Discord no permite crear el Worker, se usa el normal.
  let reloj = null;
  const usarRelojNormal = () => { if (reloj !== 'normal') { reloj = 'normal'; setInterval(revisarVoces, 100); log('reloj de voz: normal'); } };
  try {
    const w = new Worker(URL.createObjectURL(new Blob(['setInterval(() => postMessage(0), 100)'], { type: 'text/javascript' })));
    w.onmessage = () => { if (!reloj) { reloj = 'worker'; log('reloj de voz: worker'); } if (reloj === 'worker') revisarVoces(); };
    w.onerror = usarRelojNormal;
    setTimeout(() => { if (!reloj) usarRelojNormal(); }, 3000);
  } catch (_) { usarRelojNormal(); }

  // ---------- 2) Canal de control: mensajes + peticiones a OBS ----------
  let ws, ready = false;
  const cola = [];
  const espera = new Map(); // requestId -> resolve
  function conectar() {
    try { ws = new OrigWS(`ws://127.0.0.1:${PORT}/control?clave=${CLAVE}`); } catch (e) { return setTimeout(conectar, 3000); }
    ws.onmessage = (e) => {
      const m = JSON.parse(e.data);
      if (m.op === 2) {
        ready = true; log('conectado a OBS');
        cola.splice(0).forEach((f) => f());
        anunciar();
        for (const id of users.keys()) asegurarFuente(id);
      }
      else if (m.op === 5 && m.d.eventType === 'CustomEvent') recibir(m.d.eventData);
      else if (m.op === 7) { const r = espera.get(m.d.requestId); if (r) { espera.delete(m.d.requestId); r(m.d); } }
    };
    ws.onclose = () => { ready = false; setTimeout(conectar, 2000); };
    ws.onerror = () => {};
  }
  function obs(requestType, requestData = {}) {
    return new Promise((resolve) => {
      const go = () => {
        const requestId = 'r' + Math.random().toString(36).slice(2);
        espera.set(requestId, resolve);
        ws.send(JSON.stringify({ op: 6, d: { requestType, requestId, requestData } }));
        setTimeout(() => { if (espera.delete(requestId)) resolve({ requestStatus: { result: false, code: -1 } }); }, 5000);
      };
      ready ? go() : cola.push(go);
    });
  }
  // Queda en el registro de OBS como [diag]
  const diag = (texto) => { obs('CallVendorRequest', { vendorName: 'guestbridge', requestType: 'diag', requestData: { texto } }); };
  function enviar(data) {
    // El plugin lo reparte tal cual a las fuentes (tiene que empezar con {"op":5, )
    if (ready) ws.send(JSON.stringify({ op: 5, d: { eventType: 'CustomEvent', eventData: { app: 'dbridge', from: 'capture', ...data } } }));
  }

  // ---------- 3) Fuentes automáticas en OBS ----------
  let escenaLista = null;
  const escenasListas = new Map();
  function asegurarEscena(nombre = ESCENA) {
    if (!escenasListas.has(nombre)) escenasListas.set(nombre, obs('CreateScene', { sceneName: nombre })); // si ya existe, da error y da igual
    return escenasListas.get(nombre);
  }
  const escenaDe = (id) => (esPantalla(id) && modoPantallas === 'otra' ? ESCENA_PANTALLAS : ESCENA);
  async function itemsDe(escena) {
    const r = await obs('GetSceneItemList', { sceneName: escena });
    return r.responseData?.sceneItems || [];
  }
  // Que la fuente esté en esa escena (sin duplicarla)
  async function ponerEnEscena(fuente, escena) {
    await asegurarEscena(escena);
    if ((await itemsDe(escena)).some((it) => it.sourceName === fuente)) return;
    await obs('CreateSceneItem', { sceneName: escena, sourceName: fuente, sceneItemEnabled: true });
    porColocar.add(fuente);
  }
  async function quitarDeEscena(fuente, escena) {
    for (const it of await itemsDe(escena)) if (it.sourceName === fuente) await obs('RemoveSceneItem', { sceneName: escena, sceneItemId: it.sceneItemId });
  }
  const creando = new Set();
  async function asegurarFuente(id) {
    const u = users.get(id);
    if (!u || creando.has(id)) return;
    if (enEspera(id) && !prod.grabarEspera) return;   // su fuente se crea al salir al aire
    let nombre = nombreDe(idReal(id));
    if (!nombre && !u.esperoNombre) {          // dar unos segundos a la interfaz para mostrar el nombre
      u.esperoNombre = true;
      setTimeout(() => asegurarFuente(id), 3000);
      return;
    }
    nombre = limpiar(nombre || idReal(id));
    const deseado = esPantalla(id) ? `Discord – ${nombre} ${NOMBRES.sufijo}` : `Discord – ${nombre}`;
    if (u.fuente === deseado) { mantenerDiscordDespierto(); return; }
    creando.add(id);
    try {
      const escena = escenaDe(id);
      await asegurarEscena(escena);
      const titulo = esPantalla(id) ? `${nombre} ${NOMBRES.sufijo}` : nombre;
      const url = `${PERSONA}?user=${id}&name=${encodeURIComponent(titulo)}`;
      const [ancho, alto] = esPantalla(id) ? [1920, 1080] : [1280, 720];
      const settings = { url, width: ancho, height: alto, reroute_audio: !prod.mezcla, shutdown: false, restart_when_active: false, ...FPS };

      if (!u.fuente) u.fuente = await buscarFuenteDe(id);   // reserva: ¿ya existe una fuente para este ID?
      if (u.fuente && u.fuente !== deseado) {
        // ya existía con otro nombre (por ejemplo el ID) → renombrar
        const r = await obs('SetInputName', { inputName: u.fuente, newInputName: deseado });
        if (r.requestStatus?.result) { u.fuente = deseado; u.name = nombre; log(`fuente renombrada: ${deseado}`); await ponerEnEscena(deseado, escena); ordenar(); return; }
      }
      const r = await obs('CreateInput', {
        sceneName: escena, inputName: deseado, inputKind: 'browser_source',
        inputSettings: settings, sceneItemEnabled: true,
      });
      if (r.requestStatus?.result) { log(`fuente creada: ${deseado}`); mantenerDiscordDespierto(); }
      else if (r.requestStatus?.code === 601) {                       // ya existe → reservada, solo actualizar
        await obs('SetInputSettings', { inputName: deseado, inputSettings: settings, overlay: true });
        await ponerEnEscena(deseado, escena);
        log(`fuente existente reutilizada: ${deseado}`);
        mantenerDiscordDespierto();
      } else { log('no se pudo crear la fuente', r.requestStatus); return; }
      u.fuente = deseado; u.name = nombre;
      porColocar.add(deseado);
      ordenar();
    } finally { creando.delete(id); }
  }
  // Busca una fuente "Discord – …" cuya URL sea de este usuario (reserva entre sesiones, en cualquier escena)
  async function buscarFuenteDe(id) {
    const lista = await obs('GetInputList', { inputKind: 'browser_source' });
    for (const it of lista.responseData?.inputs || []) {
      if (!it.inputName.startsWith('Discord – ')) continue;
      const st = await obs('GetInputSettings', { inputName: it.inputName });
      if ((st.responseData?.inputSettings?.url || '').includes(`user=${id}&`)) return it.inputName;
    }
    return null;
  }
  // La fuente de Discord debe estar activa para que la captura siga corriendo:
  // la agregamos a la escena "GuestBridge", fuera del lienzo y silenciada.
  let despertado = false;
  async function mantenerDiscordDespierto() {
    if (window.__DBRIDGE_PLUGIN) return;   // plugin: Discord vive en su propia ventana, no en una fuente
    if (despertado) return;
    despertado = true;
    const inputs = await obs('GetInputList', { inputKind: 'browser_source' });
    let discord = null;
    for (const i of inputs.responseData?.inputs || []) {
      const st = await obs('GetInputSettings', { inputName: i.inputName });
      if ((st.responseData?.inputSettings?.url || '').includes('discord.com')) { discord = i.inputName; break; }
    }
    if (!discord) { log('no encontré la fuente de Discord para mantenerla activa'); return; }
    const lista = await obs('GetSceneItemList', { sceneName: ESCENA });
    let item = (lista.responseData?.sceneItems || []).find((x) => x.sourceName === discord);
    if (!item) {
      const r = await obs('CreateSceneItem', { sceneName: ESCENA, sourceName: discord, sceneItemEnabled: true });
      item = { sceneItemId: r.responseData?.sceneItemId };
    }
    const vs = await obs('GetVideoSettings');
    const W = vs.responseData?.baseWidth || 1920;
    if (item.sceneItemId != null) {
      await obs('SetSceneItemTransform', { sceneName: ESCENA, sceneItemId: item.sceneItemId,
        sceneItemTransform: { positionX: W + 200, positionY: 0, alignment: 5 } });   // fuera del lienzo
    }
    await obs('SetInputMute', { inputName: discord, inputMuted: true });
    log(`"${discord}" agregada a "${ESCENA}" fuera del lienzo y silenciada`);
  }

  // ---------- Plantillas de la escena principal ----------
  // "cuadricula": todos iguales; "hablante": hablante activo grande y los demás en una fila abajo;
  // "lateral": hablante activo grande y los demás en una columna a la derecha.
  // Mientras haya una pantalla compartida, ella ocupa el lugar grande y el hablante activo se oculta.
  const FUENTE_ACTIVO = NOMBRES.activo;
  const conHablante = () => prod.plantilla === 'hablante' || prod.plantilla === 'lateral';
  async function buscarActivo() {        // por su dirección, por si el usuario le cambió el nombre
    const lista = await obs('GetInputList', { inputKind: 'browser_source' });
    for (const it of lista.responseData?.inputs || []) {
      const st = await obs('GetInputSettings', { inputName: it.inputName });
      if (/persona\.html\?activo=1/.test(st.responseData?.inputSettings?.url || '')) return it.inputName;
    }
    return null;
  }
  // Que la fuente "Hablante activo" exista y esté en la escena principal; devuelve su lugar en la escena
  async function itemActivo(crear) {
    let nombre = await buscarActivo();
    const enEscena = async () => (await itemsDe(ESCENA)).find((it) => it.sourceName === nombre);
    if (nombre && crear) await obs('SetInputSettings', { inputName: nombre, inputSettings: FPS, overlay: true });
    let it = nombre && await enEscena();
    if (it || !crear) return it || null;
    if (nombre) await ponerEnEscena(nombre, ESCENA);
    else {
      nombre = FUENTE_ACTIVO;
      await asegurarEscena(ESCENA);
      const r = await obs('CreateInput', { sceneName: ESCENA, inputName: nombre, inputKind: 'browser_source', sceneItemEnabled: true,
        inputSettings: { url: `${PERSONA}?activo=1&name=Hablante%20activo`, width: 1920, height: 1080, reroute_audio: !!prod.mezcla, shutdown: false, restart_when_active: false, ...FPS } });
      if (!r.requestStatus?.result) { log('no se pudo crear "Hablante activo"', r.requestStatus); return null; }
      porColocar.add(nombre);
      log(`fuente creada: ${nombre}`);
    }
    return (await enEscena()) || null;
  }
  const verItem = async (it, visible) => {
    if (it.sceneItemEnabled !== visible) await obs('SetSceneItemEnabled', { sceneName: ESCENA, sceneItemId: it.sceneItemId, sceneItemEnabled: visible });
  };
  function cambiarPlantilla() {
    log(`plantilla: ${prod.plantilla}`);
    ordenar(true);   // elegir una plantilla acomoda todo, aunque el acomodo automático esté apagado
  }

  // La plantilla se cambió con Discord cerrado: acomodar todo la primera vez
  let ordenando = null, forzarOrden = !!prod.forzar;
  const esFuentePantalla = (nombre) => nombre.endsWith(` ${NOMBRES.sufijo}`);
  function cuadricula(items, x0, y0, w, h) {
    const cols = Math.ceil(Math.sqrt(items.length)), filas = Math.ceil(items.length / cols);
    const cw = w / cols, ch = h / filas;
    return items.map((it, i) => [it, x0 + (i % cols) * cw, y0 + Math.floor(i / cols) * ch, cw, ch]);
  }
  // Lo grande más las cámaras chicas: en una fila abajo ("hablante") o en una columna a la derecha
  function grandeYChicas(grandes, chicas, W, H) {
    if (!chicas.length) return cuadricula(grandes, 0, 0, W, H);
    if (prod.plantilla === 'hablante') {
      const alto = Math.round(H * 0.22), w = Math.min(W / chicas.length, alto * 16 / 9), h = w * 9 / 16;
      const x0 = (W - w * chicas.length) / 2, y = H - alto + (alto - h) / 2;
      return [...cuadricula(grandes, 0, 0, W, H - alto), ...chicas.map((it, i) => [it, x0 + i * w, y, w, h])];
    }
    const ancho = Math.round(W * 0.75), w = W - ancho, h = Math.min(H / chicas.length, w * 9 / 16);
    const y0 = (H - h * chicas.length) / 2;
    return [...cuadricula(grandes, 0, 0, ancho, H), ...chicas.map((it, i) => [it, ancho, y0 + i * h, w, h])];
  }
  function ordenar(forzar = false) {                                   // acomodo automático
    if (forzar === true) forzarOrden = true;
    clearTimeout(ordenando);
    ordenando = setTimeout(async () => {
      const todo = autoOrden || forzarOrden;
      forzarOrden = false;
      const vs = await obs('GetVideoSettings');
      const W = vs.responseData?.baseWidth || 1920, H = vs.responseData?.baseHeight || 1080;
      const esperan = new Set([...users].filter(([id, u]) => u.fuente && enEspera(id)).map(([, u]) => u.fuente));
      const nuestras = (lista) => lista.filter((i) => !esperan.has(i.sourceName) && i.inputKind === 'browser_source' && i.sourceName.startsWith('Discord – ') && i.sceneItemEnabled !== false);
      const mover = (escena, it, x, y, w, h) => obs('SetSceneItemTransform', {
        sceneName: escena, sceneItemId: it.sceneItemId,
        sceneItemTransform: { positionX: x, positionY: y, alignment: 5,
          boundsType: 'OBS_BOUNDS_SCALE_INNER', boundsWidth: w, boundsHeight: h, boundsAlignment: 0 },
      });
      const colocar = async (escena, cajas) => {
        if (todo) { cajas.forEach(([it, x, y, w, h]) => mover(escena, it, x, y, w, h)); return; }
        // Orden del usuario: no tocar las que ya tienen lugar; cada nueva va al primer hueco libre
        const nuevas = cajas.filter(([it]) => porColocar.has(it.sourceName));
        if (!nuevas.length) return;
        const ocupado = [];
        for (const [it] of cajas) {
          if (porColocar.has(it.sourceName)) continue;
          const t = (await obs('GetSceneItemTransform', { sceneName: escena, sceneItemId: it.sceneItemId })).responseData?.sceneItemTransform;
          if (!t) continue;
          const w = t.boundsWidth || t.width, h = t.boundsHeight || t.height;
          ocupado.push([t.positionX, t.positionY, w, h]);
        }
        const libre = ([, x, y, w, h]) => !ocupado.some(([ox, oy, ow, oh]) =>
          x + w / 2 >= ox && x + w / 2 < ox + ow && y + h / 2 >= oy && y + h / 2 < oy + oh);
        const usados = new Set();
        for (const caja of nuevas) {
          // Su propio lugar si está libre; si no, el primer hueco libre; si no hay, su lugar igual
          let destino = libre(caja) && !usados.has(caja) ? caja : cajas.find((c) => libre(c) && !usados.has(c)) || caja;
          usados.add(destino);
          const [, x, y, w, h] = destino;
          ocupado.push([x, y, w, h]);
          mover(escena, caja[0], x, y, w, h);
        }
      };

      // Escena principal
      const items = nuestras(await itemsDe(ESCENA));
      const pantallas = items.filter((i) => esFuentePantalla(i.sourceName));
      const camaras = items.filter((i) => !esFuentePantalla(i.sourceName));
      let grandes = pantallas;
      // Sacarlo de la vista. Si lleva la mezcla de voces no se puede ocultar (callaría): va fuera del lienzo
      const apartar = async (it) => {
        await verItem(it, !!prod.mezcla);
        if (prod.mezcla) await mover(ESCENA, it, W + 200, 0, 320, 180);
      };
      if (!conHablante() || !items.length) {
        // En cuadrícula, o sin nadie en la escena, el hablante activo no va
        const it = await itemActivo(!!prod.mezcla && items.length > 0);
        if (it) { if (items.length) await apartar(it); else await verItem(it, false); }
      } else {
        const it = await itemActivo(true);
        if (it) {
          if (!pantallas.length) { await verItem(it, true); grandes = [it]; }
          else if (todo) await apartar(it);
        }
      }
      if (grandes.length) await colocar(ESCENA, grandeYChicas(grandes, camaras, W, H));
      else if (items.length) await colocar(ESCENA, cuadricula(items, 0, 0, W, H));

      // Escena de pantallas (si se usa)
      const enOtra = nuestras(await itemsDe(ESCENA_PANTALLAS));
      if (enOtra.length) await colocar(ESCENA_PANTALLAS, cuadricula(enOtra, 0, 0, W, H));
      porColocar.clear();
    }, 500);
  }

  // ---------- Pantallas compartidas que terminan ----------
  // En la escena principal ("misma"), una pantalla que terminó (dejó de compartir o dejé de verla)
  // se OCULTA (no se borra) y las cámaras recuperan el espacio; reaparece si vuelve.
  // En la escena de pantallas ("otra") se queda fija, como las cámaras.
  const pantallaActiva = new Map(); // clave -> { activa, desde }
  async function mostrarPantalla(fuente, visible) {
    for (const escena of [ESCENA, ESCENA_PANTALLAS]) {
      for (const it of await itemsDe(escena)) {
        if (it.sourceName === fuente && it.sceneItemEnabled !== visible)
          await obs('SetSceneItemEnabled', { sceneName: escena, sceneItemId: it.sceneItemId, sceneItemEnabled: visible });
      }
    }
  }
  async function revisarPantallas(forzar = false) {
    let cambio = false;
    for (const [id, u] of users) {
      if (!esPantalla(id) || !u.fuente) continue;
      const viva = !!u.video && u.video.readyState === 'live' && !u.video.muted;
      const e = pantallaActiva.get(id) || { activa: true, desde: Date.now() };
      if (viva) e.desde = Date.now();
      // Encender al instante; apagar solo tras ~5 s sin imagen (pantallas quietas mandan poco)
      const activa = !enEspera(id) && !e.terminada && (viva || Date.now() - e.desde < 5000);
      const visible = modoPantallas === 'otra' ? !enEspera(id) : activa;
      if (forzar || activa !== e.activa || e.visible !== visible) {
        e.activa = activa;
        if (e.visible !== visible || forzar) {
          e.visible = visible;
          await mostrarPantalla(u.fuente, visible);
          log(`pantalla ${u.fuente}: ${visible ? 'visible' : 'oculta (terminó)'}`);
          cambio = true;
        }
      }
      pantallaActiva.set(id, e);
    }
    if (cambio) ordenar();
  }
  setInterval(() => revisarPantallas(), 2000);
  // Señal directa: la conexión de esa pantalla se cerró -> ocultar al instante
  function terminarPantalla(clave) {
    const e = pantallaActiva.get(clave) || { activa: true, desde: 0 };
    e.terminada = true;
    pantallaActiva.set(clave, e);
    log(`transmisión terminada: ${clave}`);
    revisarPantallas();
  }

  function setAutoOrden(v) {
    autoOrden = !!v;
    log(autoOrden ? 'acomodo automático activado' : 'acomodo automático desactivado (se respeta el orden del usuario)');
    if (autoOrden) ordenar();
  }

  // Cambiar desde el panel dónde van las pantallas compartidas: mueve las que ya existen
  async function setModoPantallas(modo) {
    modoPantallas = modo === 'otra' ? 'otra' : 'misma';
    const destino = modoPantallas === 'otra' ? ESCENA_PANTALLAS : ESCENA;
    const origen = modoPantallas === 'otra' ? ESCENA : ESCENA_PANTALLAS;
    const lista = await obs('GetInputList', { inputKind: 'browser_source' });
    for (const it of lista.responseData?.inputs || []) {
      if (!it.inputName.startsWith('Discord – ') || !esFuentePantalla(it.inputName)) continue;
      await ponerEnEscena(it.inputName, destino);
      await quitarDeEscena(it.inputName, origen);
    }
    log(`pantallas compartidas: ${modoPantallas === 'otra' ? `escena "${ESCENA_PANTALLAS}"` : `escena "${ESCENA}"`}`);
    await revisarPantallas(true);
    ordenar();
  }

  // Revisar nombres cada 5 s (por si la interfaz los muestra más tarde)
  setInterval(() => { for (const id of users.keys()) { const n = nombreDe(idReal(id)); if (n && limpiar(n) !== users.get(id).name) asegurarFuente(id); } }, 5000);

  // ---------- 4) Peers locales hacia cada persona.html ----------
  function actualizar(p, u) {
    const espera = p.user !== ACTIVO && enEspera(p.user);
    p.ta.sender.replaceTrack(((!espera || prod.grabarEspera) && u.audio) || null).catch(() => {});
    p.tv.sender.replaceTrack((!espera && !ocultos.has(p.viewer) && u.video) || null).catch(() => {});
  }
  const esperarICE = (pc) => new Promise((r) => {
    if (pc.iceGatheringState === 'complete') return r();
    pc.addEventListener('icegatheringstatechange', () => pc.iceGatheringState === 'complete' && r());
    setTimeout(r, 2000);
  });
  // Si la fuente pide dos veces seguidas, solo vale la ultima conexion: una oferta atrasada de la anterior
  // haria que la fuente soltara la buena y quedara muda ~25 s. Cada oferta lleva un numero y la respuesta
  // tiene que traer el mismo.
  let numOferta = 0;
  async function crearPeer(viewer, user) {
    ocultos.delete(viewer);
    const u = usuarioDe(user);
    if (!u) { pending.set(viewer, user); return; }
    cerrar(viewer);
    const pc = new OrigPC();
    const ta = pc.addTransceiver('audio', { direction: 'sendonly' });
    const tv = pc.addTransceiver('video', { direction: 'sendonly' });
    const p = { pc, viewer, user, ta, tv, oferta: ++numOferta };
    const vigente = () => peers.get(viewer) === p;
    peers.set(viewer, p);
    u.viewers.add(viewer);
    actualizar(p, u);
    pc.onconnectionstatechange = () => {
      log(`persona ${u.name || user}: ${pc.connectionState}`);
      if (['failed', 'closed'].includes(pc.connectionState) && vigente()) cerrar(viewer);
    };
    try { await pc.setLocalDescription(await pc.createOffer()); }
    catch (e) { if (vigente()) { log('no pude crear la oferta', e?.message); cerrar(viewer); } return; }
    try {
      const prm = tv.sender.getParameters();
      prm.encodings = prm.encodings?.length ? prm.encodings : [{}];
      prm.encodings[0].maxBitrate = 8_000_000;
      prm.degradationPreference = 'maintain-resolution';
      await tv.sender.setParameters(prm);
    } catch (e) {}
    await esperarICE(pc);
    if (!vigente()) return; // mientras tanto se pidio otra: esta ya no sirve
    enviar({ type: 'offer', viewer, user, oferta: p.oferta, silencio: !!prod.callar || (user === ACTIVO) !== !!prod.mezcla, sdp: pc.localDescription.sdp });
  }
  // Una fuente avisa que se ve poco fluida: anotar en el registro de OBS cómo está este lado
  async function diagnosticar(viewer) {
    const p = peers.get(viewer);
    if (!p) return;
    const foto = async () => {
      const r = { t: performance.now() };
      (await p.pc.getStats()).forEach((x) => {
        if (x.type === 'outbound-rtp' && x.kind === 'video') Object.assign(r, { enviados: x.framesSent, codificados: x.framesEncoded, ms: x.totalEncodeTime, limite: x.qualityLimitationReason, w: x.frameWidth, h: x.frameHeight, codecId: x.codecId });
        if (x.type === 'media-source' && x.kind === 'video') r.origen = x.framesPerSecond;
        if (x.type === 'codec' && x.mimeType?.startsWith('video')) (r.codecs ||= {})[x.id] = x.mimeType.slice(6);
        if (x.type === 'candidate-pair' && x.nominated) r.bwe = x.availableOutgoingBitrate;
      });
      return r;
    };
    try {
      const a = await foto();
      await new Promise((r) => setTimeout(r, 1000));
      const b = await foto(), s = (b.t - a.t) / 1000, n = b.codificados - a.codificados;
      const texto = `ventana de Discord -> ${usuarioDe(p.user)?.name || p.user}: de Discord llegan ${b.origen ?? '?'} fps, se envian ${((b.enviados - a.enviados) / s).toFixed(0)} fps a ${b.w}x${b.h}, `
        + `codificar ${n > 0 ? (1000 * (b.ms - a.ms) / n).toFixed(1) : '?'} ms/cuadro (${b.codecs?.[b.codecId] || '?'}), limite ${b.limite}, ancho de banda ${Math.round((b.bwe || 0) / 1000)} kbps, `
        + `ventana ${leerOculta?.call(document) ? 'OCULTA' : 'visible'}, reloj real ${s.toFixed(2)} s, ${peers.size} conexiones`;
      diag(texto);
    } catch (_) {}
  }
  function cerrar(viewer) {
    const p = peers.get(viewer);
    if (!p) return;
    peers.delete(viewer);
    usuarioDe(p.user)?.viewers.delete(viewer);
    try { p.pc.close(); } catch (e) {}
  }
  async function recibir(d) {
    if (!d || d.app !== 'dbridge' || d.from === 'capture') return;
    if (d.type === 'want') { enviar({ type: 'voz', ...estadoVoz() }); crearPeer(d.viewer, d.user); }
    else if (d.type === 'answer') {
      const p = peers.get(d.viewer);
      if (p && (d.oferta === undefined || d.oferta === p.oferta)) await p.pc.setRemoteDescription({ type: 'answer', sdp: d.sdp }).catch((e) => log('answer error', e));
    } else if (d.type === 'visible') {
      if (d.ver) ocultos.delete(d.viewer); else ocultos.add(d.viewer);
      const p = peers.get(d.viewer), u = p && usuarioDe(p.user);
      if (u) actualizar(p, u);
    }
    else if (d.type === 'lento') diagnosticar(d.viewer);
    else if (d.type === 'bye') cerrar(d.viewer);
    else if (d.type === 'list') anunciar();
  }

  // ---------- 5) Anunciar usuarios ----------
  function anunciar() {
    avisarPlugin();
    enviar({ type: 'users', ...estadoVoz(), visoresActivo: [...usuarioActivo.viewers], list: [...users].map(([id, u]) => ({
      id, sub: prod.nombres?.[id]?.[1] || '', name: ((prod.nombres?.[id]?.[0] || u.name || nombreDe(idReal(id)) || '') + (esPantalla(id) ? ` ${NOMBRES.sufijo}` : '')) || null,
      avatar: avatarDe(idReal(id)), visores: [...u.viewers], pantalla: esPantalla(id),
      audio: !!u.audio && u.audio.readyState === 'live',
      video: !!u.video && u.video.readyState === 'live' && !u.video.muted,
    })) });
  }
  setInterval(anunciar, 5000);

  // Botón "Limpiar fuentes" del panel: OBS ya borró las fuentes; olvidar a quienes no están
  // y volver a crear la fuente de quienes siguen en la llamada.
  function reiniciar() {
    for (const [id, u] of [...users]) {
      for (const v of [...u.viewers]) cerrar(v);
      const vivo = (t) => t && t.readyState === 'live';
      if (u.enLlamada === false || (!vivo(u.audio) && !vivo(u.video) && !u.enLlamada)) { users.delete(id); continue; }
      u.fuente = null; u.esperoNombre = false;
    }
    log(`fuentes reiniciadas: ${users.size} participante(s) en la llamada`);
    for (const id of users.keys()) asegurarFuente(id);
    setTimeout(ordenar, 1500);
    anunciar();
  }

  window.dbridge = {
    users, peers, ordenar, reiniciar, setModoPantallas, setAutoOrden, setProduccion,
    voz: () => console.table([...users].map(([id, u]) => ({ id, nombre: u.name, habla: !!u.voz?.habla, nivel: Math.round(u.voz?.nivel ?? -100), activo: id === activo, reloj }))),
    nombres: () => { intentos = 0; buscarStores(); console.table([...users.keys()].map((id) => ({ id, nombre: nombreDe(id), UserStore: !!UserStore, GuildMemberStore: !!GuildMemberStore }))); },
    lista: () => console.table([...users].map(([id, u]) => ({ id, nombre: u.name, fuente: u.fuente, audio: !!u.audio, video: !!u.video, visores: u.viewers.size }))),
  };
  conectar();
  log('v2 lista. Escribe dbridge.lista() para ver los usuarios.');
})();
