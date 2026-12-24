# Contributing to Multivoid

Multivoid is a co-op multiplayer mod for *Voices of the Void*, built as a UE4SS mod that
modifies no game file. This page is the rulebook: what the code must respect, how a change is
built and tested, and the shape a commit and a doc must have. It is written for people and for
the AI tools the maintainer works with; both follow the same rules, and a script checks every
rule a script can check.

The mod is written by one maintainer (pelmentor) with Claude as the day-to-day engineering
pair. That is stated openly here, in the README and in every commit's trailer. Outside
contributions are adopted with their original authorship preserved (`git log --author=<you>`).

**Author your commits as yourself.** Set `user.name` and `user.email` to your own before you
commit, and check with `git log -1 --format='%an <%ae>'` that the branch you are about to push
carries your name. The maintainer's name and email are visible in every commit of this
repository's history; they are not a convention to copy, and a pull request authored under them
cannot be adopted with the authorship promised above. If you use an AI coding tool, check this
before your first commit: it has already happened once, and the contributor lost the credit.

## Ground rules

Three rules govern every change:

1. **No crutches.** Fix the root cause at the site of the problem. No filters, skip-ifs,
   suppress-X or catch-and-ignore around a symptom. If the proper fix is large, it is still
   the fix.
2. **No migration baggage.** When something is replaced, the old code goes in the same change:
   no "deprecated, kept for now", no flags that re-enable old behaviour, no two implementations
   of one concept compiled together.
3. **Own substrate.** UE4SS is the loader and the development tool, never the engine layer.
   The DLL imports zero symbols from it (`.github/ci/abi_gate.py`, run in CI); reflection,
   hooking, transport and UI are the mod's own.

And eight architectural principles; the reasoning behind them is in
[docs/architecture.md](docs/architecture.md):

| # | Principle |
|---|---|
| 1 | No modification of original game files. Hooks and runtime patches, yes; editing the exe, the paks or the cooked assets, no. |
| 2 | The mod is an engine-extension layer on top of UE4 + VOTV, not a set of hooks. |
| 3 | A parallel class hierarchy: our `RemotePlayer` owns network state; the engine's `APawn` and `APlayerController` own rendering, animation and physics. |
| 4 | Targeted crash fixes, never broad suppression. |
| 5 | Minimum viable subset: [docs/scope.md](docs/scope.md) is the law of what is synced. |
| 6 | Augment single-player, never replace it: route per player inside the game's own systems. |
| 7 | Two layers, two subtrees: `ue_wrap/` (engine wrapper, no gameplay or network logic) and `coop/` (gameplay and network, reaching the engine only through `ue_wrap/`). |
| 8 | Mid-activity join is always handled: every sync lane defines what a peer joining mid-event, mid-download or mid-drive sees. |

The architectural precedent is MTA:SA, read from `reference/mtasa-blue/` -- one of the upstream
trees `reference/README.md` tells you how to clone, since they are read and never built. When a
design question has an MTA answer, that answer is the default; a deliberate divergence says so
in a comment at the site. The second precedent is Valve's Source SDK 2013
(`reference/source-sdk-2013/`), read where MTA is silent or thin: content a player brings or
downloads, the switches a client keeps over what a server sends, prediction and lag compensation,
a listen server's host beside a dedicated server. When the two disagree, the one that fits
multiplayer added to a single-player game wins, and the comment cites both. Its licence covers
Source-engine games only, so its shapes are used and none of its code.

What Unreal Engine itself does is read in its own source at the game's version, 4.27.2
(`reference/UnrealEngine-4.27.2/`), before it is guessed or measured. That source is under Epic's
EULA: it is read only, and no line of it enters this repository, a comment included.

The rules on this page are not a one-off cleanup. The repository was once hard for a person to
read -- half its lines were prose, much of it stale, and its own history was the only way to tell
a working note from a document -- and it was rewritten to fix that. Everything below holds for
every change from now on: a new file, a new comment, a new document and a new commit are written
to the same shape as the ones already here, so the tree does not drift back. Each rule names the
script that checks it, because a rule nothing enforces is a rule that decays.

## Where things live

| Path | What |
|---|---|
| `src/votv-coop/src/ue_wrap/` | engine wrapper: reflection, signatures, hooks, the game-thread pump |
| `src/votv-coop/src/coop/` | gameplay and network: elements, sync lanes, sessions, players |
| `src/votv-coop/src/ui/` | the in-game UI: native UMG screens and widgets, and the window's keys |
| `src/votv-coop/src/harness/` | boot glue and the scripted test scenarios |
| `src/votv-coop/src/loader/` | the UE4SS `start_mod()` entry |
| `src/votv-coop/include/` | the headers, same split |
| `server/` | the master server and the signaling relay, in Rust |
| `.github/ci/` | the scripts the workflows run: the public-surface gates, the release predicates |
| `docs/` | the documentation; [docs/README.md](docs/README.md) is the index |
| `reference/` | the reading room: upstream trees we read and never build (MTA:SA, RE-UE4SS, the Source SDK, the Unreal Engine source, LuckPerms, ENet). Cloned locally, not carried by this repository -- [reference/README.md](reference/README.md) lists each one, its licence and the commit our citations were read at |

Each source folder maps to one domain concept and is named after it. There are no catch-all
folders (`utils`, `misc`, `helpers`), on purpose.

## Building and testing a change

Build: [BUILDING.md](BUILDING.md), locally with CMake and the Visual Studio Build Tools, or on
GitHub Actions from a fork with no local toolchain.

A change is not done when it compiles. Before a pull request:

1. Build **Release** and deploy it to a game install, as BUILDING.md describes.
2. Run two peers for at least 30 seconds of steady state -- host on one, join from the
   other, on one machine or across a LAN.
   Read both logs: no `[Warn]` or `[Error]` lines from the mod, no line repeating at a rate
   the design did not intend.
3. Keep files under 800 lines. A file that needs to grow past that is split first, in its own
   commit. One feature per file.
4. Per-frame and per-packet code is measured, not assumed: no full-object-array scans on a hot
   path, no allocation in the pose tick, engine functions only on the game thread.

Every push and pull request runs the source gates (`.github/workflows/repo-gates.yml`): the
config-registry gate, the peer-slot generation gate, the master-contact and
reliable-kind gates, the MinHook free-call and GC-pin rules, the workflow-expression gate (a
workflow script reads its values through `env:`), the public-leak gate, and the
commit-message and public-prose checks described below. The Windows build is run by hand
(Actions -> **build** -> Run workflow); it is what runs the zero-import ABI gate on the built
DLL and the package drill, since those need a compiled artifact.

## Commits

Small, single-concern commits, with a message a reader can follow in `git log --oneline`:

```
[scope] imperative summary, at most 72 characters

What changed and why, in at most 12 lines. One line of evidence:
what was measured and what it showed.

Co-Authored-By: ...
```

- `[scope]` is the subsystem or area: `[coop]`, `[net]`, `[ui]`, `[tools]`, `[docs]`,
  `[release]`, `[lights]`, `[atv]`. Lowercase, one word. Git's own `Merge branch ...` and
  `Revert "..."` subjects are exempt; `[docs] close:` belongs to the maintainer's session-close
  script.
- The body is at most 12 non-empty lines; the attribution trailers at the end are not counted.
- English only (no Cyrillic), valid UTF-8, no byte-order mark.
- No quoted conversations, no session narrative, no references to the maintainer's private
  notes or tooling. The checker refuses these words and paths: `/qf`, `documentize`, `agent`,
  `verbatim`, `USER` (all caps), `Docs-Census`, `memory/`, `research/`, `CLAUDE.md`, `.claude/`,
  `docs/security/`. The long story of a change belongs in the subsystem's doc if it is still
  current, and nowhere if it is history: `git log -p` keeps the diff.
- A doc that describes a subsystem changes in the same commit as the subsystem.

`.github/ci/commit_msg_check.py` is the checker. Install it as a hook once per clone:

```powershell
git config core.hooksPath .github/ci/hooks
```

The hook refuses a message that breaks the shape and says why. CI runs the same check over
every commit of a push.

The same setting installs a `pre-push` hook. It uses local check tools that the repository does
not carry: in a clone without them it says so and lets the push through, and CI is the gate. Where
they are present, the checks that judge the commits run on every push to `main`, and the rest must
have passed on the pushed tree; the hook runs a missing check on the pushing worktree and refuses
when it cannot.

## What we add

A change has to be intelligible and maintainable by the next person, not only correct. Prefer the
shape a maintainer can hold in their head: an umbrella header over an include every caller must get
right, one example over a paragraph of rules, a name that says what a thing is over a clever one.
Precision that forces a lookup on every future edit is a cost, and it is usually larger than the
duplication it removes. When the two pull apart, say in the commit message which you chose and why.

## Documentation

`docs/` is written for two readers, a player and a contributor. It describes what the mod is,
what it syncs, how it works now, and how to work on it. Every tracked doc:

- is in English, in the present tense, and is edited in place when the code changes (the
  history of a doc is `git log`, not a changelog inside it);
- is one of: the index, the architecture, the roadmap, the scope, or one doc per subsystem on
  one skeleton: *Purpose · How it works · Who owns what · Wire messages · Late join · Known
  limits · Code map*;
- stays under 300 lines (600 is the hard cap) and links rather than repeats;
- carries no working notes: no dated diary entries, no quoted conversations, no record of the
  review process, no pointers to files that are not in the repository.

The last rule is about the whole repository, not only `docs/`. Every tracked file is published:
the build files, the CI workflows, `.gitignore`, and the scripts you are invited to run. A comment
in one of them says what the rule or the step does, not the story of the day it was added, and
never describes material that is deliberately not in the repository -- an explanation of why
something is unpublished can publish the interesting half of it.

A claim about behaviour is tagged with how it was established: `[V]` measured, `[RD]` derived
from reverse engineering, `[?]` unverified. The legend is on [docs/README.md](docs/README.md).
A doc that says something works without naming its evidence is a bug in the doc.

Working notes, reverse-engineering logs, design drafts and session records are kept by the
maintainer outside the repository. The `docs/` tree is an allowlist in `.gitignore`: a new doc is
published by adding its `!docs/<file>` line, so a working note left there stays local by default.
The filename says which half a document is in, so nobody has to ask git: a published doc is named
in lower case (`voice-and-chat.md`, `coop-dispatch-visibility.md`), a local one in capitals
(`DEATH_ARC.md`). The exceptions are the files an ecosystem expects to find shouting -- `README`,
`LICENSE`, `CONTRIBUTING`, `SECURITY`, `THIRD-PARTY-NOTICES`, `CHANGELOG` -- because GitHub gives
several of them special treatment and moving them would add exactly the strangeness this rule
removes.
`.github/ci/public_prose_gate.py` measures the public tree
against these rules: the working-notes words and paths above, dead links and paths, docs over
the hard cap, dated lines, and in the source the comment blocks over 15 lines, the files that
are more than half comment, offsets pinned in prose that the code resolves elsewhere,
declarations nothing calls, citations that name nothing, and the citation vocabulary below. CI
refuses a push that makes any of those measures worse; the plain volume of prose is reported,
not gated.

## Code comments

A comment says what the code does and why, as of now. It carries no dates, no quotes, no
references to reviews or to notes outside the repository, and not the story of what the
previous version did: that story is the commit message. A file may open with a block of up to
15 lines saying what it is and why it exists; anything longer belongs in the subsystem's doc.

Two habits from the working notes stay out of the source. A finding or work item named by its
label -- `CRIT-1`, `Inc-2`, `take-9`, `K-5` -- points at a document that is not in the
repository, so state what the code does instead. Evidence tags (`[V]`, `[?]`) belong in the
documentation, where the index page carries their legend; a source comment has no legend, and
the reader is better served by the fact than by a mark on it.

A citation names something, so the thing has to be there. A path must resolve -- from the
repository root, relative to the file it sits in, or in the module-root spelling this tree
writes (`src/ue_wrap/x.cpp`, relative to `src/votv-coop/`). A quoted log line must be one some
`UE_LOG` format actually sends; an environment variable, one some code reads; a backticked
`section.row=`, a row of the config registry; and a `Type::member` naming one of our own types,
a member name this tree still uses. The gate counts all five in the mod's own C++ comments, so a
rename that leaves its citations there is refused at the push; everywhere else in the tree the
rule holds and only a reader enforces it.

## What a review most often changes

Most pull requests reach `main` with a few of our commits on top. These are the changes we make
most often; a pull request that already follows them is merged faster, with fewer of ours.

1. **The host decides what a client does.** A client never runs a shared action first and never
   tells the other peers about it. Its own call is cancelled at the script gate (`Verdict::Cancel`,
   `ue_wrap/core/script_gate.h`) and sent to the host as a request. The host checks that the sender
   is alive, within reach (`IntentTarget::ForClientIntent`) and within its rate budget
   (`coop/net/intent_bucket.h`), runs the action, and sends the result to every peer. A refused
   request is answered to its sender with the host's state. Example: the cargo lift,
   `coop/interactables/cargo_lift.cpp`.
2. **Take the game's event; do not poll.** When the game announces a change -- a Blueprint event,
   a function call the script gate can watch, a widget delegate, an object created or destroyed
   (`ue_wrap/core/uobject_listeners.h`) -- hook that event. Reading a value every tick is only for
   a state nothing announces, and its comment says so. Example: the base computer's short circuit
   replaced a 100 ms poll with a watch on `analogDScreenTest_C::shortCircuit`.
3. **A late joiner sees the same world.** Every synced feature says what a peer joining in the middle of it
   sees: the state sent once at the join, a running event replayed, a held action released. A
   window where joining is "not supported" is a bug. See [docs/join.md](docs/join.md).
4. **A packet is checked before it is read.** A receive handler checks the exact payload size,
   the sender's slot, and every field with a limited range, before it uses any of them.
5. **A test waits for events, never for a clock.** A drill (`src/harness/autotest/`) waits on the
   lines a peer prints when it is ready (`rig: READY ...`, `coop/session/rig_ready.h`), never on a
   `Sleep` or a tick count. PASS and FAIL are decided by an event, or at the point after which the
   result cannot change; a timeout may only say INVALID. When a FAIL is known, the drill says it
   at once and runs nothing more.
6. **Every drill has a red.** A switch that disables the change under test (a `[dev]` config
   line), and the drill must FAIL with it on. A green that cannot go red proves nothing.
7. **A drill walks its players.** It moves a peer with the bot director (`coop/dev/director/`),
   along the navmesh, never with `TeleportTo` onto a computed spot, which can land inside
   geometry.

Two things you may leave to us: the build number and message-kind numbers of a wire change are
renumbered when it is merged, so they do not collide with other open requests; and a new function
the script gate watches needs a row in the bytecode fingerprint table
([docs/bytecode-fingerprint.md](docs/bytecode-fingerprint.md)), which is captured from the game.

## Pull requests

**Before you open one,** read the list in "What a review most often changes" above and check your
change against each item. That list is what most of our review time goes to. Then:

- **One concept per request.** Two unrelated fixes are two requests; a change that needs another
  one first says so and names it.
- **Say how to test it.** The body names the repro or the drill arm that shows the change, and its
  red.
- **Say what it touches.** One line: does it change the wire (a message kind, a payload, the build
  number), who decides (host or client), or only the UI, docs or tools.

Fork, branch, open a pull request against `main`. Members of the **Contributors** team push
their branch to this repository instead of a fork. A review checks the three rules, the
principles, the build, the smoke, and the commit and doc shape above. What it changes is added as
our own commits on your branch, so the request shows what changed and why; the maintainer merges
it with a merge commit once it is tested. Only the maintainer merges into `main`. Your commits
keep your authorship in the history, and you keep the copyright on them.

The repository is licensed under the [MIT License](LICENSE). Contributions are accepted under
the same terms (GitHub's inbound = outbound convention). Commits adopted before the license
file existed (2026-08-29) are covered by the same convention; if you authored one and object,
say so in an issue and it will be honoured.

Bug reports: [GitHub issues](https://github.com/VOTV-MP/Multivoid/issues). Chat and questions:
[Discord](https://discord.gg/bA6tGBvGMN). Every report and review that changed the mod is
credited in [docs/credits.md](docs/credits.md).
