// ============================================================
// GuestBridge — silenciar la ventana de Discord (opcional)
// Si está activado, Discord no suena por su salida normal: las voces solo
// se oyen por las fuentes "Discord – Nombre" de OBS (que no dependen de esto).
// Controla los elementos <audio>/<video> y el audio web (AudioContext) de la página.
// ============================================================
(() => {
  if (window.__dbridgeAudio) return;
  window.__dbridgeAudio = true;

  let silenciar = !!window.__DBRIDGE_SILENCIAR;
  const log = (...a) => console.log('%c[DBridge-audio]', 'color:#FAA61A;font-weight:bold', ...a);

  // ---- 1) Elementos <audio> y <video> (incluye los creados con new Audio(), fuera de la página)
  const M = HTMLMediaElement.prototype;
  const dMuted = Object.getOwnPropertyDescriptor(M, 'muted');
  const elementos = new Set(); // WeakRef de cada elemento que llegó a sonar
  const recordar = (el) => { elementos.add(new WeakRef(el)); };
  const aplicar = (el) => {
    // Lo que Discord pidió (por ejemplo "ensordecer") se respeta; nosotros solo agregamos silencio
    const pedido = el.__dbridgeMuted ?? false;
    dMuted.set.call(el, silenciar || pedido);
  };
  Object.defineProperty(M, 'muted', {
    configurable: true,
    get() { return this.__dbridgeMuted ?? dMuted.get.call(this); },
    set(v) { this.__dbridgeMuted = !!v; aplicar(this); },
  });
  const play = M.play;
  M.play = function (...a) {
    recordar(this);
    aplicar(this);
    return play.apply(this, a);
  };

  // ---- 2) Audio web: todo lo que se conecta a los parlantes pasa por un volumen nuestro
  const volumenes = new WeakMap(); // AudioContext -> GainNode
  const contextos = new Set();     // WeakRef de cada AudioContext
  const conectar = AudioNode.prototype.connect;
  AudioNode.prototype.connect = function (destino, ...resto) {
    if (destino instanceof AudioDestinationNode) {
      const ctx = destino.context;
      let g = volumenes.get(ctx);
      if (!g) {
        g = ctx.createGain();
        g.gain.value = silenciar ? 0 : 1;
        conectar.call(g, destino);
        volumenes.set(ctx, g);
        contextos.add(new WeakRef(ctx));
      }
      return conectar.call(this, g, ...resto);
    }
    return conectar.call(this, destino, ...resto);
  };

  // ---- 3) Cambiar desde el panel de OBS
  window.__dbridgeSilenciar = (v) => {
    silenciar = !!v;
    for (const r of elementos) { const el = r.deref(); if (el) aplicar(el); else elementos.delete(r); }
    document.querySelectorAll('audio,video').forEach(aplicar);
    for (const r of contextos) {
      const ctx = r.deref();
      if (!ctx) { contextos.delete(r); continue; }
      const g = volumenes.get(ctx);
      if (g) g.gain.value = silenciar ? 0 : 1;
    }
    log(silenciar ? 'ventana de Discord silenciada (solo suenan las fuentes de OBS)' : 'ventana de Discord con sonido');
  };
  if (silenciar) log('ventana de Discord silenciada (solo suenan las fuentes de OBS)');
})();
