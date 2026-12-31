# Multivoid

[English](../../README.md) · [Русский](ru.md) · [简体中文](zh-cn.md) · [Português (Brasil)](pt-br.md) · [Español](es.md) · [Deutsch](de.md) · Français

**Multijoueur pour Voices of the Void.** Coop à rejoindre à tout moment pour un jeu solo sous Unreal Engine 4.27, sans modifier aucun fichier du jeu d'origine.

[![Latest build](https://img.shields.io/github/v/release/VOTV-MP/Multivoid?include_prereleases&label=latest%20build&color=2ea44f&style=flat-square)](https://github.com/VOTV-MP/Multivoid/releases)&nbsp;&nbsp;
[![Discord](https://img.shields.io/badge/Discord-5865F2?style=flat-square&logo=discord&logoColor=white)](https://discord.gg/bA6tGBvGMN)&nbsp;&nbsp;
[![Support on Boosty](https://img.shields.io/badge/Support%20on%20Boosty-F15F2C?style=flat-square&logo=boosty&logoColor=white)](https://boosty.to/pelmentor)

Voices of the Void (VOTV) est un jeu solo où l'on fait tourner seul un observatoire de signaux. Multivoid vous permet de le faire ensemble : vous hébergez votre sauvegarde, et vos amis rejoignent votre monde. Le mod est en **alpha** : les builds sont des préversions de développement pour la version du jeu **0.9.0n**.

## Téléchargement

Multivoid est gratuit et publié à deux endroits :

- [**Thunderstore**](https://thunderstore.io/c/voices-of-the-void/p/Pelmentor/Multivoid/) (via r2modman ou le Thunderstore Mod Manager), ou
- la [**page des Releases**](https://github.com/VOTV-MP/Multivoid/releases) de ce dépôt.

Chaque release est compilée par la CI publique de ce dépôt et indique le commit dont elle provient (`source:`) ainsi que le SHA-256 du zip.

## Installation

Il vous faut Voices of the Void 0.9.0n ([gratuit sur itch.io](https://mrdrnose.itch.io/votv)) sous Windows, ou sous Linux via Proton.

1. Installez avec **r2modman** (recommandé : il met le loader en place pour vous), ou à la main.
2. **Faites une copie de vos sauvegardes.**
3. Lancez le jeu. Un bouton **Join a game** apparaît dans le menu principal.

Installation manuelle, mise à jour, Linux (Proton), dépannage et désinstallation : [docs/install.md](../install.md).

## Jouer

- **Héberger :** dans le menu principal, ouvrez **Start game**, choisissez une sauvegarde, puis **Host this game (multiplayer)**. Pour un nouveau monde, créez-le d'abord avec New game. Vous fixez la limite de joueurs, vous compris : 2, 4 (par défaut), 8 ou 16.
- **Rejoindre :** **Join a game**, dans le menu principal, ouvre le **navigateur de serveurs**. Choisissez-y une partie, ou utilisez **Join by code**, ou bien **Join by IP** avec l'IP de l'hôte.
- **Master server and relay** est activé par défaut : la liste des serveurs, les codes d'invitation et la connexion sans ouvrir de ports fonctionnent donc tout de suite. Le tout passe par notre serveur, `master.multivoid.dev`, et nos relais, l'un aux États-Unis et l'autre en Europe. Multivoid contacte ce serveur quand le navigateur de serveurs s'ouvre, quand vous hébergez une partie et quand vous en rejoignez une depuis la liste ou avec un code. Le simple fait de lancer le jeu ne déclenche aucune connexion à ce serveur. Ce serveur :
  - tient la liste des parties et vous met en relation avec l'hôte ;
  - répond quand le mod vérifie les mises à jour et la liste des remerciements.

  Quand deux joueurs d'une partie NAT traversal / relay ne peuvent pas se connecter directement, leurs données passent par l'un des relais. Aucun compte n'est nécessaire et il n'y a pas de télémétrie. Le serveur et les relais conservent des journaux de connexion. Ceux du serveur contiennent les adresses IP, la clé qui identifie votre copie du mod, les noms des parties hébergées et quelle partie a été rejointe.
- **Ce que la liste affiche sur une partie :** son nom (le pseudo de l'hôte suivi de « 's game », s'il n'en tape pas un autre et ne masque pas son pseudo), le nom de la sauvegarde, le jour et le mode, la version, le nombre de joueurs, la description de l'hôte, et si elle a un mot de passe, si la triche y est activée ou si elle contient du contenu personnalisé. Elle affiche aussi les pseudos de tous les joueurs présents et depuis combien de temps ils jouent, sauf si la partie a un mot de passe ou si l'hôte désactive **Show the players of my game in the list** (Settings > Multiplayer: Hosting). Pour que votre pseudo n'apparaisse ni dans les listes de joueurs, ni dans la recherche par nom, ni dans le nom par défaut des parties que vous hébergez, désactivez **Show my name in server lists** (Settings > Multiplayer: Profile). Le réglage s'applique entièrement à partir de la prochaine partie que vous hébergez ou rejoignez.
- **Qui peut découvrir une IP :** la liste n'en affiche jamais. Mais l'IP de l'hôte peut être découverte par quiconque essaie de rejoindre une partie en mode Port forwarding (UDP). C'est aussi le cas en mode NAT traversal / relay si l'hôte n'a pas choisi **Relay only (hides your IP)** (Settings > Multiplayer: Connection > Route (ICE)). L'hôte voit l'IP d'un joueur qui se connecte directement. Quand vous hébergez une partie en mode NAT traversal / relay, votre PC envoie un ping à chacun de nos relais (États-Unis, Europe) pour choisir le plus proche : chacun d'eux voit donc votre IP. Quand vous rejoignez une partie hébergée en mode NAT traversal / relay, le relais de cette partie, aux États-Unis ou en Europe, voit votre IP, même si la connexion finit par être directe.
- **Pour désactiver Master server and relay :** Settings > Multiplayer: Connection > Master server and relay (le bouton **Multiplayer** des Settings du jeu ouvre les réglages du mod). Multivoid ne contacte alors aucun serveur, sauf si vous indiquez votre propre serveur maître ou si vous ouvrez le catalogue de modèles (voir plus bas). Join by IP fonctionne toujours, sur votre propre réseau ou via un VPN LAN comme Radmin, et vous pouvez aussi héberger une partie en mode **Port forwarding (UDP)** avec **Show in the server browser** décoché. Si vous désactivez Master server and relay pendant une partie, le changement ne prend effet qu'à la fin de celle-ci.
- **Ports :** pour une partie en mode **NAT traversal / relay**, il suffit d'avoir Master server and relay activé : la liste des serveurs vous met en relation, donc personne n'a besoin de rediriger de port. Dans une partie en mode **Port forwarding (UDP)**, vos amis se connectent directement au PC de l'hôte : l'hôte redirige un port UDP vers ce PC, ou vous jouez tous sur le même réseau, où aucune redirection n'est nécessaire. Le mode se choisit dans Settings > Multiplayer: Connection > Connection type.
- **Hors de la liste des serveurs :** au moment d'héberger, décochez **Show in the server browser** : seuls les amis qui ont votre code d'invitation trouvent la partie. Pour que le code fonctionne, la partie enregistre tout de même sur notre serveur son IP, son nom (qui contient par défaut votre pseudo, sauf si vous le masquez dans les listes de serveurs), sa version et son nombre de joueurs, mais pas qui joue. Avec Master server and relay désactivé, rien n'est envoyé à notre serveur et il n'y a pas de code : hébergez une partie en mode Port forwarding (UDP), cette case toujours décochée, et vos amis utilisent Join by IP sur votre propre réseau ou via un VPN LAN comme Radmin.
- **Skins**, dans le menu principal et le menu pause, affiche tous les skins avec leur image. L'onglet **Model catalog** permet de chercher des modèles de joueurs pour Half-Life, d'en télécharger un et de le porter aussitôt. Pendant que vous utilisez le catalogue, le mod récupère des données sur GitHub, et GitHub voit votre adresse IP. **Convert a model** transforme en skin un fichier `.mdl` que vous avez déjà.
- Dans le menu principal, **F1** ouvre le navigateur de serveurs. Dans un monde, il ouvre le menu de triche, mais seulement si **Cheats** est activé dans Settings > Multiplayer: Co-op rules (il est désactivé par défaut). Quand la triche est activée, **Home** active et désactive la caméra libre. **T** ouvre le chat et **F12** enregistre une capture d'écran. Ces touches et celles du chat vocal se changent dans Settings > Binds. Le chat vocal est intégré.
- Un problème ? Ouvrez **Settings > Multiplayer: Help > Report a bug** : cela enregistre un zip des logs, où les adresses des autres joueurs et votre dossier utilisateur sont remplacés par des marqueurs. Ouvrez une [issue sur GitHub](https://github.com/VOTV-MP/Multivoid/issues/new) et joignez le zip. Les rapports de bug ne sont acceptés que sur GitHub. Les auteurs de bons rapports sont cités dans les crédits.

## Ce qui fonctionne

- **Des joueurs que l'on voit et entend :** corps complets avec vos skins, animations, ragdolls, noms au-dessus des têtes avec la santé, la faim et le sommeil, chat textuel et chat vocal 3D.
- **Rejoindre à tout moment :** un joueur qui arrive reçoit l'intégralité du monde de l'hôte, même en plein événement, en plein téléchargement ou en plein trajet.
- **Un monde partagé :** objets physiques que l'on ramasse, porte et lance ; déchets et tas ; créatures et PNJ ; événements du monde et météo ; portes, lumières, interrupteurs, claviers et terminaux ; sommeil, dégâts, nourriture ; le quad (ATV).
- **Le travail sur les signaux, ensemble :** l'antenne parabolique, le ping, la capture de signal, les téléchargements, le décodage, la platine de lecture, les disques et les racks, l'ordinateur portable et la base de données des signaux.
- **Le même build pour tous :** tous les joueurs d'une partie ont besoin du même build de Multivoid. Si un build ne correspond pas, la raison est affichée avant la connexion ; les anciens builds continuent de jouer entre eux, et les mises à jour ne sont jamais imposées.

L'avancement de chaque système : [docs/status.md](../status.md).

### Limites connues

- Les clients peuvent poser et retirer les tapis, accrocher et décrocher les posters ; pour l'instant, seul l'hôte peut monter, réparer ou démonter des murs, et planter ou arracher des clous.
- Certaines explosions ne sont pas encore partagées.
- La limite de 16 joueurs est testée en charge avec des joueurs simulés ; une vraie session à 16 joueurs n'a pas encore été jouée.
- Multivoid ne fonctionne que sur la version 0.9.0n du jeu. L'aperçu 0.10 n'est pas pris en charge.

## Langues

L'interface existe en anglais, en russe et en chinois, et suit la langue que vous choisissez dans le jeu. Tout le monde peut en ajouter une ou corriger l'une de celles-ci, sans savoir programmer : [src/votv-coop/locale/README.md](../../src/votv-coop/locale/README.md).

## Comment ça marche

Multivoid est une seule DLL dans un dossier de mod UE4SS standard. UE4SS ne fait que la charger : la DLL n'importe rien d'UE4SS et apporte son propre système de réflexion (introspection), ses hooks, son réseau et son interface. Elle pilote les classes du jeu par réflexion, donc aucun asset n'est modifié et aucun fichier du jeu n'est repacké.

L'hôte fait autorité sur le monde, le hasard et les créatures ; un client indique ce qu'il veut faire et l'hôte l'exécute. Le réseau transporte 14 flux de pose et d'état sans garantie de livraison, un flux vocal, et un canal à livraison garantie et dans l'ordre, sur trois voies de priorité, qui porte 314 types de messages.

Pour en savoir plus : [docs/architecture.md](../architecture.md) (la vue d'ensemble), [docs/rules.md](../rules.md) (les réglages que décide l'hôte et ceux qui sont les vôtres) et [docs/code-map.md](../code-map.md) (où se trouve chaque chose). La version est le couple *version du jeu + numéro de build*, affiché `Multivoid 0.9.0n b<N>` dans le jeu : [docs/release.md](../release.md).

## Compiler depuis les sources

[BUILDING.md](../../BUILDING.md) décrit la chaîne d'outils locale (Visual Studio, vcpkg) et la compilation depuis un fork avec GitHub Actions, sans aucune chaîne d'outils locale. [CONTRIBUTING.md](../../CONTRIBUTING.md) réunit les règles de contribution. Les pull requests sont les bienvenues : si vous avez amélioré Multivoid dans un fork, proposez-nous vos changements pour que tous les joueurs en profitent.

**Fork ou pull request ?** Forkez Multivoid si vous pensez pouvoir faire mieux et maintenir un mod pendant des mois et des années. Sinon, envoyez plutôt une pull request. Elle n'a pas besoin d'être parfaite : nous la relisons et la peaufinons là où c'est nécessaire.

## Feuille de route

Où nous allons :
- **Tout le jeu, à plusieurs.** Des créatures, des événements et des appareils identiques pour tous les joueurs, des clients qui construisent la base comme l'hôte, et l'accès aux grottes, pour l'instant fermées en coopération.
- **Un serveur qui reste allumé.** Le jeu tourne tout seul, sans personne devant l'écran : les amis vont et viennent, et le monde continue d'exister sans l'hôte.
- **Des serveurs plus grands.** Plus que les seize joueurs d'aujourd'hui, avec les outils qu'il faut à un hôte pour maintenir l'ordre dans un tel groupe.
- **Voices of the Void 0.10,** dès la sortie d'une version stable. D'ici là, Multivoid reste sur la 0.9.0n.

## À propos du projet

J'ai découvert VOTV en 2023, j'y ai joué des semaines, et j'y reviens chaque année depuis pour voir les nouveautés. Chaque partie a été une excellente expérience en solo, et j'ai fini par vouloir la partager.

Je fais du modding depuis l'âge de dix ans : de petits projets de maps sur GTA:SA, puis un serveur SA-MP avec mon propre gamemode, des serveurs Minecraft, et des mods au niveau de l'assembleur avec Cheat Engine. Des projets comme SA-MP et MTA m'ont montré comment on ajoute du multijoueur à un jeu qui n'en a jamais eu, et Multivoid suit leurs principes.

Je conçois l'architecture, dirige le travail, teste le résultat et prends chaque décision de release. Le code est écrit avec des outils d'IA (Claude), IDA via MCP et des outils qui lisent le bytecode des Blueprints du jeu. Tout l'historique est public.

— Pelmentor

### Crédits

Toutes les personnes qui ont contribué au mod par du code, des rapports ou des relectures, figurent dans [docs/credits.md](../credits.md), avec ce que chacune a fait :

**Code :** [Ghezra](https://github.com/Ghezra) · [arigalit](https://github.com/arigalit) · [petmav](https://github.com/petmav) · [Shinobu2](https://github.com/Shinobu2) · [Wigard](https://github.com/wigarddev) · [Prys](https://github.com/prysthedev) · [rqwq](https://github.com/rqwq) · Tarangok · Marlore · [gust138](https://github.com/gust138) · [AwazonDotCom](https://github.com/AwazonDotCom) · [huoyan1231](https://github.com/huoyan1231) · [Slintchen](https://github.com/Slintchen) · [archhn0madd](https://github.com/archhn0madd) · hediiiqq · [ElvardFIC](https://github.com/ElvardFIC) et [AquaFishhh](https://github.com/AquaFishhh)

**Relecture et conception :** Moddy ([Relay](https://github.com/modestimpala/Relay)) · SentientYeet

**Communauté :** Mkola (Discord, vidéos et shorts) · [wootguy](https://github.com/wootguy) (le catalogue de modèles de joueurs pour Half-Life)

**Travaux antérieurs, avec nos remerciements :**
- [MTA:SA](https://github.com/multitheftauto/mtasa-blue) : l'architecture que suit Multivoid (aucun code de MTA n'est copié).
- [RE-UE4SS](https://github.com/UE4SS-RE/RE-UE4SS) : le loader, l'outil de développement, et les algorithmes de réflexion portés avec attribution.
- VoidTogether : la première tentative de multijoueur pour VOTV, étudiée lors de la conception de celui-ci. Aucun code n'a été repris ; là où l'une de ses idées est utilisée, le code la cite.

## Mentions légales

Multivoid est un mod qui repose uniquement sur des hooks : il ne contient ni code ni assets de Voices of the Void. Le code est sous [licence MIT](../../LICENSE). Les textes de licence de tous les composants inclus se trouvent dans [THIRD-PARTY-NOTICES.md](../../THIRD-PARTY-NOTICES.md), également dans le zip de la release. Le pak de skins de départ facultatif (`scientists.pak`) est une conversion communautaire d'assets provenant d'autres jeux et n'est pas couvert par la licence MIT. Multivoid n'est pas affilié aux auteurs de VOTV.
