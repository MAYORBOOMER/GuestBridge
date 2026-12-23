# GuestBridge

**Cada persona de tu llamada de Discord, como una fuente separada en OBS Studio.**

[English](README.md) · [Manual](docs/manual.es.md) · [Descargar](https://github.com/MAYORBOOMER/GuestBridge/releases)

> **Beta.** Por ahora solo para Windows. Probado en OBS Studio 32.2 y 33.0, con dos invitados a la vez. Si algo falla, cuéntalo en [Issues](https://github.com/MAYORBOOMER/GuestBridge/issues).

![OBS Studio con dos invitados de Discord, cada uno como una fuente separada](docs/img/overview.png)

Usas Discord como siempre, en una ventana que se abre desde OBS. Cuando alguien entra a la llamada, su fuente aparece sola en OBS, con su nombre, su imagen y su propio audio.

## Léelo antes de instalar

- **No es un producto oficial de Discord.** GuestBridge abre la web de Discord dentro de OBS y le agrega sus propios scripts. Los Términos de Servicio de Discord no permiten clientes modificados, así que en teoría Discord podría sancionar tu cuenta. Úsalo bajo tu propia responsabilidad.
- **Está hecho con IA.** Yo lo diseñé, tomé las decisiones y lo probé en equipos reales. Casi todo el código lo escribió un asistente de IA (Claude, de Anthropic). El código está abierto para que cualquiera lo revise. Si sabes C++ o JavaScript, tu revisión es muy bienvenida.

## Qué hace

- **Una fuente por persona**, con su nombre, cámara y voz. Si tiene la cámara apagada, se ve su foto de perfil.
- **Pantallas compartidas** como fuentes aparte, con su audio.
- **Tu cámara, micrófono y pantalla, desde OBS hacia Discord.** Sin cámara virtual ni cable virtual.
- **Plantillas automáticas**: cuadrícula, hablante grande con una fila abajo o hablante grande con una columna al lado.
- **Hablante activo** como fuente, y un borde en quien está hablando.
- **Rótulos con el nombre**, siempre visibles o solo al empezar a hablar.
- **Sala de espera**: tú decides quién sale al aire.
- **Silencios rápidos con atajos**: silenciarte solo en Discord o silenciar toda la llamada.
- **Audio separado**: una pista de OBS por persona (hasta 5) y un archivo de audio por persona al grabar (WAV, FLAC o MP3).
- **Salida NDI® u OMT por persona.** OMT viene incluido. NDI necesita [DistroAV](https://github.com/DistroAV/DistroAV) y NDI Runtime.

| Hablante activo, rótulos y borde | Pantalla compartida con las cámaras abajo |
|---|---|
| ![Un hablante grande con su rótulo y dos invitados en una fila abajo](docs/img/speaker.png) | ![Una pantalla compartida grande con dos invitados abajo](docs/img/screen.png) |

El [manual](docs/manual.es.md) explica cada una.

## Instalar

Necesitas Windows de 64 bits y OBS Studio 31.1 o posterior.

1. Descarga el **Setup.exe** desde [Releases](https://github.com/MAYORBOOMER/GuestBridge/releases) y cierra OBS.
2. Ábrelo. El instalador no tiene firma digital, así que Windows puede avisar: *Más información → Ejecutar de todas formas*.
3. Abre OBS. El panel **GuestBridge** aparece solo. Si no, actívalo en el menú **Paneles**.

Si usas un OBS portable, elige **OBS portable** en el instalador y selecciona su carpeta. También hay un ZIP, por si prefieres copiar los archivos a mano.

## Primeros pasos

1. En el panel GuestBridge, pulsa **Abrir Discord** e inicia sesión.
2. En **Configuración → Enviar**, elige tu cámara y tu micrófono entre tus fuentes de OBS.
3. Entra a un canal de voz o a una llamada. Las fuentes aparecen en la escena **GuestBridge**.

## Privacidad

GuestBridge no tiene servidores propios ni recopila datos. La imagen y el audio pasan de la ventana de Discord a OBS dentro de tu computador. Inicias sesión en la página de Discord: el plugin no lee ni guarda tu contraseña.

Si activas NDI u OMT, la imagen y el audio de cada persona quedan disponibles para otros computadores de tu red local.

## Compilarlo

Necesitas Visual Studio 2022 con C++. La primera vez descarga los archivos de OBS que hacen falta.

```
cmake --preset windows-x64
cmake --build --preset windows-x64
```

macOS y Linux están planeados, pero aún no están listos.

## Licencia

GuestBridge es software libre bajo la [GPL, versión 2 o posterior](LICENSE). Incluye:

- [shine](https://github.com/toots/shine), codificador MP3 (LGPL-2)
- Las librerías de [Open Media Transport](https://github.com/openmediatransport) (MIT)
- El encabezado de la API de [obs-websocket](https://github.com/obsproject/obs-websocket) (GPL-2.0 o posterior)

Hecho a partir de la [plantilla de plugins de OBS](https://github.com/obsproject/obs-plugintemplate). NDI® es una marca registrada de Vizrt NDI AB. Discord es una marca de Discord Inc. Este proyecto no está afiliado a Discord ni al proyecto OBS.
