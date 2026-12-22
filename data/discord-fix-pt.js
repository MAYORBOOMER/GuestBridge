// ============================================================
// FIX: payload types distintos por sección (regresión Chromium 156.0.8072,
// WebRTC "Reclaim payload types in SdpPayloadTypeSuggester").
// Chrome ofrece H264 como PT 102 en mid 1 pero como PT 127 en mid 4.
// El servidor de Discord manda TODOS los videos con PT 102 → mid 4 no
// reconoce el códec y descarta los paquetes.
// Este script reescribe la OFERTA local para que todas las secciones de
// video usen los mismos PT que la primera (102 = H264, etc.).
// Pegar en la consola ANTES de unirse a la llamada.
// ============================================================
(() => {
  const dividir = (sdp) => { const p = sdp.split(/\r\n(?=m=)/); return [p[0], p.slice(1)]; };

  // PT -> clave del códec (nombre + fmtp; rtx usa la clave de su apt)
  const codecs = (s) => {
    const rtp = {}, fmtp = {};
    for (const [, pt, n] of s.matchAll(/^a=rtpmap:(\d+) ([^\r\n]+)/gm)) rtp[pt] = n.toLowerCase();
    for (const [, pt, f] of s.matchAll(/^a=fmtp:(\d+) ([^\r\n]+)/gm)) fmtp[pt] = f;
    const base = (pt) => rtp[pt] ? rtp[pt] + '|' + (fmtp[pt] || '') : null;
    const clave = {};
    for (const pt in rtp) {
      if (rtp[pt].startsWith('rtx')) {
        const apt = ((fmtp[pt] || '').match(/apt=(\d+)/) || [])[1];
        clave[pt] = apt ? 'rtx>' + base(apt) : null;
      } else clave[pt] = base(pt);
    }
    return clave;
  };

  const arreglarOferta = (sdp) => {
    const [cab, medios] = dividir(sdp);
    const ref = medios.find(s => s.startsWith('m=video'));
    if (!ref) return { sdp, cambios: [] };
    const cRef = codecs(ref);
    const refPorClave = {};
    for (const pt in cRef) if (cRef[pt] && !(cRef[pt] in refPorClave)) refPorClave[cRef[pt]] = pt;

    const cambios = [];
    const nuevos = medios.map((s) => {
      if (!s.startsWith('m=video') || s === ref) return s;
      const c = codecs(s);
      const remap = {};
      for (const pt in c) { const d = refPorClave[c[pt]]; if (d && d !== pt) remap[pt] = d; }
      if (!Object.keys(remap).length) return s;
      // Evitar choques: si un PT destino ya lo usa otro códec en esta sección, darle el PT liberado
      const destinos = new Set(Object.values(remap));
      const libres = Object.keys(remap).filter(pt => !destinos.has(pt));
      for (const pt in c) if (destinos.has(pt) && !(pt in remap)) remap[pt] = libres.shift() ?? pt;
      const mid = (s.match(/^a=mid:(\S+)/m) || [])[1];
      cambios.push(`mid ${mid}: ` + Object.entries(remap).map(([a, b]) => `${a}→${b}`).join(', '));
      const r = (pt) => remap[pt] ?? pt;
      return s
        .replace(/^(m=video \d+ \S+ )([\d ]+)/m, (_, a, pts) => a + pts.split(' ').map(r).join(' '))
        .replace(/^a=(rtpmap|fmtp|rtcp-fb):(\d+)/gm, (_, k, pt) => `a=${k}:${r(pt)}`)
        .replace(/apt=(\d+)/g, (_, pt) => `apt=${r(pt)}`);
    });
    return { sdp: [cab, ...nuevos].join('\r\n'), cambios };
  };

  const P = RTCPeerConnection.prototype;

  // 1) Arreglar la oferta cuando Discord la crea
  const origCO = P.createOffer;
  P.createOffer = async function (...a) {
    const offer = await origCO.apply(this, a);
    const { sdp, cambios } = arreglarOferta(offer.sdp);
    if (cambios.length) console.log('%c[FixPT] Oferta corregida → ' + cambios.join(' | '), 'color:#3BA55C');
    return { type: offer.type, sdp };
  };

  // 2) Por si Discord llama setLocalDescription() sin argumentos (oferta implícita)
  const origSLD = P.setLocalDescription;
  P.setLocalDescription = async function (desc, ...rest) {
    if (!desc && this.signalingState === 'stable') desc = await this.createOffer();
    else if (desc?.type === 'offer' && desc.sdp) {
      const { sdp, cambios } = arreglarOferta(desc.sdp);
      if (cambios.length) { console.log('%c[FixPT] (SLD) ' + cambios.join(' | '), 'color:#3BA55C'); desc = { type: 'offer', sdp }; }
    }
    return origSLD.call(this, desc, ...rest);
  };

  console.log('%c[FixPT] Listo. Únete a la llamada con 2 cámaras.', 'color:#FAA61A;font-weight:bold');
})();
