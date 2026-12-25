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
3. Inicia el juego. En el menú principal aparece un botón **Multiplayer**.

Instalación manual, actualización, Linux (Proton), solución de problemas y desinstalación: [docs/install.md](../install.md).

## Jugar

- **Alojar:** Multiplayer y luego aloja tu partida guardada. Tú fijas el límite de jugadores, contándote a ti: 2 (el valor por defecto), 4, 8 o 16.
- **Unirse:** elige una partida en el **navegador de servidores** integrado o usa **Join by IP** con la dirección del anfitrión.
- **Sin conexión por defecto:** Multivoid no contacta ningún servidor, ni nuestro ni de nadie, hasta que actives **Online services** en Settings > Multiplayer: Connection. Para jugar en tu propia red, con Join by IP o a través de una VPN LAN como Radmin no hace falta nada más. Actívalo para la lista pública de servidores, mostrar en ella tu partida (una partida alojada se registra en la lista, oculta o visible, así que la lista conoce entonces su dirección; así funciona un código para unirse), unirte a través de nuestro relay sin abrir puertos y las comprobaciones de actualizaciones y de créditos. Una partida en curso mantiene sus conexiones hasta que termina. Join by code también usa la lista de servidores, así que necesita Online services.
- **Puertos:** una partida **Automatic** necesita Online services y ninguna otra configuración: la lista de servidores os presenta, así que nadie abre puertos. En una partida **Open port** tus amigos se conectan directamente al PC del anfitrión: el anfitrión redirige un puerto UDP hacia él, o jugáis todos en vuestra propia red, donde no hace falta redirigir nada.
- **Sin la lista de servidores:** crea una partida Open port en modo **Hidden**, y tus amigos usan Join by IP en tu propia red o a través de una VPN LAN como Radmin. Con Online services activado, una partida Open port oculta también registra su dirección, su nombre, su versión y su número de jugadores en la lista de servidores (sin nombres de jugadores) para que tus amigos puedan unirse con un código; con Online services desactivado, no se envía nada a nuestros servidores.
- **F1** abre la ventana de herramientas en un mundo y el navegador de servidores en el menú principal. **T** abre el chat y **F12** guarda una captura de pantalla. Estas teclas y las de voz se cambian en Settings > Binds. El chat de voz está integrado.
- ¿Algo falló? Abre **Settings > Multiplayer: Help > Report a bug**: guarda un zip con los registros, con las direcciones de otros jugadores y tu carpeta de usuario sustituidas por marcadores. Abre una [issue en GitHub](https://github.com/VOTV-MP/Multivoid/issues/new) y adjunta el zip. Los informes de errores se aceptan solo en GitHub. Los buenos informes se acreditan.

## Qué funciona

- **Jugadores que ves y oyes:** cuerpos completos con tus skins, animación, ragdolls, nameplates con ping, chat de texto y chat de voz 3D.
- **Unirse en cualquier momento:** quien entra recibe el mundo completo del anfitrión, incluso en mitad de un evento, de una descarga o de un trayecto.
- **Un mundo compartido:** props de física que recoges, llevas y lanzas; basura y montones; criaturas y NPC; eventos del mundo y clima; puertas, luces, interruptores, teclados numéricos y terminales; sueño, daño, comida; el ATV.
- **El trabajo con señales, en conjunto:** la antena parabólica, ping, captura de señal, descargas, decodificación, el deck de reproducción, unidades y racks, el portátil y la base de datos de señales.
- **La misma build para todos:** todos los jugadores de una partida necesitan la misma build de Multivoid. A quien tenga una build distinta se le explica el motivo antes de entrar; las builds antiguas siguen jugando entre sí, y las actualizaciones nunca se imponen.

Hasta dónde llega cada sistema: [docs/status.md](../status.md).

### Límites conocidos

- Los clientes aún no pueden construir: solo el anfitrión coloca, arregla o retira paredes, pósteres y clavos.
- Algunas explosiones aún no se comparten.
- El límite de 16 jugadores se ha probado con peers de carga; todavía no se ha jugado una sesión real con 16 jugadores.
- Multivoid funciona solo con la versión del juego 0.9.0n. La vista previa 0.10 no es compatible.

## Idiomas

Hoy se incluyen inglés y chino (parcial). Cualquiera puede traducir la interfaz, sin necesidad de programar: [src/votv-coop/locale/README.md](../../src/votv-coop/locale/README.md).

## Cómo funciona

Multivoid es una DLL en una carpeta de mod UE4SS estándar. UE4SS solo la carga: la DLL no importa nada de él y aporta su propia reflexión, hooks, red e interfaz. Maneja las clases del propio juego mediante reflexión, así que no hay ediciones de assets ni archivos del juego reempaquetados.

El anfitrión tiene la autoridad sobre el mundo, el azar y las criaturas; el cliente indica lo que quiere hacer y el anfitrión lo ejecuta. La red transporta 14 flujos no fiables de pose y estado, un flujo de voz y un canal fiable y ordenado en tres carriles de prioridad, con 297 tipos de mensaje.

Más: [docs/architecture.md](../architecture.md) (la visión general) y [docs/code-map.md](../code-map.md) (dónde está cada cosa). La versión es el par *versión del juego + número de build*, que se muestra en el juego como `Multivoid 0.9.0n b<N>`: [docs/release.md](../release.md).

## Compilar desde el código fuente

[BUILDING.md](../../BUILDING.md) cubre la toolchain local (Visual Studio, vcpkg) y la compilación desde un fork con GitHub Actions, sin necesidad de toolchain local. [CONTRIBUTING.md](../../CONTRIBUTING.md) es el reglamento para los cambios. Los pull requests son bienvenidos: si has mejorado Multivoid en un fork, envíalo aquí para que todos los jugadores lo reciban.

**¿Fork o pull request?** Haz un fork de Multivoid si crees que puedes hacerlo mejor y puedes mantener un mod durante meses y años. Si no, envía un pull request. No tiene que ser perfecto: lo revisamos y lo terminamos donde haga falta.

## Hoja de ruta

Hacia dónde vamos:
- **El juego entero en compañía.** Cada criatura, evento y aparato igual para todos los jugadores, clientes que construyen en la base igual que el anfitrión y acceso a las cuevas, por ahora cerradas en cooperativo.
- **Un servidor que sigue encendido.** El juego funciona solo, sin nadie frente a la pantalla: los amigos entran y salen, y el mundo sigue ahí sin su anfitrión.
- **Servidores más grandes.** Más de los dieciséis jugadores de hoy, y las herramientas que un anfitrión necesita para mantener el orden entre tanta gente.
- **Voices of the Void 0.10,** en cuanto salga su versión estable. Hasta entonces, Multivoid se queda en la 0.9.0n.

## Sobre el proyecto

Descubrí VOTV en 2023, lo jugué durante semanas y vuelvo cada año para ver las novedades. Cada partida fue una gran experiencia en solitario y al final quise compartirla.

Hago mods desde los diez años: pequeños proyectos de mapas en GTA:SA, luego un servidor de SA-MP con mi propio gamemode, servidores de Minecraft y mods a nivel de ensamblador con Cheat Engine. Proyectos como SA-MP y MTA me enseñaron cómo se añade el multijugador a un juego que nunca lo tuvo, y Multivoid sigue sus principios.

Yo diseño la arquitectura, dirijo el trabajo, lo pruebo y tomo todas las decisiones de cada release. El código se escribe con herramientas de IA (Claude), IDA mediante MCP y herramientas que leen el bytecode de Blueprint del juego. Todo el historial es público.

— Pelmentor

### Créditos

Todos los que han cambiado el mod, en código, informes o revisión, están en [docs/credits.md](../credits.md), con lo que hizo cada uno:

**Código:** [Ghezra](https://github.com/Ghezra) · [arigalit](https://github.com/arigalit) · [petmav](https://github.com/petmav) · [Shinobu2](https://github.com/Shinobu2) · [Wigard](https://github.com/wigarddev) · [Prys](https://github.com/prysthedev) · Tarangok · Marlore · [gust138](https://github.com/gust138) · [AwazonDotCom](https://github.com/AwazonDotCom) · [huoyan1231](https://github.com/huoyan1231) · [Slintchen](https://github.com/Slintchen) · [archhn0madd](https://github.com/archhn0madd) · hediiiqq · [ElvardFIC](https://github.com/ElvardFIC) y [AquaFishhh](https://github.com/AquaFishhh)

**Revisión y diseño:** Moddy ([Relay](https://github.com/modestimpala/Relay)) · SentientYeet

**Comunidad:** Mkola (Discord, vídeos y shorts)

**Antecedentes, con agradecimiento:**
- [MTA:SA](https://github.com/multitheftauto/mtasa-blue): la arquitectura que sigue Multivoid (no se copia ningún código de MTA).
- [RE-UE4SS](https://github.com/UE4SS-RE/RE-UE4SS): el loader, la herramienta de desarrollo y los algoritmos de reflexión portados con atribución.
- VoidTogether: el primer intento de multijugador para VOTV, estudiado al diseñar este. No se tomó ningún código; donde se usa una idea suya, el código la cita.

## Legal

Multivoid es un mod solo de hooks: no contiene código ni assets de Voices of the Void. El código está bajo la [Licencia MIT](../../LICENSE). Los textos de licencia de todos los componentes incluidos están en [THIRD-PARTY-NOTICES.md](../../THIRD-PARTY-NOTICES.md), también dentro del zip de la release. El pak opcional de skins iniciales (`scientists.pak`) es una conversión hecha por la comunidad de assets de terceros del juego y no está cubierto por la licencia MIT. Multivoid no está afiliado a los autores de VOTV.
