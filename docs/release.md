# Releasing

## What a release is

A release is a tag, `v<game>-b<N>` for a stable or `v<game>-b<N>-dev` for a prerelease, whose
page carries one package zip, `Pelmentor-Multivoid-<major>.<minor>.<build>.zip`, and its
SHA256. The zip is assembled by `.github/ci/package.ps1` from the tagged build's `main.dll`,
and the bytes are CI's cacheless rebuild of the tagged source, published by the release lane
(`.github/workflows/release-trampoline.yml` into `release-core.yml`). The page body has one
writer: a dev disclaimer, then what is new (the notes file for that build), then the install
steps with a link to [install.md](install.md), then the build provenance (the source commit and
the checksum).

The zip also carries `mod/dlls/main.dll.sig`, the release signature, made in the publish job
with the `release` environment's key. The `release` environment holds the release key. It has
the maintainer as its required reviewer, with self-review allowed and administrators unable to
bypass it, and it deploys only to tags `v*` and the branch `main`. Rulesets hold those refs:
only an administrator may create, move or delete a `v*` tag or push to `main`, since either
reaches the key. `release_sign.py keygen` refuses to set a key unless the environment and those
rulesets stand as described here.

From b366 on, the zip, `main.dll` and `main.dll.sig` are also attested by the release workflow
before the release turns public: the publish job makes the DRAFT and verifies it, attests the
three files (`actions/attest`, Sigstore), and only then flips the draft. A failed attest leaves a
draft, never a public release without its attestation. Anyone checks a file with
`gh attestation verify <file> --repo VOTV-MP/Multivoid --signer-workflow VOTV-MP/Multivoid/.github/workflows/release-core.yml@refs/heads/main`;
the signer is pinned to the release workflow on `main`, because `--repo` alone accepts any
workflow of the repository and a signer without its ref accepts a branch copy of it. A release
before b366 carries no attestation and fails that check like any other file. A tag is run by
the trampoline AS IT STANDS AT THAT TAG, so a tag cut before the attestation landed lacks its
permissions and its run fails at the start, before any draft.

Build numbers are minted in one place, the append-only, human-written ledger
`.github/ci/LEDGER.tsv`. A tag or a release page is a deletable platform object and a drift
detector, never the authority. The identity a release carries is the version pair on
[versioning.md](versioning.md).

Dev releases are rare, end-of-session acts: the cacheless CI build takes most of an hour, so a
release is fired as the last thing; its publish job waits for the maintainer's approval of the
`release` environment, while every iteration runs on local builds.

## The procedure

1. **The gate.** The checks on [../CONTRIBUTING.md](../CONTRIBUTING.md) have passed on the commit
   being released: a Release build, deployed, and a two-peer smoke of at least thirty seconds with
   clean logs; for a stable, a play session by a person. The smoke's host log carries `config-selftest: DONE fail=0` (the
   smoke run with `VOTVCOOP_RUN_CONFIG_SELFTEST=1`), and every peer's log carries
   `repertoire selftest: PASS` and `font selftest: DONE fail=0`. Run `.github/ci/tripwires.ps1`
   and keep its output; it advises and never blocks.

   **The relay gate blocks.** Run

   ```
   Drill the deployed relay against its token before the release goes out.
   ```

   and it must pass. The mod fails closed on a signaling relay that does not challenge it, so a
   build published against an old relay loses peer-to-peer for every install at once. If the
   services need a redeploy, redeploy the signaling relay and the master together (the recipe is
   in `server/README.md`), run the gate, then publish. Also confirm a join request
   for a direct lobby returns the host's identity; without it a password-locked direct lobby
   cannot be joined from the browser.
2. **The changelog.** Write `.github/ci/notes/b<N>.md` by the rules in
   `.github/ci/notes/README.md`: plain bullets, no heading, verbs that are status claims,
   anchored to the protocol header's consume comment and the git range. Show it to the
   maintainer before the tag is pushed; the judge refuses a tag whose notes file is missing or
   malformed, and only a person judges whether the prose is true.
3. **Tag HEAD.** `git tag v<game>-b<N>[-dev]`, where HEAD's build number is N and the game is
   the target in `src/votv-coop/CMakeLists.txt`, written without dashes.
4. **The consume commit.** Bump the build number from N to N+1 in `coop/net/protocol.h` and
   append the consume row to the ledger:

   ```
   consume<TAB>N<TAB><game><TAB>v<game>-b<N>[-dev]<TAB><tag commit sha><TAB>YYYY-MM-DD
   ```
5. **One atomic push.** `git push --atomic origin main v<game>-b<N>[-dev]`, so the row and the
   tag reach the remote together and the number is unique there from that moment.
6. **Watch the run to green.** The judge refuses with a labelled verdict on any missed
   precondition; a refusal is stateless, so fix the cause and re-run (dispatch `release-core`
   on `main` with the tag). The publish job waits for the maintainer's approval of the `release`
   environment; a run waiting for that approval still holds the `release` concurrency group,
   so a re-run queues behind it until the deployment is approved or rejected. A run whose
   environment has no key fails when that job starts. Until the repository variable
   `MULTIVOID_ATTEST_PROVEN` is `true`, the run stops at the attested DRAFT: download its zip,
   check it and the `main.dll` and `main.dll.sig` inside with the verify command above, then run
   `pwsh .github/ci/publish.ps1 -Phase flip -TagName <tag> -TagSha <sha>` and set the variable,
   so the next release flips on its own. The release is done when the page shows the asset and
   its SHA256; the failure email is the only backstop.
7. **The published row.** Append `published` with the same N, game, tag, commit and today's
   date, and push it while watching the green run.
8. **The update check.** For a stable, set `COOP_LATEST_GAMES` in the official master's environment to
   the line the publish step printed -- every game version's newest stable, from the ledger, the
   whole list each time -- and restart it (a player reads the check from the master they chose,
   [master-server.md](master-server.md)); the in-game line informs and never gates a join. A dev release skips this unless it is retiring an older
   cohort, since the client has no dev-or-stable axis and compares the build number alone. Then
   `.github/ci/verify_latest.ps1` must pass: it asks the official master
   (`kOfficialMaster`) for every game's newest release and for the 0.9.0n pair older clients
   read, and a master left behind fails it (`-AllowDev` when the master was pointed at a prerelease on
   purpose).
   If `src/votv-coop/assets/thanks/thanks.txt` changed since the last release, publish it to
   the master's `COOP_THANKS_FILE` too: the build embeds it, the master serves it, and the higher
   `revision` wins in the game, so the two are kept equal. **Put it in place atomically** -- copy
   beside the target and `mv` onto it, never write over it in place. A plain copy truncates the
   destination first, and a read landing in that window sees a file it cannot serve whole. The
   master answers such a moment by serving its last good copy rather than "no list", which keeps
   an in-place write from costing players their cached list; an atomic move means no reader ever
   sees the seam at all.
9. **The mod store.** Upload the same zip to the package listing; never delete a listed version,
   deprecate it.

## When something goes wrong

- **A judge refusal** names its check. Fix the cause and re-run; nothing to clean up.
- **A fingerprint refusal** means the runner toolchain or the build workflow moved since the last
  proven-runnable smoke: dispatch the build workflow cacheless, smoke its bytes locally, commit
  the run's fingerprint dump as `.github/ci/fingerprint.json`, re-run the release.
- **A tag on the wrong commit**, before publish: retag only toward the ledger row's commit and
  force-push the tag.
- **A wrongly chosen number**, never published: append a `burn` row and push it at once; numbers
  are cheap, and the public sequence keeps its gaps.
- **A retraction**, when published bytes must go: delete the release page and the tag, append a
  `retracted` row, push now. A retracted number never republishes; fixed bytes take a new number.
  For a stable, roll the master's update-check values back and restart it, then run the
  verify script again.
- **A re-run on a completed tag** is a no-op that touches no asset. A tag or body mismatch is
  reconciled by hand; the workflow never overwrites a live release.

## The ledger

A row is `kind<TAB>N<TAB>game<TAB>tagName<TAB>sourceSha<TAB>date`. The kinds are `consume` (the
number is expected), `published` (a person closed it), and the terminal `burn` and `retracted`.
`.github/ci/ledger_lint.ps1` runs advisory in every CI build and enforcing in every release run,
and locally at any time.

## What the code enforces, so no release re-implements it

- Two peers play together only on a byte-equal version pair: the browser's warning, the join
  handshake's refusal, and the packet header's backstop. Old cohorts keep playing among
  themselves.
- The loader loads the fixed contract name `Mods/Multivoid/dlls/main.dll`, and the entry refuses
  to start beside a leftover install of the old standalone loader, with a dialog. The pair rides
  the DLL's own version resource, and both the deploy script and the publish step fail closed on
  a mismatch with the tree or the tag.
- The latest-release pointer never surfaces a prerelease, asserted at publish; the in-game "dev"
  wording is computed from the numbers, and no dev axis exists in the identity.
- The judge, the fingerprint and the ledger predicates live in `.github/ci/` and execute from
  the main branch's head, where editing them is a protected act. The publish job checks out the
  tag for the release content and identity and overlays only those predicates and the release
  signer from main, so the refuse-to-publish logic is never readable from a tag.
