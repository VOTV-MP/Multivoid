# publish.ps1 -- the draft-first publish step (design D3), executed by
# release-core's publish job after the judge said PUBLISH. It runs on a checkout
# of the TAG with only .github/ci/*.ps1 and release_sign.py overlaid from main:
# the release CONTENT and identity belong to the commit being released, the
# refuse-to-publish PREDICATES and the signer belong to main and nowhere else.
# Two phases, with the attestation between them (OFFICIAL_BUILD O1):
#   -Phase draft: assets -> DRAFT -> sha256 re-download verify, then the verified
#     zip, main.dll and main.dll.sig are left in -AttestDir for the attest step;
#   -Phase flip: the tag re-read -> flip (prerelease for -dev) -> read-back asserts
#     (prerelease shape; releases/latest tri-state with labeled vacuity).
# A failed attest therefore leaves a DRAFT, never a public release without one.
# Re-runs delete stale DRAFTS only; live releases are never workflow-deleted.

param(
    [Parameter(Mandatory)][string]$TagName,
    [Parameter(Mandatory)][string]$TagSha,
    [Parameter(Mandatory)][ValidateSet('draft', 'flip')][string]$Phase,
    [string]$ArtifactDir,                         # draft: the downloaded build-core artifact (main.dll)
    [string]$AttestDir,                           # draft: where the verified attestation subjects are left
    [string]$Repo = 'VOTV-MP/Multivoid',
    [string[]]$ExtraBodyLines = @()               # e.g. a 'DRILL' marker line (drill matrix, R23)
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'ledger_lib.ps1')

$tag = ConvertFrom-ReleaseTag $TagName
if (-not $tag) { throw "tag '$TagName' fails the grammar (the judge should have refused)" }
if ($TagSha -cnotmatch '^[0-9a-f]{40}\z') { throw "TagSha '$TagSha' is not a full lowercase commit sha" }

# The release hangs on the tag NAME, its assets on TagSha. The tag is re-read from
# the repository before the draft and again right before the flip makes the release public:
# a tag moved after the judge would publish these assets under another commit.
function Assert-TagStillNamesJudgedSha {
    $lines = @(git ls-remote --tags "https://github.com/$Repo.git" "refs/tags/$TagName*")
    if ($LASTEXITCODE -ne 0) { throw "re-reading tag '$TagName' from $Repo failed" }
    $now = Select-TagCommitFromLsRemote -Lines $lines -TagName $TagName
    if ($now -cne $TagSha) { throw "tag '$TagName' now names '$now', not the judged $TagSha -- refusing to publish" }
    Write-Host "tag $TagName still names the judged $TagSha"
}

# --- Flip and read back (the second phase, after the attest step) -----------
function Invoke-FlipAndReadBack {
    Assert-TagStillNamesJudgedSha
    $flipArgs = @('release', 'edit', $TagName, '--repo', $Repo, '--draft=false')
    $flipArgs += $(if ($tag.Dev) { '--prerelease' } else { '--prerelease=false' })
    & gh @flipArgs | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'flip (draft=false) failed' }

    $rel = gh api "repos/$Repo/releases/tags/$TagName" | ConvertFrom-Json
    if ($rel.draft) { throw 'read-back: release still a draft after flip' }
    if ([bool]$rel.prerelease -ne $tag.Dev) { throw "read-back: prerelease=$($rel.prerelease) but tag dev=$($tag.Dev)" }
    Write-Host "read-back: prerelease == tag shape ($($tag.Dev)) ok"

    # releases/latest tri-state with labeled vacuity (R15):
    #   dev publish: latest must NOT be this tag (LATEST_404 = no stable yet, logged, never silent-green).
    #   stable publish: latest MUST be this tag.
    $latestTag = $null
    $latestRaw = gh api "repos/$Repo/releases/latest" 2>$null
    if ($LASTEXITCODE -eq 0 -and $latestRaw) { $latestTag = ($latestRaw | ConvertFrom-Json).tag_name }
    if ($tag.Dev) {
        if ($null -eq $latestTag) { Write-Host 'read-back: LATEST_404 (no stable published yet) -- acceptable, labeled' }
        elseif ($latestTag -eq $TagName) { throw 'read-back: LATEST_IS_THIS -- a dev release surfaced as releases/latest' }
        else { Write-Host "read-back: LATEST_OK_DIFFERENT (latest = $latestTag)" }
    } else {
        if ($latestTag -ne $TagName) { throw "read-back: stable published but releases/latest = '$latestTag'" }
        Write-Host 'read-back: releases/latest == this stable ok'
    }

    Write-Host "published: $TagName @ $TagSha"
    Write-Host 'RITUAL REMINDER: verify the release page, then append the published row to .github/ci/LEDGER.tsv (closes state(N) API-free).'
    if (-not $tag.Dev) {
        # Every game's newest published stable, this one included (its published row is appended after): the whole
        # list each time, so a master's line is replaced, never edited.
        $perGame = Get-NewestPublishedPerGame -Rows (Read-Ledger -Path (Join-Path $PSScriptRoot 'LEDGER.tsv')).Rows
        $perGame[$tag.Game] = [pscustomobject]@{ N = $tag.N }
        Write-Host 'STABLE: set EVERY master''s COOP_LATEST_GAMES to this line, then run .github/ci/verify_latest.ps1:'
        Write-Host "  COOP_LATEST_GAMES=`"$(Format-LatestGames -PerGame $perGame)`""
    }
}

if ($Phase -eq 'flip') {
    $draft = @(gh api "repos/$Repo/releases?per_page=100" --paginate | ConvertFrom-Json |
        Where-Object { $_.tag_name -eq $TagName -and $_.draft })
    if ($draft.Count -ne 1) { throw "flip: expected exactly one DRAFT on $TagName, found $($draft.Count)" }
    # The draft's assets are hashed again against its own body right before it turns public: the verify of the
    # draft phase is not carried across the attest step (the O1 lens C2).
    $want = @{}
    foreach ($m in [regex]::Matches($draft[0].body, '(?m)^sha256:\s*([0-9a-f]{64})\s\s(\S+)\s*$')) { $want[$m.Groups[2].Value] = $m.Groups[1].Value }
    if ($want.Count -lt 1) { throw "flip: the draft body of $TagName names no sha256 line" }
    $flipDl = Join-Path ([System.IO.Path]::GetTempPath()) "multivoid-relflip-$($tag.N)"
    if (Test-Path $flipDl) { Remove-Item -Recurse -Force $flipDl }
    New-Item -ItemType Directory $flipDl | Out-Null
    gh release download $TagName --repo $Repo --dir $flipDl | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'flip: the draft download failed' }
    foreach ($name in $want.Keys) {
        $got = (Get-FileHash -Algorithm SHA256 (Join-Path $flipDl $name)).Hash.ToLowerInvariant()
        if ($got -ne $want[$name]) { throw "flip: $name is $got on the draft, its body says $($want[$name])" }
        Write-Host "flip: $name still $got"
    }
    Invoke-FlipAndReadBack
    return
}
if (-not $ArtifactDir) { throw '-Phase draft needs -ArtifactDir' }
if (-not $AttestDir)   { throw '-Phase draft needs -AttestDir' }
# An absolute path, so .NET's zip calls and PowerShell's agree on where it is; and a folder of its own, never a
# root, since it is emptied before use.
$AttestDir = [System.IO.Path]::GetFullPath((Join-Path (Get-Location).Path $AttestDir))
if ((Split-Path -Leaf $AttestDir) -ne '_attest') { throw "-AttestDir must be a folder named _attest, not '$AttestDir'" }

# --- Assets: ONE zip, assembled from the artifact payload (UE4SS_ARC 7.4c/8.3) --
# The artifact carries the tagged cacheless rebuild's main.dll; the zip is
# assembled HERE on the tag's checkout by the one assembler (package.ps1), then
# the identical fail-closed predicate is re-run on the finished file.
$payload = @(Get-ChildItem $ArtifactDir -Filter 'main.dll')
if ($payload.Count -ne 1) { throw "expected exactly one main.dll in $ArtifactDir, found $($payload.Count)" }

# Identity: THREE legs must agree -- the tag, the artifact bytes' own
# VERSIONINFO (strictly stronger than the retired filename check: it reads the
# bytes, which survive any rename), and the tree the manifest is stamped from.
#
# LEG 3 IS AN ASSERTION ABOUT THE CHECKOUT, and it only became a TRUE one on
# 2026-09-01. The workflow used to hand this script a checkout of `main`, which
# the ritual guarantees has already moved: release.md steps 1-3 tag, then bump
# kProtocolVersion N -> N+1, then push both together -- so at publish time main
# reads N+1 while the tag declares N, and leg 3 threw on every release that
# followed the documented steps. It had simply never run: leg 3 landed
# 2026-08-28 (`d693609b`), after the last release (b133-dev, 2026-07-31), and
# b150 was the first tag to reach it -- refusing with
# `'0.9.0n b151' != '0.9.0n b150'`.
#
# release-core.yml now checks out the TAG here and overlays only the *.ps1
# predicates and the release signer from main, so this comparison holds by construction and fails
# exactly when it should: when the tree being packaged is not the one the tag
# names.
$tagPair = "$($tag.Game) b$($tag.N)"
$dllPair = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($payload[0].FullName).ProductVersion
if ($null -eq $dllPair) { $dllPair = '' }
if ($dllPair -cne $tagPair) { throw "artifact main.dll VERSIONINFO says '$dllPair' but the tag declares '$tagPair' -- wrong bytes for this tag" }
$treeTarget = Get-GameTargetFromCMake
$treeProto  = Get-ProtoFromWorktree
$treePair   = "$treeTarget b$treeProto"
if ($treePair -cne $tagPair) { throw "main-checkout identity '$treePair' != tag '$tagPair' -- the generated manifest would lie; publish from a checkout matching the tag" }

# package.ps1 throws on any failure (ErrorActionPreference=Stop propagates);
# its internal Test-PackageZip already ran on the written file.
# -Release: this is the real artifact, so a missing pak or a missing signature is a
# HARD refusal rather than a log line. See package.ps1's -Release for why the two
# lanes had to be told apart -- the header described the difference and nothing
# enforced it.
& (Join-Path $PSScriptRoot 'package.ps1') -PayloadDll $payload[0].FullName -Release
$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$zipName  = Get-PackageZipName -Version (ConvertTo-PackageVersion -GameTarget $treeTarget -Proto $treeProto)
$zipPath  = Join-Path (Join-Path $repoRoot 'build/package') $zipName
if (-not (Test-Path -LiteralPath $zipPath)) { throw "assembled zip not found where package.ps1 writes it: $zipPath" }

# Re-run the identical predicate on the finished file (7.4b), with the EXACT
# payload sha this run handed in.
$payloadSha = (Get-FileHash -Algorithm SHA256 $payload[0].FullName).Hash.ToLowerInvariant()
$zipViolations = @(Test-PackageZip -ZipPath $zipPath -ExpectedPayloadSha256 $payloadSha)
if ($zipViolations.Count -gt 0) { throw ("release zip failed the tree check:`n  " + ($zipViolations -join "`n  ")) }

$assets = @(Get-Item -LiteralPath $zipPath)
$shaMap = @{}
foreach ($a in $assets) { $shaMap[$a.Name] = (Get-FileHash -Algorithm SHA256 $a.FullName).Hash.ToLowerInvariant() }
Write-Host "assets: $($assets.Name -join ', ')"

# --- Stale drafts on this tag are a dead run's scratch: delete ------------
$existing = @(gh api "repos/$Repo/releases?per_page=100" --paginate | ConvertFrom-Json)
foreach ($rel in $existing) {
    if ($rel.tag_name -eq $TagName -and $rel.draft) {
        Write-Host "deleting stale draft release id=$($rel.id)"
        gh api -X DELETE "repos/$Repo/releases/$($rel.id)" | Out-Null
    }
    if ($rel.tag_name -eq $TagName -and -not $rel.draft) {
        throw "live release already on $TagName -- the judge should have said ALREADY_PUBLISHED; refusing"
    }
}

# --- Notes (the changelog authority; judge NOTES_OK already gated on this,
# these are the publish-side backstops) -------------------------------------
$notesPath = Get-ReleaseNotesPath -N $tag.N
if (-not (Test-Path -LiteralPath $notesPath)) { throw "notes file missing: $notesPath (the judge should have refused NOTES_OK)" }
$notes = Get-Content -LiteralPath $notesPath -Raw
$notesViolations = @(Test-ReleaseNotesFormat -Content $notes)
if ($notesViolations.Count -gt 0) { throw "notes format violations: $($notesViolations -join '; ')" }
if (-not (Test-Path -LiteralPath 'docs/install.md')) { throw "docs/install.md missing on the tag's checkout -- the release body links it" }

# --- Draft-first ----------------------------------------------------------
$title = "Multivoid $($tag.Game) b$($tag.N)" + $(if ($tag.Dev) { '-dev' } else { '' })
$body = New-ReleaseBody -SourceSha $TagSha -Sha256ByFile $shaMap -NotesContent $notes -Dev:$tag.Dev -N $tag.N -ExtraLines $ExtraBodyLines

# Backstop asserts on the FINAL body: the completion parser is first-match, so
# exactly ONE source:-grammar line may exist; sha256-grammar line count must
# equal the asset count (a notes/template line matching either grammar is a
# fail-closed refusal here, before anything goes public).
$srcMatches = [regex]::Matches($body, $script:SourceLineRegex)
if ($srcMatches.Count -ne 1) { throw "final body carries $($srcMatches.Count) source:-grammar lines, expected exactly 1" }
$shaMatches = [regex]::Matches($body, $script:Sha256LineRegex)
if ($shaMatches.Count -ne $assets.Count) { throw "final body carries $($shaMatches.Count) sha256:-grammar lines, expected $($assets.Count)" }
$bodyFile = Join-Path ([System.IO.Path]::GetTempPath()) "multivoid-relbody-$($tag.N).md"
Set-Content -LiteralPath $bodyFile -Value $body -Encoding utf8 -NoNewline

Assert-TagStillNamesJudgedSha
gh release create $TagName --repo $Repo --draft --title $title --notes-file $bodyFile @($assets.FullName) | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'draft creation failed' }

# --- SHA256 verify: re-download the uploaded assets and hash-compare ------
$dl = Join-Path ([System.IO.Path]::GetTempPath()) "multivoid-relverify-$($tag.N)"
if (Test-Path $dl) { Remove-Item -Recurse -Force $dl }
New-Item -ItemType Directory $dl | Out-Null
gh release download $TagName --repo $Repo --dir $dl | Out-Host
if ($LASTEXITCODE -ne 0) { throw 'verify download failed' }
foreach ($a in $assets) {
    $back = (Get-FileHash -Algorithm SHA256 (Join-Path $dl $a.Name)).Hash.ToLowerInvariant()
    if ($back -ne $shaMap[$a.Name]) { throw "sha256 mismatch after upload for $($a.Name): local $($shaMap[$a.Name]) vs uploaded $back" }
    Write-Host "sha256 verified: $($a.Name) = $back"
}

# --- The attestation subjects (O1) ------------------------------------------
# The zip as re-downloaded and verified, and the main.dll and main.dll.sig inside it: the DLL's sha256 is the
# one the in-game identity and the lobby claim report, so the release key and GitHub's OIDC identity name the
# same bytes. The attest step reads this folder; the flip waits for it.
if (Test-Path $AttestDir) { Remove-Item -Recurse -Force $AttestDir }
New-Item -ItemType Directory $AttestDir | Out-Null
$verifiedZip = Join-Path $dl $zipName
Copy-Item -LiteralPath $verifiedZip -Destination $AttestDir
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [System.IO.Compression.ZipFile]::OpenRead($verifiedZip)
try {
    foreach ($inner in @('mod/dlls/main.dll', 'mod/dlls/main.dll.sig')) {
        $entry = $archive.GetEntry($inner)
        if ($null -eq $entry) { throw "attestation subject '$inner' is missing from the verified zip" }
        [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, (Join-Path $AttestDir $entry.Name), $false)
    }
} finally { $archive.Dispose() }
$dllBack = (Get-FileHash -Algorithm SHA256 (Join-Path $AttestDir 'main.dll')).Hash.ToLowerInvariant()
if ($dllBack -ne $payloadSha) { throw "the zip's main.dll ($dllBack) is not the artifact's ($payloadSha)" }
Get-ChildItem $AttestDir | ForEach-Object {
    Write-Host "attestation subject: $($_.Name) = $((Get-FileHash -Algorithm SHA256 $_.FullName).Hash.ToLowerInvariant())"
}
Write-Host "DRAFT $TagName holds the verified assets; the attest step signs $AttestDir, then -Phase flip publishes."
