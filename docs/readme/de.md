# Multivoid

[English](../../README.md) · [Русский](ru.md) · [简体中文](zh-cn.md) · [Português (Brasil)](pt-br.md) · [Español](es.md) · Deutsch · [Français](fr.md)

**Multiplayer für Voices of the Void.** Drop-in-Koop für ein Singleplayer-Spiel auf Basis der Unreal Engine 4.27, ohne dass Originaldateien des Spiels verändert werden.

[![Latest build](https://img.shields.io/github/v/release/VOTV-MP/Multivoid?include_prereleases&label=latest%20build&color=2ea44f&style=flat-square)](https://github.com/VOTV-MP/Multivoid/releases)&nbsp;&nbsp;
[![Discord](https://img.shields.io/badge/Discord-5865F2?style=flat-square&logo=discord&logoColor=white)](https://discord.gg/bA6tGBvGMN)&nbsp;&nbsp;
[![Support on Boosty](https://img.shields.io/badge/Support%20on%20Boosty-F15F2C?style=flat-square&logo=boosty&logoColor=white)](https://boosty.to/pelmentor)

Voices of the Void (VOTV) ist ein Singleplayer-Spiel, in dem man allein ein Signal-Observatorium betreibt. Mit Multivoid betreibt ihr es gemeinsam: Einer hostet seinen Spielstand, die anderen treten seiner Welt bei. Der Mod ist in der **Alpha**: Die Builds sind Dev-Vorabversionen für die Spielversion **0.9.0n**.

## Herunterladen

Multivoid ist kostenlos und wird an zwei Stellen veröffentlicht:

- auf [**Thunderstore**](https://thunderstore.io/c/voices-of-the-void/p/Pelmentor/Multivoid/) (über r2modman oder den Thunderstore Mod Manager), oder
- auf der [**Releases-Seite**](https://github.com/VOTV-MP/Multivoid/releases) dieses Repositorys.

Jedes Release wird von der öffentlichen CI dieses Repositorys gebaut und nennt den Commit, aus dem es gebaut wurde (`source:`), sowie den SHA-256 der Zip-Datei.

## Installation

Du brauchst Voices of the Void 0.9.0n ([kostenlos auf itch.io](https://mrdrnose.itch.io/votv)) unter Windows oder unter Linux über Proton.

1. Installiere über **r2modman** (empfohlen: es richtet den Loader für dich ein) oder von Hand.
2. **Sichere deine Spielstände.**
3. Starte das Spiel. Im Hauptmenü erscheint eine Schaltfläche **Join a game**.

Manuelle Installation, Updates, Linux (Proton), Fehlerbehebung und Deinstallation: [docs/install.md](../install.md).

## Spielen

- **Hosten:** Klicke im Hauptmenü auf **Start game**, wähle einen Spielstand und dann **Host this game (multiplayer)**. Eine neue Welt legst du vorher mit New game an. Außerdem legst du das Spielerlimit fest (du zählst mit): 2, 4 (Standard), 8 oder 16.
- **Beitreten:** **Join a game** im Hauptmenü öffnet den **Serverbrowser**. Wähle dort ein Spiel oder nutze **Join by code** oder **Join by IP** mit der IP des Hosts.
- **Master server and relay** ist standardmäßig eingeschaltet. Serverliste, Beitrittscodes und das Beitreten ohne Portweiterleitung funktionieren also sofort. Dahinter stehen unser Server, `master.multivoid.dev`, und unsere Relays, eines in den USA und eines in Europa. Multivoid kontaktiert den Server, wenn sich der Serverbrowser öffnet, wenn du ein Spiel hostest und wenn du einem Spiel über die Liste oder per Code beitrittst. Beim bloßen Start des Spiels passiert das noch nicht. Der Server:
  - führt die Liste der Spiele und bringt dich mit dem Host zusammen;
  - beantwortet die Abfragen zu Updates und Credits.

  Können sich zwei Spieler in einem Spiel im Modus NAT traversal / relay nicht direkt verbinden, laufen ihre Daten über eines der Relays. Du brauchst kein Konto, und es gibt keine Telemetrie. Der Server und die Relays speichern Verbindungs-Logs. In den Logs des Servers stehen IP-Adressen, der Schlüssel, der deine Kopie der Mod kennzeichnet, die Namen gehosteter Spiele und die Angabe, welchem Spiel beigetreten wurde.
- **Was die Liste über ein Spiel zeigt:** seinen Namen (den Spitznamen des Hosts mit dem Zusatz „'s game“, wenn er keinen anderen eingibt und seinen Spitznamen nicht verbirgt), den Namen des Spielstands, Tag und Modus, die Version, die Spielerzahl, die Beschreibung des Hosts und ob es ein Passwort, Cheats oder eigene Inhalte hat. Sie zeigt auch die Spitznamen aller Mitspieler und wie lange sie schon spielen, außer das Spiel hat ein Passwort oder der Host schaltet **Show the players of my game in the list** aus (Settings > Multiplayer: Hosting). Soll dein eigener Spitzname weder in den Spielerlisten noch in der Namenssuche noch im voreingestellten Namen deiner eigenen Spiele auftauchen, schalte **Show my name in server lists** aus (Settings > Multiplayer: Profile). Vollständig gilt das ab dem nächsten Spiel, das du hostest oder dem du beitrittst.
- **Wer eine IP erfahren kann:** Die Liste zeigt nie eine an. Die IP des Hosts kann aber jeder herausfinden, der versucht, einem Spiel im Modus Port forwarding (UDP) beizutreten. Dasselbe gilt für Spiele im Modus NAT traversal / relay, wenn der Host nicht **Relay only (hides your IP)** gewählt hat (Settings > Multiplayer: Connection > Route (ICE)). Der Host sieht die IP eines Spielers, der sich direkt verbindet. Wenn du ein Spiel im Modus NAT traversal / relay hostest, pingt dein PC jedes unserer Relays (USA, Europa) an, um das nächste zu wählen; deshalb sieht jedes von ihnen deine IP. Wenn du einem Spiel, das im Modus NAT traversal / relay gehostet wird, beitrittst, sieht das Relay dieses Spiels, in den USA oder in Europa, deine IP, auch wenn du am Ende direkt verbunden bist.
- **Master server and relay ausschalten:** Settings > Multiplayer: Connection > Master server and relay (die Einstellungen der Mod öffnet der Knopf **Multiplayer** in den Settings des Spiels). Dann kontaktiert Multivoid keinen Server, außer du trägst einen eigenen Master-Server ein oder öffnest den Modellkatalog (siehe unten). Join by IP funktioniert weiterhin, im eigenen Netzwerk oder über ein VPN LAN wie Radmin, und auch hosten kannst du noch mit **Port forwarding (UDP)**, ohne das Häkchen bei **Show in the server browser**. Schaltest du Master server and relay während eines Spiels aus, greift das erst, wenn dieses Spiel beendet ist.
- **Ports:** Ein Spiel im Modus **NAT traversal / relay** braucht nur eingeschaltetes Master server and relay, sonst musst du nichts einrichten: Die Serverliste bringt euch zusammen, daher muss niemand einen Port weiterleiten. In einem Spiel im Modus **Port forwarding (UDP)** verbinden sich Freunde direkt mit dem PC des Hosts: Der Host richtet dafür eine UDP-Portweiterleitung auf seinen PC ein, oder ihr spielt alle im selben Netzwerk, wo keine Weiterleitung nötig ist. Den Modus wählst du unter Settings > Multiplayer: Connection > Connection type.
- **Nicht in der Serverliste:** Entferne beim Hosten das Häkchen bei **Show in the server browser**; dann finden nur Freunde mit deinem Beitrittscode das Spiel. Damit der Code funktioniert, registriert es trotzdem seine IP, seinen Namen (standardmäßig mit deinem Spitznamen, wenn du ihn in den Serverlisten nicht verbirgst), seine Version und seine Spielerzahl bei unserem Server, aber nicht, wer mitspielt. Mit ausgeschaltetem Master server and relay wird nichts an unseren Server gesendet, und es gibt keinen Code: Hoste ein Spiel im Modus Port forwarding (UDP), ebenfalls ohne dieses Häkchen; deine Freunde nutzen dann Join by IP in deinem Netzwerk oder über ein VPN LAN wie Radmin.
- Der Eintrag **Skins** im Haupt- und im Pausenmenü zeigt alle Skins als Bilder. Im Tab **Model catalog** kannst du Spielermodelle für Half-Life suchen, eins herunterladen und sofort tragen. Solange du den Katalog benutzt, ruft die Mod Daten von GitHub ab, und GitHub sieht dabei deine IP-Adresse. **Convert a model** macht aus einer eigenen `.mdl`-Datei einen Skin.
- **F1** öffnet im Hauptmenü den Serverbrowser und in einer Welt das Cheat-Menü, sofern du **Cheats** unter Settings > Multiplayer: Co-op rules eingeschaltet hast (standardmäßig sind sie aus). Bei eingeschalteten Cheats schaltet **Home** die freie Kamera ein und aus. **T** öffnet den Chat, **F12** speichert einen Screenshot. Diese Tasten und die Sprachtasten kannst du unter Settings > Binds ändern. Sprachchat ist eingebaut.
- Etwas ist kaputtgegangen? Öffne **Settings > Multiplayer: Help > Report a bug**: Damit speicherst du eine Zip-Datei mit den Logs. Darin sind die Adressen anderer Spieler und dein Benutzerordner durch Platzhalter ersetzt. Eröffne ein [Issue auf GitHub](https://github.com/VOTV-MP/Multivoid/issues/new) und hänge die Zip-Datei an. Fehlerberichte werden nur auf GitHub angenommen. Gute Berichte werden in den Credits erwähnt.

## Was funktioniert

- **Spieler, die du sehen und hören kannst:** vollständige Körper mit den jeweiligen Skins, Animationen, Ragdolls, Namensschilder mit Gesundheit, Hunger und Schlaf, Textchat und 3D-Sprachchat.
- **Beitritt jederzeit:** Wer beitritt, erhält die gesamte Welt des Hosts, sogar mitten in einem Ereignis, einem Download oder einer Fahrt.
- **Eine gemeinsame Welt:** Physik-Objekte, die du aufhebst, trägst und wirfst; Müll und Haufen; Kreaturen und NPCs; Weltereignisse und Wetter; Türen, Lichter, Schalter, Tastenfelder und Terminals; Schlaf, Schaden, Essen; das ATV.
- **Die Signalarbeit gemeinsam:** die Antennenschüssel, Ping, Signalempfang, Downloads, Dekodierung, das Wiedergabegerät, Laufwerke und Racks, der Laptop und die Signaldatenbank.
- **Derselbe Build für alle:** Alle Spieler eines Spiels brauchen denselben Multivoid-Build. Bei einem abweichenden Build wird vor dem Beitritt der Grund genannt; ältere Builds spielen weiter miteinander, und Updates werden nie erzwungen.

Wie weit jedes System ist: [docs/status.md](../status.md).

### Bekannte Einschränkungen

- Clients können noch nicht bauen: Nur der Host setzt, repariert oder entfernt Wände, Poster und Nägel.
- Manche Explosionen werden noch nicht geteilt.
- Das Limit von 16 Spielern ist mit simulierten Spielern unter Last getestet; eine echte Sitzung mit 16 Spielern wurde noch nicht gespielt.
- Multivoid läuft nur auf der Spielversion 0.9.0n. Die 0.10-Vorschau wird nicht unterstützt.

## Sprachen

Die Oberfläche gibt es auf Englisch, Russisch und Chinesisch, und sie richtet sich nach der Sprache, die du im Spiel wählst. Jeder kann eine weitere Sprache hinzufügen oder eine davon korrigieren, ganz ohne Programmierkenntnisse: [src/votv-coop/locale/README.md](../../src/votv-coop/locale/README.md).

## Wie es funktioniert

Multivoid ist eine einzelne DLL in einem normalen UE4SS-Mod-Ordner. UE4SS lädt sie nur: Die DLL importiert nichts daraus und bringt eigene Reflection, eigene Hooks, eigenen Netzwerkcode und eine eigene Oberfläche mit. Sie greift per Reflection direkt auf die Klassen des Spiels zu, es gibt also keine Asset-Änderungen und keine neu gepackten Spieldateien.

Der Host hat die Autorität über Welt, Zufall und Kreaturen; ein Client meldet, was er tun will, und der Host führt es aus. Über das Netzwerk laufen 14 Datenströme für Posen und Zustände ohne Zustellgarantie, ein Sprachstrom und ein Kanal mit garantierter Zustellung in der richtigen Reihenfolge, mit drei Prioritätsstufen und 314 Nachrichtenarten.

Mehr: [docs/architecture.md](../architecture.md) (die Übersicht), [docs/rules.md](../rules.md) (welche Einstellungen der Host bestimmt und welche du selbst) und [docs/code-map.md](../code-map.md) (wo sich was befindet). Die Version ist das Paar *Spielversion + Build-Nummer* und wird im Spiel als `Multivoid 0.9.0n b<N>` angezeigt: [docs/release.md](../release.md).

## Aus dem Quellcode bauen

[BUILDING.md](../../BUILDING.md) behandelt die lokale Toolchain (Visual Studio, vcpkg) und das Bauen aus einem Fork mit GitHub Actions, ganz ohne lokale Toolchain. [CONTRIBUTING.md](../../CONTRIBUTING.md) ist das Regelwerk für Änderungen. Pull Requests sind willkommen: Wenn du Multivoid in einem Fork verbessert hast, schick es hierher, damit jeder Spieler es bekommt.

**Fork oder Pull Request?** Forke Multivoid, wenn du glaubst, es besser zu können, und einen Mod monate- und jahrelang pflegen kannst. Wenn nicht, sende stattdessen einen Pull Request. Er muss nicht perfekt sein: Wir prüfen ihn und arbeiten ihn dort nach, wo es nötig ist.

## Roadmap

Wohin die Reise geht:
- **Das ganze Spiel gemeinsam.** Jede Kreatur, jedes Ereignis und jedes Gerät für alle Spieler gleich, Clients, die genauso an der Basis bauen wie der Host, und die Höhlen, die im Koop vorerst geschlossen sind.
- **Ein Server, der weiterläuft.** Das Spiel läuft von allein, ohne dass jemand davorsitzt: Freunde kommen und gehen, und die Welt besteht auch ohne den Host weiter.
- **Größere Server.** Mehr als die heutigen sechzehn Spieler, dazu die Werkzeuge, mit denen ein Host in so einer Runde für Ordnung sorgt.
- **Voices of the Void 0.10,** sobald es eine stabile Version gibt. Bis dahin bleibt Multivoid bei 0.9.0n.

## Über das Projekt

Ich habe VOTV 2023 entdeckt, wochenlang gespielt und bin seitdem jedes Jahr zurückgekommen, um zu sehen, was es Neues gibt. Jeder Durchgang war ein großartiges Solo-Erlebnis, und irgendwann wollte ich es teilen.

Ich modde, seit ich zehn bin: kleine Map-Projekte in GTA:SA, dann ein SA-MP-Server mit eigenem Gamemode, Minecraft-Server und Mods auf Assembler-Ebene mit Cheat Engine. Projekte wie SA-MP und MTA haben mir gezeigt, wie man Multiplayer in ein Spiel einbaut, das ihn nie hatte, und Multivoid folgt ihren Prinzipien.

Ich entwerfe die Architektur, leite die Arbeit, teste sie und treffe jede Release-Entscheidung. Der Code wird mit KI-Werkzeugen (Claude), IDA über MCP und Werkzeugen geschrieben, die den Blueprint-Bytecode des Spiels lesen. Die gesamte Historie ist öffentlich.

— Pelmentor

### Danksagungen

Alle, die mit Code, Fehlerberichten oder Reviews zum Mod beigetragen haben, stehen in [docs/credits.md](../credits.md), samt dem jeweiligen Beitrag:

**Code:** [Ghezra](https://github.com/Ghezra) · [arigalit](https://github.com/arigalit) · [petmav](https://github.com/petmav) · [Shinobu2](https://github.com/Shinobu2) · [Wigard](https://github.com/wigarddev) · [Prys](https://github.com/prysthedev) · [rqwq](https://github.com/rqwq) · Tarangok · Marlore · [gust138](https://github.com/gust138) · [AwazonDotCom](https://github.com/AwazonDotCom) · [huoyan1231](https://github.com/huoyan1231) · [Slintchen](https://github.com/Slintchen) · [archhn0madd](https://github.com/archhn0madd) · hediiiqq · [ElvardFIC](https://github.com/ElvardFIC) und [AquaFishhh](https://github.com/AquaFishhh)

**Review und Design:** Moddy ([Relay](https://github.com/modestimpala/Relay)) · SentientYeet

**Community:** Mkola (Discord, Videos und Shorts) · [wootguy](https://github.com/wootguy) (der Katalog der Spielermodelle für Half-Life)

**Vorarbeiten, denen wir danken:**
- [MTA:SA](https://github.com/multitheftauto/mtasa-blue): die Architektur, der Multivoid folgt (es wird kein MTA-Code kopiert).
- [RE-UE4SS](https://github.com/UE4SS-RE/RE-UE4SS): der Loader, das Entwicklungswerkzeug und die Reflection-Algorithmen, die mit Quellenangabe portiert wurden.
- VoidTogether: der erste Multiplayer-Versuch für VOTV, beim Entwurf von Multivoid studiert. Es wurde kein Code übernommen; wo eine seiner Ideen verwendet wird, nennt der Code sie.

## Rechtliches

Multivoid ist ein reiner Hook-Mod: Er enthält keinen Code und keine Assets von Voices of the Void. Der Code steht unter der [MIT-Lizenz](../../LICENSE). Die Lizenztexte aller mitgelieferten Komponenten stehen in [THIRD-PARTY-NOTICES.md](../../THIRD-PARTY-NOTICES.md), auch in der Release-Zip-Datei. Das optionale Starter-Skin-Pak (`scientists.pak`) ist eine Community-Konvertierung von Assets aus anderen Spielen und fällt nicht unter die MIT-Lizenz. Multivoid steht in keiner Verbindung zu den VOTV-Autoren.
