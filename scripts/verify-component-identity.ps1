[CmdletBinding(DefaultParameterSetName='Dll')]
param(
    [Parameter(Mandatory, ParameterSetName='Dll')][string]$ComponentDll,
    [Parameter(Mandatory, ParameterSetName='Dll')][string]$VersionHeader,
    [Parameter(Mandatory, ParameterSetName='Test')][switch]$SelfTest
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Assert-IdentityMetadata($Info, [string]$ExpectedVersion) {
    $expected = @{
        FileVersion = $ExpectedVersion
        ProductVersion = $ExpectedVersion
        OriginalFilename = 'foo_discogger.dll'
        InternalName = 'foo_discogger'
        ProductName = 'foo_discogger'
        CompanyName = 'dayuyu'
        FileDescription = 'Discogger - unofficial community mod for foobar2000'
    }
    foreach ($name in $expected.Keys) {
        if ([string]$Info.$name -cne $expected[$name]) {
            throw "Component identity mismatch: $name"
        }
    }
    if ([string]$Info.LegalCopyright -notmatch '^GNU Lesser General Public License \(LGPL\) [0-9]{4}$') {
        throw 'Historical copyright resource changed or missing.'
    }
}

function Assert-AboutMarkers([byte[]]$Bytes) {
    $text = [Text.Encoding]::Latin1.GetString($Bytes)
    foreach ($marker in @('Unofficial community mod by lxsdd', 'https://github.com/lxsdd/foo_discogger', 'Original author: dayuyu', 'https://github.com/ghDaYuYu/foo_discogger', 'Michael Pujos', 'zoomorph', '1.0.22.114 (lxsdd Mod R114)')) {
        if (-not $text.Contains($marker)) { throw "Compiled About marker missing: $marker" }
    }
}

if ($SelfTest) {
    $fixture = @{
        FileVersion = '1.0.22.114'; ProductVersion = '1.0.22.114'
        OriginalFilename = 'foo_discogger.dll'; InternalName = 'foo_discogger'
        ProductName = 'foo_discogger'; CompanyName = 'dayuyu'
        FileDescription = 'Discogger - unofficial community mod for foobar2000'
        LegalCopyright = 'GNU Lesser General Public License (LGPL) 2026'
    }
    Assert-IdentityMetadata $fixture '1.0.22.114'
    foreach ($name in @($fixture.Keys)) {
        $bad = $fixture.Clone()
        $bad[$name] = 'incorrect'
        $rejected = $false
        try { Assert-IdentityMetadata $bad '1.0.22.114' } catch { $rejected = $true }
        if (-not $rejected) { throw "Incorrect $name accepted." }
    }
    $markers = @('Unofficial community mod by lxsdd', 'https://github.com/lxsdd/foo_discogger', 'Original author: dayuyu', 'https://github.com/ghDaYuYu/foo_discogger', 'Michael Pujos', 'zoomorph', '1.0.22.114 (lxsdd Mod R114)')
    Assert-AboutMarkers ([Text.Encoding]::ASCII.GetBytes(($markers -join '|')))
    foreach ($missing in $markers) {
        $bad = ($markers | Where-Object { $_ -cne $missing }) -join '|'
        $rejected = $false
        try { Assert-AboutMarkers ([Text.Encoding]::ASCII.GetBytes($bad)) } catch { $rejected = $true }
        if (-not $rejected) { throw "Missing About marker accepted: $missing" }
    }
    Write-Host 'PASS: component identity metadata and compiled About marker positive/negative policy.'
    return
}

$header = Get-Content -LiteralPath $VersionHeader -Raw
$parts = foreach ($part in @('MAJOR','MINOR','PATCH','SUB_PATCH')) {
    $matches = [regex]::Matches($header, "(?m)^#define COMPONENT_VERSION_$part\s+([0-9]+)\s*$")
    if ($matches.Count -ne 1) { throw "Ambiguous version header: $part" }
    $matches[0].Groups[1].Value
}
$version = $parts -join '.'
if ([version]$version -le [version]'1.0.22.3') { throw 'Mod candidate must have a distinct version.' }
$path = (Resolve-Path -LiteralPath $ComponentDll).Path
$info = [Diagnostics.FileVersionInfo]::GetVersionInfo($path)
Assert-IdentityMetadata $info $version
Assert-AboutMarkers ([IO.File]::ReadAllBytes($path))
Write-Host "DISCOGGER_MOD_IDENTITY=PASS version=$version component=foo_discogger.dll"
