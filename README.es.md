<p align="center"><img src="themes/Default/mumble.png" width="160" alt="Logotipo de la alianza"></p>

<h1 align="center">frtble</h1>

<p align="center">El cliente de voz de la alianza para macOS y Windows, basado en Mumble.</p>

<p align="center"><a href="README.md">中文</a> · <a href="README.en.md">English</a> · <a href="README.ja.md">日本語</a> · <a href="README.ru.md">Русский</a> · Español · <a href="README.fr.md">Français</a> · <a href="README.ko.md">한국어</a></p>

![Ventana principal](screenshots/main-en.png)

frtble es un fork del [Mumble original](https://github.com/mumble-voip/mumble), mejorado para las flotas de la alianza. Se conecta a servidores Mumble normales y permite hablar con quienes usan el cliente original.

## Instalación

Descarga la última versión desde [Releases](https://github.com/deletexiumu/frt-mumble/releases/latest).

| Sistema | Archivo | Requisitos |
| --- | --- | --- |
| macOS | `frtble-<versión>.dmg` | Chip de Apple, macOS 15 o posterior |
| Windows | `frtble-<versión>-windows-x64.zip` | Windows 10 u 11 de 64 bits |

- **macOS**: abre la imagen de disco y arrastra frtble a Aplicaciones. La aplicación no está certificada por Apple. Si macOS bloquea el primer inicio, elige «Abrir igualmente» en Ajustes del Sistema > Privacidad y seguridad.
- **Windows**: no hace falta instalarlo. Descomprime el zip en una carpeta en la que puedas escribir (por ejemplo `D:\frtble`, no en Program Files) y ejecuta el `mumble.exe` que contiene. No tiene firma comercial, así que si aparece el aviso de SmartScreen elige «Más información > Ejecutar de todas formas». No afecta al Mumble original. Las actualizaciones solo descargan lo que ha cambiado, sin instalador y sin permisos de administrador. Una copia instalada con el instalador de la 1.6 o anterior se traslada a `%LOCALAPPDATA%\Programs\frtble` con su siguiente actualización.

Los servidores favoritos, los certificados y los ajustes del Mumble original se conservan tal cual. A partir de ahí, las versiones nuevas se descargan en segundo plano y se instalan al salir de frtble.

## Diferencias con el Mumble original

Estos son los cambios principales. Todas las mejoras y los errores corregidos, con la versión en que llegaron, están en la [lista completa de diferencias](docs/vs-mumble.en.md) (en inglés).

### Canales y mensajes

- **Sabes siempre dónde estás**: una barra encima de la lista muestra tu canal actual y los que escuchas. También aparecen marcados en la lista.
- **Los canales no se despliegan solos**: al principio solo se despliegan los canales que te afectan. Lo que despliegas o pliegas se recuerda para cada servidor.
- **Canales habituales con un clic**: marca canales como favoritos o elige entre los que más visitas o escuchas.
- **Los anuncios no se pierden**: el anuncio del servidor queda fijo encima del registro. Las entradas y salidas que no te afectan se ocultan hasta que cambies al registro completo.
- **Los canales que escuchas se conservan**: al salir, reiniciar o volver a conectar, vuelven los canales que escuchabas con su volumen.
- Los resultados de búsqueda distinguen los canales con el mismo nombre.

### Voz y supresión de ruido

- RNNoise es la opción predeterminada. Es unas 4 veces más rápido que antes y su atenuación está limitada para que no se coma la voz.
- DeepFilterNet3 está disponible para entornos ruidosos.
- Los usuarios cuyo audio tiene eco o golpes fuertes se marcan automáticamente, y al pasar el ratón sobre su nombre se ve el motivo. Con el botón derecho puedes silenciarlos durante un tiempo; el silencio se quita solo.
- Los ruidos fuertes repentinos (un golpe en el micrófono, gritos, saturación, acoples) se atenúan en el mismo instante para proteger tus oídos, y nada suena más fuerte que un límite ajustable.

### Traducción en directo

- Traduce lo que dicen los demás mientras hablan, con el nombre de quien habla.
- Mantén pulsado un botón y habla para obtener texto y voz en otro idioma.
- Incluye un glosario de términos de EVE. Funciona con Gemini, OpenAI, Grok, Qwen y servicios propios, con tu propia clave de API. Más información en [Traducción en directo](docs/LiveTranslation.md) (en inglés).

### Overlay en el juego

- Vuelve a funcionar en macOS, sobre juegos en ventana o en ventana sin bordes.
- Se puede mover y cambiar de tamaño mientras juegas: deja el cursor sobre él y, de los botones que aparecen al lado, arrastra el del centro o haz clic en + y −. Los clics en cualquier otro sitio siguen llegando al juego. No funciona en pantalla completa exclusiva en Windows.
- Los usuarios se agrupan por canal, así ves de un vistazo en cuál se está hablando. La alianza al principio de los nombres se oculta para que el overlay sea más estrecho.
- El reloj y los FPS se activan por separado, cada uno con su fuente y color. Aparecen encima de la lista de usuarios y se mueven junto con ella.
- También muestra los FPS de los juegos en macOS, para lo que necesita el permiso de Grabación de pantalla.

### Errores corregidos

Se han corregido 34 errores del original, entre ellos los cierres inesperados cuando alguien se va o al desconectar, la falta de sonido tras enchufar unos auriculares o cambiar de dispositivo de audio, los canales plegados que se desplegaban solos, la pérdida de los canales escuchados al reiniciar y la necesidad de reiniciar para que funcione pulsar para hablar tras conceder el permiso. Consulta la [lista completa](docs/vs-mumble.en.md#bugs-of-the-original-that-are-fixed) (en inglés).

### Rendimiento

Medido en diciembre de 2026, ambas versiones con los mismos ajustes y en el mismo servidor de prueba (200 canales, 100 usuarios), en un Mac con Apple M4 Pro y un PC con Ryzen 9 9955HX3D y Windows 11.

| Medida | Mac antes | Mac después | Windows antes | Windows después |
| --- | --- | --- | --- | --- |
| CPU con conexión y sin hablar (de un núcleo) | 22% | 1,2% | 4,9% | 0,2% |
| Memoria | 69 MB | 73 MB | 45 MB | 51 MB |
| Arranque | 1,6 s | 1,2 s | 1,0 s | 1,0 s |
| RNNoise, un fotograma (10 ms de audio) | 470 µs | 107 µs | 354 µs | 78 µs |

### Actualizaciones

- Busca e instala las actualizaciones por sí solo. Las actualizaciones van firmadas. Se puede desactivar en Ajustes > Red.
- El botón de buscar actualizaciones, al final de la barra de herramientas, comprueba al momento si hay una versión nueva.

### Eliminado

- Solo quedan los clientes para macOS y Windows. Para el servidor o Linux, usa el [Mumble original](https://github.com/mumble-voip/mumble).
- La supresión de ruido de Speex. Los ajustes antiguos pasan a RNNoise.
- Las funciones que la alianza no usa: los plugins de juegos y el audio posicional, los backends de audio JACK, PortAudio y ASIO, la pantalla del Logitech G15 y las teclas G, los atajos de mandos de Xbox (los mandos siguen funcionando como dispositivos normales), la búsqueda de servidores en la red local y las estadísticas de uso anónimas y los informes de fallos que se enviaban al Mumble original.

## Compilación

Consulta las [instrucciones de compilación](docs/dev/build-instructions/README.md) y [Actualizaciones y versiones](docs/dev/updates.md) (en inglés).

## Origen y licencia

frtble se basa en [Mumble](https://www.mumble.info/) 1.7. Gracias a [todas las personas que han contribuido a Mumble](https://github.com/mumble-voip/mumble/graphs/contributors).

Se publica con la misma licencia BSD que el original. Los derechos de autor pertenecen a The Mumble Developers y a quienes han contribuido; el texto completo está en [LICENSE](LICENSE). El logotipo de la alianza no está cubierto por esa licencia.
