# Runner-local, exact predecessor build for two-binary upgrade tests only.
# Uses the already verified SDK/dependency staging. No public artifacts.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$pin = '65d99aa91059a1dab4ed627422eab1bcb84d4b0a'
$treePin = '09cb80603d47d8799e7ee9cd58571c18545d71c1'
if ($env:GITHUB_ACTIONS -cne 'true' -or -not $IsWindows) { throw 'Windows GitHub runner only.' }
foreach ($name in @('DISCOGS_OAUTH_CONSUMER_KEY','DISCOGS_OAUTH_CONSUMER_SECRET','DISCOGS_OAUTH_ACCESS_TOKEN','DISCOGS_OAUTH_TOKEN_SECRET','DISCOGGER_QA_MEDIA_DIR')) {
    if ([Environment]::GetEnvironmentVariable($name,'Process')) { throw 'Predecessor build must be secret-free.' }
}
if ($env:CL -or $env:_CL_) { throw 'Predecessor requires a fresh clean compiler environment.' }
$runner = (Resolve-Path -LiteralPath $env:RUNNER_TEMP).Path
$repo = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$stage = Join-Path $runner 'discogger-sdk-probe/foobar2000/foo_discogger'
$manifest = Join-Path $runner 'discogger-native-build-manifest.json'
$output = Join-Path $runner 'discogger-upgrade-predecessor'
$backup = Join-Path $runner ('discogger-predecessor-build-' + [guid]::NewGuid().ToString('N'))
foreach ($path in @($stage,$manifest)) {
    $item = Get-Item -LiteralPath $path
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Invalid existing build stage.' }
}
if (Test-Path -LiteralPath $output) { throw 'Refusing to overwrite predecessor evidence.' }
$sourceSha = if ($env:SOURCE_SHA) { $env:SOURCE_SHA } else { $env:GITHUB_SHA }
$head = (& git -C $repo rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $head -cne $sourceSha -or $head -ceq $pin) { throw 'Current source identity mismatch.' }
$currentRecords = @(Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json)
if ($currentRecords.Count -ne 2) { throw 'Missing current clean build manifest.' }
foreach ($arch in @('Win32','x64')) {
    $records = @($currentRecords | Where-Object { $_.architecture -ceq $arch })
    if ($records.Count -ne 1 -or $records[0].commit -cne $head -or $records[0].clean_nonqa -ne $true) { throw 'Current clean source manifest mismatch.' }
    $dll = Join-Path $stage "$arch/Release/foo_discogger.dll"
    if ((Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash.ToLowerInvariant() -cne $records[0].sha256) { throw 'Current DLL hash mismatch.' }
}
# Fetch only a specific historical object in this repository; no branch checkout.
& git -C $repo cat-file -e "$pin^{commit}" 2>$null
if ($LASTEXITCODE -ne 0) {
    & git -C $repo fetch --no-tags --depth=1 origin $pin
    if ($LASTEXITCODE -ne 0) { throw 'Pinned predecessor fetch failed.' }
}
$commit = (& git -C $repo rev-parse "$pin^{commit}").Trim()
if ($LASTEXITCODE -ne 0 -or $commit -cne $pin) { throw 'Predecessor commit mismatch.' }
$tree = (& git -C $repo rev-parse "$pin^{tree}").Trim()
if ($LASTEXITCODE -ne 0 -or $tree -cne $treePin) { throw 'Predecessor tree mismatch.' }
# Only reuse SDK and dependency versions whose preparation is identical at both source pins.
foreach ($file in @('scripts/probe-official-sdk.ps1','scripts/diagnose-component-compile.ps1','scripts/build-official-sdk-libs.ps1','scripts/normalize-native-bitmaps.ps1','sqlite3ren.h','foo_discogger.vcxproj')) {
    $oldBlob = (& git -C $repo rev-parse "${pin}:$file").Trim()
    if ($LASTEXITCODE -ne 0) { throw 'Predecessor build prerequisite absent.' }
    $newBlob = (& git -C $repo rev-parse "${head}:$file").Trim()
    if ($LASTEXITCODE -ne 0 -or $oldBlob -cne $newBlob) { throw "Dependency preparation changed: $file" }
}
New-Item -ItemType Directory -Path $backup | Out-Null
$sourceZip = Join-Path $backup 'source.zip'
& git -C $repo archive --format=zip --output=$sourceZip $pin
if ($LASTEXITCODE -ne 0) { throw 'Predecessor source archive failed.' }
$source = Join-Path $backup 'source'
Expand-Archive -LiteralPath $sourceZip -DestinationPath $source
$sourceHeader = Get-Content -LiteralPath (Join-Path $source 'version.h') -Raw
if ($sourceHeader -notmatch '(?m)^#define COMPONENT_VERSION_SUB_PATCH 3\s*$') { throw 'Predecessor version header mismatch.' }
$members = @('foo_discogger.dll','foo_discogs_help.html','titleformat_help.css','foo_discogger.dll.db')
$hash = { param($Path) (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant() }
$originalManifest = [IO.File]::ReadAllBytes($manifest)
$heldStage = Join-Path $backup 'current-component'
$savedSha = $env:SOURCE_SHA
$savedCL = $env:CL
$completed = $false
try {
    # The original build script has a fixed component location. Move aside only
    # the current *runner-local build copy*, never the repository checkout.
    Move-Item -LiteralPath $stage -Destination $heldStage
    New-Item -ItemType Directory -Path $stage | Out-Null
    # The historical tree contains a prebuilt 1.0.20 beta package. It is not
    # an input to this build, and must not enter the staging copy.
    foreach ($entry in @(Get-ChildItem -LiteralPath $source -Force)) {
        if ($entry.Name -ceq 'compiled_beta') { continue }
        Copy-Item -LiteralPath $entry.FullName -Destination $stage -Recurse
    }
    $jansson = Join-Path $stage 'jansson'
    New-Item -ItemType Directory -Path $jansson -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $runner 'discogger-jansson-2.14/src/jansson.h') -Destination (Join-Path $jansson 'jansson.h') -Force
    foreach ($arch in @('Win32','x64')) {
        if (Test-Path -LiteralPath (Join-Path $stage "$arch/Release/foo_discogger.dll")) { throw 'Unexpected prebuilt predecessor DLL.' }
    }
    $env:SOURCE_SHA = $pin
    # The historical script's ordinary build has no QA macro in a fresh step.
    # -CleanNonQa would require an unnecessary prior QA build; independently
    # verify actual version, PE and absence of QA markers below instead.
    # The pinned 1.0.22.3 builder reads only GITHUB_SHA for its manifest.
    # Scope the legacy input to that invocation, including failure paths.
    $savedGitHubSha = $env:GITHUB_SHA
    try {
        $env:GITHUB_SHA = $pin
        & (Join-Path $source 'scripts/build-component-dll.ps1')
    } finally {
        $env:GITHUB_SHA = $savedGitHubSha
    }
    $oldRecords = @(Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json)
    if ($oldRecords.Count -ne 2) { throw 'Incomplete predecessor manifest.' }
    New-Item -ItemType Directory -Path $output | Out-Null
    foreach ($arch in @('Win32','x64')) {
        $records = @($oldRecords | Where-Object { $_.architecture -ceq $arch })
        if ($records.Count -ne 1 -or $records[0].commit -cne $pin) { throw 'Predecessor build manifest identity mismatch.' }
        $dll = Join-Path $stage "$arch/Release/foo_discogger.dll"
        $bytes = [IO.File]::ReadAllBytes($dll)
        $sha = & $hash $dll
        if ($sha -cne $records[0].sha256 -or $bytes.Length -ne $records[0].bytes) { throw 'Predecessor build hash mismatch.' }
        if ([Diagnostics.FileVersionInfo]::GetVersionInfo($dll).FileVersion -cne '1.0.22.3') { throw 'Predecessor DLL version resource mismatch.' }
        foreach ($marker in @('DISCOGGER_QA_RUNNER','DISCOGGER_QA_MEDIA_DIR','DISCOGGER_NATIVE_JSON_ROLLBACK_QA','DISCOGGER_NATIVE_PROFILE_MIGRATION_QA')) {
            if ([Text.Encoding]::Latin1.GetString($bytes).Contains($marker) -or [Text.Encoding]::Unicode.GetString($bytes).Contains($marker)) { throw 'QA marker in predecessor DLL.' }
        }
        $archRoot = Join-Path $output $arch
        $memberRoot = Join-Path $archRoot 'members'
        New-Item -ItemType Directory -Path $memberRoot | Out-Null
        $hashes = @{}
        foreach ($name in $members) {
            $from = if ($name -ceq 'foo_discogger.dll') { $dll } else { Join-Path $source $name }
            $to = Join-Path $memberRoot $name
            Copy-Item -LiteralPath $from -Destination $to
            $hashes[$name] = & $hash $from
            if ((& $hash $to) -cne $hashes[$name]) { throw 'Predecessor member copy mismatch.' }
        }
        @{ source_sha=$pin; source_tree=$treePin; version='1.0.22.3'; architecture=$arch; clean_nonqa=$true; members=$hashes } |
            ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $archRoot 'manifest.json') -Encoding utf8
    }
    $completed = $true
} finally {
    $env:SOURCE_SHA = $savedSha
    $env:CL = $savedCL
    # Restore the current exact build copy and manifest even on old build failure.
    if (Test-Path -LiteralPath $heldStage) {
        if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
        Move-Item -LiteralPath $heldStage -Destination $stage
    }
    [IO.File]::WriteAllBytes($manifest,$originalManifest)
    foreach ($arch in @('Win32','x64')) {
        $record = @($currentRecords | Where-Object { $_.architecture -ceq $arch })[0]
        if ((& $hash (Join-Path $stage "$arch/Release/foo_discogger.dll")) -cne $record.sha256) { throw 'Current DLL restoration failed.' }
    }
    if (-not $completed -and (Test-Path -LiteralPath $output)) { Remove-Item -LiteralPath $output -Recurse -Force }
    Remove-Item -LiteralPath $backup -Recurse -Force
}
Write-Host "DISCOGGER_PREDECESSOR_LOCAL_BUILD=PASS source=$pin (runner only; no upload)"
