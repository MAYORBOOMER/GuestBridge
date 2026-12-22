# Manual de GuestBridge

[English](manual.en.md) · [Volver a la portada](../README.es.md)

- [El panel](#el-panel)
- [Enviar: tu cámara, micrófono y pantalla](#enviar-tu-cámara-micrófono-y-pantalla)
- [Recibir: cómo oyes y ves la llamada](#recibir-cómo-oyes-y-ves-la-llamada)
- [Salidas: pistas, NDI y OMT](#salidas-pistas-ndi-y-omt)
- [Grabación de audio](#grabación-de-audio)
- [Producción: plantillas, hablante activo y sala de espera](#producción-plantillas-hablante-activo-y-sala-de-espera)
- [Rótulos](#rótulos)
- [Panel de invitados y silencios rápidos](#panel-de-invitados-y-silencios-rápidos)
- [Si algo falla](#si-algo-falla)

## El panel

- **Abrir Discord** abre la ventana de Discord. Inicia sesión ahí y úsalo como siempre.
- La **X de la ventana solo la minimiza**, así la llamada sigue. Para salir, usa **Cerrar Discord**.
- **Invitados** abre la lista de quienes están en la llamada.
- **Configuración** tiene todas las opciones de más abajo.
- **Limpiar fuentes de Discord** borra todas las fuentes "Discord – Nombre" y vuelve a crear las de quienes están en la llamada. **Deshacer limpieza** las devuelve.

La fuente de cada persona se recuerda. Si la mueves, la agrandas o le pones filtros, estará igual la próxima vez que esa persona entre.

## Enviar: tu cámara, micrófono y pantalla

Elige cualquier fuente o escena de OBS:

- **Mi cámara**: una fuente o una escena completa.
- **Mi micrófono**: una fuente de audio de OBS, con sus filtros. Si ya le quitas el ruido ahí, desactívalo en Discord para no hacerlo dos veces.
- **Mi pantalla** y **Audio de mi pantalla**: lo que ven los demás cuando pulsas *Compartir pantalla* en Discord.

En Discord, la única cámara y el único micrófono de la lista son **OBS – GuestBridge**.

## Recibir: cómo oyes y ves la llamada

- **Silenciar la ventana de Discord**: la llamada suena solo por OBS. Para oírla tú, activa la monitorización de las fuentes en *Editar → Propiedades avanzadas de audio*.
- **Aviso naranjo**: si Discord suena por tu equipo y OBS también captura el audio del escritorio, los invitados podrían oírse dobles en tu transmisión. Silencia una de las dos cosas.
- **Audio de los invitados**: separado por persona (recomendado) o una sola mezcla en *Hablante activo*. Con la mezcla no funcionan las pistas ni la grabación por persona.
- **Pantallas compartidas**: en la escena GuestBridge o en una escena propia. Para ver una, pulsa *Ver transmisión* en la ventana de Discord. GuestBridge puede avisarte cuando alguien empieza a compartir.
- **Acomodar las fuentes automáticamente**: desactívalo para conservar tu propio orden.

## Salidas: pistas, NDI y OMT

- **Pista de audio por persona**: cada una va además a su propia pista de OBS, de la 2 a la 6. Todos siguen en la pista 1. Para grabarlas, márcalas en *Ajustes → Salida → Avanzado → Grabación*.
- **NDI**: necesita DistroAV y NDI Runtime, los dos instalados.
- **OMT**: viene incluido. Solo gasta recursos mientras alguien lo recibe.

## Grabación de audio

Al grabar en OBS, GuestBridge puede guardar **un archivo de audio por persona**, sin límite de personas. No graba video por persona.

- Formatos: WAV de 24 bits, WAV de 32 bits flotante, FLAC y MP3.
- Los archivos quedan en una carpeta junto a tu grabación, con un archivo `marcas.txt` que dice dónde empieza cada uno.
- Los WAV llevan una marca de tiempo, para que un DAW o editor compatible los ubique sincronizados.

## Producción: plantillas, hablante activo y sala de espera

![La pestaña Producción, con OBS en inglés](img/settings.png)

- **Plantillas**: cuadrícula, hablante grande con una fila abajo o hablante grande con una columna al lado. Una pantalla compartida ocupa el lugar grande.
- **Hablante activo**: una fuente que muestra siempre a quien habla. Puedes agregarla a cualquier escena.
- **Borde**: rodea a quien está hablando. Puedes cambiar el color y la sensibilidad.
- **Sala de espera**: quienes llegan quedan en espera hasta que los pases al aire. Mientras tanto no se ven ni se oyen en OBS, pero en Discord todo sigue igual.

## Rótulos

Pueden estar siempre visibles o aparecer cuando alguien empieza a hablar. Puedes elegir la letra, los colores, la posición y una segunda línea para cada persona. También puedes usar como rótulo una fuente o escena tuya.

Elige dónde se ven: escena GuestBridge, otras escenas, NDI u OMT.

## Panel de invitados y silencios rápidos

![El panel de invitados, con una persona al aire y otra en espera](img/guests.png)

- **Al aire / En espera** para cada persona.
- **Mi voz llega a Discord**: te silencia solo en Discord. Tu transmisión te sigue oyendo.
- **Se oye la llamada**: silencia toda la llamada para ti, tu transmisión y tu grabación. Los demás no lo notan.

Los dos silencios tienen atajos en *Ajustes de OBS → Atajos*.

## Si algo falla

- **No aparece el panel**: actívalo en el menú *Paneles*.
- **Alguien quedó congelado o no aparece**: usa *Limpiar fuentes de Discord*.
- **La imagen va a saltos**: cada cámara usa procesador. Cierra otros programas o pide a alguien que apague su cámara.
- **Sigue fallando**: abre un [issue](https://github.com/MAYORBOOMER/GuestBridge/issues) con tu versión de OBS, lo que hiciste y el registro de OBS (*Ayuda → Archivos de registro*). **El registro puede tener nombres de personas de tu llamada y de tu equipo: revísalo antes.**

GuestBridge depende de la web de Discord. Si Discord la cambia, algo puede dejar de funcionar hasta que haya una actualización.
