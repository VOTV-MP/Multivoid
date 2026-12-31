# Multivoid

[English](../../README.md) · [Русский](ru.md) · [简体中文](zh-cn.md) · Português (Brasil) · [Español](es.md) · [Deutsch](de.md) · [Français](fr.md)

**Multiplayer para Voices of the Void.** Co-op plug-and-play para um jogo single-player em Unreal Engine 4.27, sem modificar nenhum arquivo original do jogo.

[![Latest build](https://img.shields.io/github/v/release/VOTV-MP/Multivoid?include_prereleases&label=latest%20build&color=2ea44f&style=flat-square)](https://github.com/VOTV-MP/Multivoid/releases)&nbsp;&nbsp;
[![Discord](https://img.shields.io/badge/Discord-5865F2?style=flat-square&logo=discord&logoColor=white)](https://discord.gg/bA6tGBvGMN)&nbsp;&nbsp;
[![Support on Boosty](https://img.shields.io/badge/Support%20on%20Boosty-F15F2C?style=flat-square&logo=boosty&logoColor=white)](https://boosty.to/pelmentor)

Voices of the Void (VOTV) é um jogo single-player em que você opera sozinho um observatório de sinais. O Multivoid permite jogar junto: você hospeda o seu save e os amigos entram no seu mundo. Está em **alpha**: as builds são pré-lançamentos de desenvolvimento para a versão do jogo **0.9.0n**.

## Baixar

O Multivoid é gratuito e é publicado em dois lugares:

- [**Thunderstore**](https://thunderstore.io/c/voices-of-the-void/p/Pelmentor/Multivoid/) (pelo r2modman ou pelo Thunderstore Mod Manager), ou
- a [**página de Releases**](https://github.com/VOTV-MP/Multivoid/releases) deste repositório.

Cada release é compilada pelo CI público deste repositório e informa o commit de origem (`source:`) e o SHA-256 do zip.

## Instalar

Você precisa do Voices of the Void 0.9.0n ([grátis no itch.io](https://mrdrnose.itch.io/votv)) no Windows, ou no Linux por meio do Proton.

1. Instale pelo **r2modman** (recomendado: ele configura o loader para você) ou manualmente.
2. **Faça backup dos seus saves.**
3. Inicie o jogo. Um botão **Join a game** aparece no menu principal.

Instalação manual, atualização, Linux (Proton), solução de problemas e desinstalação: [docs/install.md](../install.md).

## Jogar

- **Hospedar:** no menu principal, abra **Start game**, escolha um save e clique em **Host this game (multiplayer)**. Para um mundo novo, crie-o antes com New game. Você define o limite de jogadores, contando você mesmo: 2, 4 (o padrão), 8 ou 16.
- **Entrar:** **Join a game**, no menu principal, abre o **navegador de servidores**. Escolha uma partida ali ou use **Join by code** ou **Join by IP** com o IP do host.
- **Master server and relay** vem ativado por padrão, então a lista de servidores, os códigos de entrada e a conexão sem abrir portas funcionam de cara. Tudo isso passa pelo nosso servidor, `master.multivoid.dev`, e pelos nossos relays, um nos EUA e outro na Europa. O Multivoid se conecta ao servidor quando o navegador de servidores é aberto, quando você hospeda uma partida e quando você entra em uma pela lista ou por código. Só abrir o jogo não faz essa conexão. O servidor:
  - mantém a lista de partidas e coloca você em contato com o host;
  - responde às verificações de atualização e de créditos.

  Quando dois jogadores de uma partida NAT traversal / relay não conseguem se conectar diretamente, um dos relays retransmite o tráfego deles. Não é preciso ter conta, e não há telemetria. O servidor e os relays guardam logs de conexão. Os logs do servidor incluem endereços IP, a chave que identifica a sua cópia do mod, os nomes das partidas hospedadas e em qual partida alguém entrou.
- **O que a lista mostra sobre uma partida:** o nome dela (o apelido do host seguido de "'s game", se ele não digitar outro nem esconder o apelido), o nome do save, o dia e o modo, a versão, o número de jogadores, a descrição do host e se ela tem senha, cheats ou conteúdo personalizado. Ela também mostra os apelidos de todos que estão jogando e há quanto tempo, a não ser que a partida tenha senha ou que o host desative **Show the players of my game in the list** (Settings > Multiplayer: Hosting). Para o seu apelido não aparecer nas listas de jogadores, na busca por nome nem no nome padrão das partidas que você hospeda, desative **Show my name in server lists** (Settings > Multiplayer: Profile). Isso vale por completo a partir da próxima partida que você hospedar ou em que entrar.
- **Quem pode descobrir um IP:** a lista nunca mostra nenhum. Mas o IP do host pode ser descoberto por qualquer pessoa que tente entrar em uma partida no modo Port forwarding (UDP). O mesmo vale para o modo NAT traversal / relay se o host não tiver escolhido **Relay only (hides your IP)** (Settings > Multiplayer: Connection > Route (ICE)). O host vê o IP de quem se conecta diretamente. Quando você hospeda uma partida no modo NAT traversal / relay, o seu PC faz ping em cada um dos nossos relays (EUA, Europa) para escolher o mais próximo, então cada um deles vê o seu IP. Quando você entra em uma partida hospedada no modo NAT traversal / relay, o relay que a partida usa, nos EUA ou na Europa, vê o seu IP, mesmo que você acabe conectado diretamente.
- **Para desativar Master server and relay:** Settings > Multiplayer: Connection > Master server and relay (o botão **Multiplayer** nas Settings do jogo abre as configurações do mod). Aí o Multivoid não contata nenhum servidor, a não ser que você configure o seu próprio servidor mestre ou abra o catálogo de modelos (veja abaixo). Join by IP continua funcionando, na sua própria rede ou por uma VPN LAN como o Radmin, e também dá para hospedar uma partida no modo **Port forwarding (UDP)**, com **Show in the server browser** desmarcado. Se você desativar durante uma partida, a mudança só vale quando ela terminar.
- **Portas:** uma partida no modo **NAT traversal / relay** só precisa de Master server and relay ativado, sem mais nenhuma configuração: a lista de servidores conecta vocês, então ninguém precisa redirecionar portas. Numa partida no modo **Port forwarding (UDP)** seus amigos se conectam direto ao PC do host: o host redireciona uma porta UDP para o próprio PC, ou todos jogam na mesma rede, onde não é preciso redirecionar nada. O modo é escolhido em Settings > Multiplayer: Connection > Connection type.
- **Fora da lista de servidores:** ao hospedar, desmarque **Show in the server browser**, e só os amigos com o seu código de entrada encontram a partida. Para o código funcionar, a partida ainda registra no nosso servidor o IP, o nome (que por padrão leva o seu apelido, a não ser que você o esconda nas listas de servidores), a versão e o número de jogadores da partida, mas não quem está jogando. Com Master server and relay desativado, nada é enviado ao nosso servidor e não há código: hospede uma partida no modo Port forwarding (UDP), também com essa opção desmarcada, e seus amigos usam Join by IP na sua própria rede ou por uma VPN LAN como o Radmin.
- **Skins**, no menu principal e no menu de pausa, mostra uma imagem de cada skin. Na aba **Model catalog** você procura modelos de personagem do Half-Life, baixa um e já sai usando. Enquanto você usa o catálogo, o mod lê dados do GitHub, e o GitHub vê o seu endereço IP. **Convert a model** transforma em skin um arquivo `.mdl` que você já tem.
- **F1** abre o navegador de servidores no menu principal e, dentro de um mundo, o menu de cheats, desde que **Cheats** esteja ativado em Settings > Multiplayer: Co-op rules (vem desativado). Com os cheats ativados, **Home** liga e desliga a câmera livre. **T** abre o chat e **F12** salva uma captura de tela. Essas teclas e as de voz podem ser trocadas em Settings > Binds. O chat de voz já vem embutido.
- Algo deu errado? Abra **Settings > Multiplayer: Help > Report a bug**: isso salva um zip com os logs, em que os endereços de outros jogadores e a sua pasta de usuário aparecem substituídos por texto genérico. Abra uma [issue no GitHub](https://github.com/VOTV-MP/Multivoid/issues/new) e anexe o zip. Relatos de bugs são aceitos somente no GitHub. Quem manda um bom relato é citado nos créditos.

## O que funciona

- **Jogadores que você vê e ouve:** corpos completos com as suas skins, animação, ragdolls, placas de nome com saúde, fome e sono, chat de texto e chat de voz 3D.
- **Entrada a qualquer momento:** quem entra recebe o mundo inteiro do host, mesmo no meio de um evento, de um download ou de uma viagem.
- **Um mundo compartilhado:** objetos com física que você pega, carrega e arremessa; lixo e pilhas; criaturas e NPCs; eventos do mundo e clima; portas, luzes, interruptores, teclados numéricos e terminais; sono, dano, comida; o ATV.
- **O trabalho com sinais, em conjunto:** a antena parabólica, ping, captura de sinal, downloads, decodificação, o deck de reprodução, drives e racks, o laptop e o banco de dados de sinais.
- **A mesma build para todos:** todos os jogadores de uma partida precisam da mesma build do Multivoid. Quem tem uma build diferente é informado do motivo antes de entrar; builds mais antigas continuam jogando entre si, e as atualizações nunca são forçadas.

Em que ponto está cada sistema: [docs/status.md](../status.md).

### Limites conhecidos

- Os clientes ainda não podem construir: somente o host coloca, conserta ou retira paredes, pôsteres e pregos.
- Algumas explosões ainda não são compartilhadas.
- O limite de 16 jogadores foi testado com jogadores simulados; ainda não se jogou uma sessão real com 16 jogadores.
- O Multivoid funciona somente na versão do jogo 0.9.0n. A prévia 0.10 não é suportada.

## Idiomas

A interface vem em inglês, russo e chinês e acompanha o idioma que você escolher no jogo. Qualquer pessoa pode adicionar outro ou corrigir um desses, sem precisar programar: [src/votv-coop/locale/README.md](../../src/votv-coop/locale/README.md).

## Como funciona

O Multivoid é uma DLL em uma pasta de mod UE4SS padrão. O UE4SS apenas a carrega: a DLL não importa nada dele e traz a sua própria reflexão, hooks, rede e interface. Ela controla as classes do próprio jogo por reflexão, então não há edição de assets nem arquivos do jogo reempacotados.

O host tem a autoridade sobre o mundo, a aleatoriedade e as criaturas; o cliente diz o que quer fazer e o host executa. A rede transporta 14 fluxos de pose e estado sem garantia de entrega, um fluxo de voz e um canal com entrega garantida e em ordem, dividido em três faixas de prioridade, com 314 tipos de mensagem.

Mais: [docs/architecture.md](../architecture.md) (a visão geral), [docs/rules.md](../rules.md) (quais configurações são do host e quais são suas) e [docs/code-map.md](../code-map.md) (onde fica cada coisa). A versão é o par *versão do jogo + número da build*, exibido no jogo como `Multivoid 0.9.0n b<N>`: [docs/release.md](../release.md).

## Compilar a partir do código-fonte

O [BUILDING.md](../../BUILDING.md) cobre a toolchain local (Visual Studio, vcpkg) e a compilação a partir de um fork com GitHub Actions, sem precisar de toolchain local. O [CONTRIBUTING.md](../../CONTRIBUTING.md) traz as regras para contribuições. Pull requests são bem-vindos: se você melhorou o Multivoid em um fork, envie para cá para que todos os jogadores recebam a melhoria.

**Fork ou pull request?** Faça um fork do Multivoid se acredita que pode fazer melhor e consegue manter um mod por meses e anos. Se não, envie um pull request. Ele não precisa ser perfeito: nós revisamos e completamos o que faltar.

## Roadmap

Para onde vamos:
- **O jogo inteiro em grupo.** Cada criatura, evento e aparelho igual para todos os jogadores, clientes que constroem a base como o host, e acesso às cavernas, por enquanto fechadas no co-op.
- **Um servidor que continua ligado.** O jogo roda sozinho, sem ninguém na frente da tela: os amigos entram e saem, e o mundo continua lá sem o host.
- **Servidores maiores.** Mais do que os dezesseis jogadores de hoje, com as ferramentas de que um host precisa para manter a ordem com tanta gente.
- **Voices of the Void 0.10,** assim que sair uma versão estável. Até lá, o Multivoid fica na 0.9.0n.

## Sobre o projeto

Descobri o VOTV em 2023, joguei por semanas e volto todo ano para explorar as novidades. Todas as vezes foi uma ótima experiência solo e acabei querendo compartilhá-la.

Faço mods desde os dez anos: pequenos projetos de mapa no GTA:SA, depois um servidor de SA-MP com gamemode próprio, servidores de Minecraft e mods em nível de assembly com Cheat Engine. Projetos como SA-MP e MTA me mostraram como se adiciona multiplayer a um jogo que nunca teve isso, e o Multivoid segue os princípios deles.

Eu projeto a arquitetura, coordeno o trabalho, testo e tomo todas as decisões de release. O código é escrito com ferramentas de IA (Claude), IDA via MCP e ferramentas que leem o bytecode de Blueprint do jogo. Todo o histórico é público.

— Pelmentor

### Créditos

Todos os que alteraram o mod, em código, relatos ou revisão, estão em [docs/credits.md](../credits.md), com o que cada um fez:

**Código:** [Ghezra](https://github.com/Ghezra) · [arigalit](https://github.com/arigalit) · [petmav](https://github.com/petmav) · [Shinobu2](https://github.com/Shinobu2) · [Wigard](https://github.com/wigarddev) · [Prys](https://github.com/prysthedev) · [rqwq](https://github.com/rqwq) · Tarangok · Marlore · [gust138](https://github.com/gust138) · [AwazonDotCom](https://github.com/AwazonDotCom) · [huoyan1231](https://github.com/huoyan1231) · [Slintchen](https://github.com/Slintchen) · [archhn0madd](https://github.com/archhn0madd) · hediiiqq · [ElvardFIC](https://github.com/ElvardFIC) e [AquaFishhh](https://github.com/AquaFishhh)

**Revisão e design:** Moddy ([Relay](https://github.com/modestimpala/Relay)) · SentientYeet

**Comunidade:** Mkola (Discord, vídeos e shorts) · [wootguy](https://github.com/wootguy) (o catálogo de modelos de personagem do Half-Life)

**Trabalhos que vieram antes, com agradecimento:**
- [MTA:SA](https://github.com/multitheftauto/mtasa-blue): a arquitetura que o Multivoid segue (nenhum código do MTA foi copiado).
- [RE-UE4SS](https://github.com/UE4SS-RE/RE-UE4SS): o loader, a ferramenta de desenvolvimento e os algoritmos de reflexão portados com atribuição.
- VoidTogether: a primeira tentativa de multiplayer para o VOTV, estudada quando este foi projetado. Nenhum código foi aproveitado; quando uma ideia dela é usada, o código credita a origem.

## Legal

O Multivoid é um mod somente de hooks: não contém código nem assets do Voices of the Void. O código está sob a [Licença MIT](../../LICENSE). Os textos de licença de todos os componentes incluídos estão em [THIRD-PARTY-NOTICES.md](../../THIRD-PARTY-NOTICES.md), também dentro do zip da release. O pak opcional de skins iniciais (`scientists.pak`) é uma conversão, feita pela comunidade, de assets de jogos de terceiros e não é coberto pela licença MIT. O Multivoid não é afiliado aos autores do VOTV.
