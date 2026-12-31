# Multivoid

[English](../../README.md) · [Русский](ru.md) · [简体中文](zh-cn.md) · [Português (Brasil)](pt-br.md) · Español · [Deutsch](de.md) · [Français](fr.md)

**Multijugador para Voices of the Void.** Cooperativo listo para usar para un juego de un solo jugador en Unreal Engine 4.27, sin modificar ningún archivo original del juego.

[![Latest build](https://img.shields.io/github/v/release/VOTV-MP/Multivoid?include_prereleases&label=latest%20build&color=2ea44f&style=flat-square)](https://github.com/VOTV-MP/Multivoid/releases)&nbsp;&nbsp;
[![Discord](https://img.shields.io/badge/Discord-5865F2?style=flat-square&logo=discord&logoColor=white)](https://discord.gg/bA6tGBvGMN)&nbsp;&nbsp;
[![Support on Boosty](https://img.shields.io/badge/Support%20on%20Boosty-F15F2C?style=flat-square&logo=boosty&logoColor=white)](https://boosty.to/pelmentor)

Voices of the Void (VOTV) es un juego de un solo jugador sobre dirigir en soledad un observatorio de señales. Multivoid te permite jugarlo en compañía: alojas tu partida guardada y tus amigos entran en tu mundo. Está en **alpha**: las builds son prelanzamientos de desarrollo para la versión del juego **0.9.0n**.

## Descargar

Multivoid es gratuito y se publica en dos lugares:

- [**Thunderstore**](https://thunderstore.io/c/voices-of-the-void/p/Pelmentor/Multivoid/) (con r2modman o con el Thunderstore Mod Manager), o
- la [**página de Releases**](https://github.com/VOTV-MP/Multivoid/releases) de este repositorio.

Cada release la compila el CI público de este repositorio e indica el commit del que se compiló (`source:`) y el SHA-256 del zip.

## Instalar

Necesitas Voices of the Void 0.9.0n ([gratis en itch.io](https://mrdrnose.itch.io/votv)) en Windows, o en Linux mediante Proton.

1. Instala con **r2modman** (recomendado: configura el loader por ti) o a mano.
2. **Haz una copia de seguridad de tus partidas guardadas.**
3. Inicia el juego. En el menú principal aparece un botón **Join a game**.

Instalación manual, actualización, Linux (Proton), solución de problemas y desinstalación: [docs/install.md](../install.md).

## Jugar

- **Alojar:** en el menú principal entra en **Start game**, elige una partida guardada y pulsa **Host this game (multiplayer)**. Si quieres un mundo nuevo, créalo antes con New game. Tú fijas el límite de jugadores, incluido tú: 2, 4 (el valor por defecto), 8 o 16.
- **Unirse:** **Join a game**, en el menú principal, abre el **navegador de servidores**. Elige ahí una partida o usa **Join by code** o **Join by IP** con la IP del anfitrión.
- **Master server and relay** viene activado, así que la lista de servidores, los códigos para unirse y conectarse sin abrir puertos funcionan desde el primer momento. Todo eso pasa por nuestro servidor, `master.multivoid.dev`, y nuestros relays, uno en EE. UU. y otro en Europa. Multivoid se conecta al servidor cuando se abre el navegador de servidores, cuando alojas una partida y cuando te unes a una desde la lista o con un código. Abrir el juego no establece esa conexión. El servidor:
  - mantiene la lista de partidas y te pone en contacto con el anfitrión;
  - responde a las comprobaciones de actualizaciones y de créditos.

  Cuando dos jugadores de una partida NAT traversal / relay no pueden conectarse directamente, uno de los relays retransmite su tráfico. No necesitas ninguna cuenta y no hay telemetría. El servidor y los relays guardan registros de conexión. Los registros del servidor incluyen direcciones IP, la clave que identifica tu copia del mod, los nombres de las partidas alojadas y a qué partida se ha unido alguien.
- **Qué muestra la lista sobre una partida:** su nombre (el apodo del anfitrión seguido de «'s game», si no escribe otro ni oculta su apodo), el nombre de la partida guardada, el día y el modo, la versión, el número de jugadores, la descripción del anfitrión y si tiene contraseña, trucos o contenido personalizado. También muestra los apodos de todos los que juegan y cuánto tiempo llevan, salvo que la partida tenga contraseña o el anfitrión desactive **Show the players of my game in the list** (Settings > Multiplayer: Hosting). Para que tu apodo no aparezca en las listas de jugadores, en la búsqueda por nombre ni en el nombre predeterminado de las partidas que alojes, desactiva **Show my name in server lists** (Settings > Multiplayer: Profile). Se aplica por completo a partir de la próxima partida que alojes o a la que te unas.
- **Quién puede averiguar una IP:** la lista nunca muestra ninguna. Pero la IP del anfitrión la puede averiguar cualquiera que intente unirse a una partida en modo Port forwarding (UDP). Lo mismo ocurre en modo NAT traversal / relay si el anfitrión no ha elegido **Relay only (hides your IP)** (Settings > Multiplayer: Connection > Route (ICE)). El anfitrión ve la IP de quien se conecta directamente. Cuando alojas una partida en modo NAT traversal / relay, tu PC hace ping a cada uno de nuestros relays (EE. UU., Europa) para elegir el más cercano, así que cada uno de ellos ve tu IP. Cuando te unes a una partida alojada en modo NAT traversal / relay, el relay que usa esa partida, en EE. UU. o en Europa, ve tu IP, aunque al final te conectes directamente.
- **Para desactivar Master server and relay:** Settings > Multiplayer: Connection > Master server and relay (el botón **Multiplayer** en los Settings del juego abre los ajustes del mod). Entonces Multivoid no contacta con ningún servidor, salvo que configures tu propio servidor maestro o abras el catálogo de modelos (más abajo). Join by IP sigue funcionando, en tu propia red o a través de una VPN LAN como Radmin, y también puedes crear una partida en modo **Port forwarding (UDP)** con **Show in the server browser** desmarcado. Si desactivas Master server and relay durante una partida, el cambio se aplica cuando esa partida termina.
- **Puertos:** para una partida en modo **NAT traversal / relay** basta con tener Master server and relay activado, sin configurar nada más: la lista de servidores pone en contacto a los jugadores, así que nadie tiene que redirigir puertos. En una partida en modo **Port forwarding (UDP)** tus amigos se conectan directamente al PC del anfitrión: el anfitrión redirige un puerto UDP a su PC, o juegan todos en la misma red, donde no hace falta redirigir nada. El modo se elige en Settings > Multiplayer: Connection > Connection type.
- **Fuera de la lista de servidores:** al crear la partida, desmarca **Show in the server browser** y solo la encontrarán los amigos que tengan tu código para unirse. Para que el código funcione, la partida registra igualmente su IP, su nombre (que por defecto lleva tu apodo, salvo que lo ocultes en las listas de servidores), su versión y su número de jugadores en nuestro servidor, pero no quién juega. Con Master server and relay desactivado no se envía nada a nuestro servidor y no hay código: crea una partida en modo Port forwarding (UDP), también con esa casilla desmarcada, y que tus amigos usen Join by IP en tu propia red o a través de una VPN LAN como Radmin.
- **Skins**, en el menú principal y en el de pausa, muestra una imagen de cada skin. En la pestaña **Model catalog** puedes buscar modelos de jugador de Half-Life, descargar uno y ponértelo al momento. Mientras usas el catálogo, el mod lee datos de GitHub, y GitHub ve tu dirección IP. Con **Convert a model** puedes convertir en skin un archivo `.mdl` que ya tengas.
- En el menú principal, **F1** abre el navegador de servidores. Dentro de un mundo, abre el menú de trucos, pero solo si has activado **Cheats** en Settings > Multiplayer: Co-op rules (viene desactivado). Con los trucos activados, **Home** enciende y apaga la cámara libre. **T** abre el chat y **F12** guarda una captura de pantalla. Estas teclas y las de voz se pueden cambiar en Settings > Binds. El chat de voz viene integrado.
- ¿Algo falló? Abre **Settings > Multiplayer: Help > Report a bug**: así se guarda un zip con los registros, en los que las direcciones de otros jugadores y tu carpeta de usuario se sustituyen por texto genérico. Abre una [issue en GitHub](https://github.com/VOTV-MP/Multivoid/issues/new) y adjunta el zip. Los informes de errores se aceptan solo en GitHub. Quien envíe un buen informe aparecerá en los créditos.

## Qué funciona

- **Jugadores que ves y oyes:** cuerpos completos con tus skins, animación, ragdolls, placas de nombre con salud, hambre y sueño, chat de texto y chat de voz 3D.
- **Unirse en cualquier momento:** quien entra recibe el mundo completo del anfitrión, incluso en mitad de un evento, de una descarga o de un trayecto.
- **Un mundo compartido:** objetos con física que recoges, llevas y lanzas; basura y montones; criaturas y NPC; eventos del mundo y clima; puertas, luces, interruptores, teclados numéricos y terminales; sueño, daño, comida; el ATV.
- **El trabajo con señales, en conjunto:** la antena parabólica, ping, captura de señal, descargas, decodificación, el deck de reproducción, unidades y racks, el portátil y la base de datos de señales.
- **La misma build para todos:** todos los jugadores de una partida necesitan la misma build de Multivoid. A quien tenga una build distinta se le explica el motivo antes de entrar; las builds antiguas siguen jugando entre sí, y las actualizaciones nunca se imponen.

Hasta dónde llega cada sistema: [docs/status.md](../status.md).

### Límites conocidos

- Los clientes aún no pueden construir: solo el anfitrión coloca, arregla o retira paredes, pósteres y clavos.
- Algunas explosiones aún no se comparten.
- El límite de 16 jugadores se ha probado con jugadores simulados; todavía no se ha jugado una sesión real con 16 jugadores.
- Multivoid funciona solo con la versión del juego 0.9.0n. La vista previa 0.10 no es compatible.

## Idiomas

La interfaz viene en inglés, ruso y chino, y usa el idioma que elijas en el juego. Cualquiera puede añadir otro o corregir alguno de estos, sin saber programar: [src/votv-coop/locale/README.md](../../src/votv-coop/locale/README.md).

## Cómo funciona

Multivoid es una DLL en una carpeta de mod UE4SS estándar. UE4SS solo la carga: la DLL no importa nada de él y aporta su propia reflexión, hooks, red e interfaz. Maneja las clases del propio juego mediante reflexión, así que no hay ediciones de assets ni archivos del juego reempaquetados.

El anfitrión tiene la autoridad sobre el mundo, el azar y las criaturas; el cliente indica lo que quiere hacer y el anfitrión lo ejecuta. La red transporta 14 flujos de pose y estado sin garantía de entrega, un flujo de voz y un canal con entrega garantizada y en orden, dividido en tres carriles de prioridad, con 314 tipos de mensaje.

Más: [docs/architecture.md](../architecture.md) (la visión general), [docs/rules.md](../rules.md) (qué ajustes decide el anfitrión y cuáles decides tú) y [docs/code-map.md](../code-map.md) (dónde está cada cosa). La versión es el par *versión del juego + número de build*, que se muestra en el juego como `Multivoid 0.9.0n b<N>`: [docs/release.md](../release.md).

## Compilar desde el código fuente

[BUILDING.md](../../BUILDING.md) cubre la toolchain local (Visual Studio, vcpkg) y la compilación desde un fork con GitHub Actions, sin necesidad de toolchain local. [CONTRIBUTING.md](../../CONTRIBUTING.md) recoge las normas para contribuir. Los pull requests son bienvenidos: si has mejorado Multivoid en un fork, envíalo aquí para que la mejora llegue a todos los jugadores.

**¿Fork o pull request?** Haz un fork de Multivoid si crees que puedes hacerlo mejor y puedes mantener un mod durante meses y años. Si no, envía un pull request. No tiene que ser perfecto: lo revisamos y completamos lo que falte.

## Hoja de ruta

Hacia dónde vamos:
- **El juego entero en compañía.** Cada criatura, evento y aparato igual para todos los jugadores, clientes que construyen en la base igual que el anfitrión y acceso a las cuevas, por ahora cerradas en cooperativo.
- **Un servidor que sigue encendido.** El juego funciona solo, sin nadie frente a la pantalla: los amigos entran y salen, y el mundo sigue ahí sin su anfitrión.
- **Servidores más grandes.** Más de los dieciséis jugadores de hoy, y las herramientas que un anfitrión necesita para mantener el orden entre tanta gente.
- **Voices of the Void 0.10,** en cuanto salga su versión estable. Hasta entonces, Multivoid se queda en la 0.9.0n.

## Sobre el proyecto

Descubrí VOTV en 2023, lo jugué durante semanas y vuelvo cada año para ver las novedades. Todas las veces fue una gran experiencia en solitario, y acabé queriendo compartirla.

Hago mods desde los diez años: pequeños proyectos de mapas en GTA:SA, luego un servidor de SA-MP con mi propio gamemode, servidores de Minecraft y mods a nivel de ensamblador con Cheat Engine. Proyectos como SA-MP y MTA me enseñaron cómo se añade el multijugador a un juego que nunca lo tuvo, y Multivoid sigue sus principios.

Yo diseño la arquitectura, dirijo el trabajo, lo pruebo y decido todo sobre cada release. El código se escribe con herramientas de IA (Claude), IDA mediante MCP y herramientas que leen el bytecode de Blueprint del juego. Todo el historial es público.

— Pelmentor

### Créditos

Todos los que han cambiado el mod, en código, informes o revisión, están en [docs/credits.md](../credits.md), con lo que hizo cada uno:

**Código:** [Ghezra](https://github.com/Ghezra) · [arigalit](https://github.com/arigalit) · [petmav](https://github.com/petmav) · [Shinobu2](https://github.com/Shinobu2) · [Wigard](https://github.com/wigarddev) · [Prys](https://github.com/prysthedev) · [rqwq](https://github.com/rqwq) · Tarangok · Marlore · [gust138](https://github.com/gust138) · [AwazonDotCom](https://github.com/AwazonDotCom) · [huoyan1231](https://github.com/huoyan1231) · [Slintchen](https://github.com/Slintchen) · [archhn0madd](https://github.com/archhn0madd) · hediiiqq · [ElvardFIC](https://github.com/ElvardFIC) y [AquaFishhh](https://github.com/AquaFishhh)

**Revisión y diseño:** Moddy ([Relay](https://github.com/modestimpala/Relay)) · SentientYeet

**Comunidad:** Mkola (Discord, vídeos y shorts) · [wootguy](https://github.com/wootguy) (el catálogo de modelos de jugador de Half-Life)

**Antecedentes, con agradecimiento:**
- [MTA:SA](https://github.com/multitheftauto/mtasa-blue): la arquitectura que sigue Multivoid (no se copia ningún código de MTA).
- [RE-UE4SS](https://github.com/UE4SS-RE/RE-UE4SS): el loader, la herramienta de desarrollo y los algoritmos de reflexión portados con atribución.
- VoidTogether: el primer intento de multijugador para VOTV, que estudiamos al diseñar este mod. No se tomó ningún código; cuando se usa una idea suya, el código indica su origen.

## Legal

Multivoid es un mod solo de hooks: no contiene código ni assets de Voices of the Void. El código está bajo la [Licencia MIT](../../LICENSE). Los textos de licencia de todos los componentes incluidos están en [THIRD-PARTY-NOTICES.md](../../THIRD-PARTY-NOTICES.md), también dentro del zip de la release. El pak opcional de skins iniciales (`scientists.pak`) es una conversión, hecha por la comunidad, de assets de juegos de terceros y no está cubierto por la licencia MIT. Multivoid no está afiliado a los autores de VOTV.
