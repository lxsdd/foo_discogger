param(
    [Parameter(Mandatory=$true)]
    [ValidateSet('x86','x64')]
    [string]$Architecture
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$Repo = Split-Path -Parent $PSScriptRoot
$Vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $Vswhere)) {
    throw 'vswhere.exe not found. Windows C++ build tools are required.'
}
$InstallPath = (& $Vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
if (-not $InstallPath) { throw 'Visual Studio with MSVC x86/x64 tools not found.' }
$VcVars = Join-Path $InstallPath 'VC\Auxiliary\Build\vcvarsall.bat'
if (-not (Test-Path -LiteralPath $VcVars)) { throw "Missing VC environment: $VcVars" }

$TempRoot = if ($env:RUNNER_TEMP) { $env:RUNNER_TEMP } else { [IO.Path]::GetTempPath() }
$Work = Join-Path $TempRoot "discogger-msvc-tests-$Architecture"
New-Item -ItemType Directory -Force -Path $Work | Out-Null
$Batch = Join-Path $Work 'compile-and-test.cmd'
$Sources = @(
    'artwork_retry_test.cpp',
    'http_status_parser_test.cpp',
    'http_stream_test.cpp',
    'search_responses_test.cpp',
    'html_numeric_entity_test.cpp',
    'crc32_test.cpp',
    'mapping_snapshot_test.cpp',
    'collaboration_fallback_test.cpp',
    'short_mix_test.cpp',
    'search_visibility_test.cpp',
    'artist_search_pages_test.cpp',
    'artist_projection_test.cpp',
    'artist_activation_test.cpp',
    'artist_selection_completion_test.cpp',
    'search_request_epoch_test.cpp',
    'preview_selection_test.cpp',
    'preview_completion_test.cpp',
    'artist_artwork_count_test.cpp',
    'preview_restore_test.cpp',
    'duration_match_test.cpp',
    'result_alignment_test.cpp',
    'release_id_test.cpp',
    'master_page_transaction_test.cpp',
    'master_full_versions_test.cpp',
    'collection_transaction_test.cpp',
    'release_tree_snapshot_test.cpp',
    'version_requests_test.cpp',
    'version_expand_test.cpp',
    'tree_text_test.cpp',
    'pending_expansion_test.cpp',
    'row_reorder_test.cpp',
    'write_safety_test.cpp',
    'tag_deletion_preflight_test.cpp',
    'multivalue_fields_test.cpp',
    'cache_lru_test.cpp',
    'cache_expiry_test.cpp',
    'artist_refresh_test.cpp',
    'artist_load_ownership_test.cpp',
    'cache_pages_test.cpp',
    'atomic_cache_file_test.cpp',
    'cache_persist_test.cpp',
    'directory_cache_transaction_test.cpp',
    'cfg_snapshot_ops_test.cpp',
    'async_write_lease_test.cpp',
    'artwork_noop_test.cpp',
    'artwork_identity_native_test.cpp',
    'thumbnail_bounds_test.cpp',
    'file_size_units_test.cpp',
    'sqlite_symbol_namespace_test.cpp',
    'number_index_benchmark.cpp',
    'interruptible_wait_test.cpp'
)
$Commands = [System.Collections.Generic.List[string]]::new()
$Commands.Add('@echo off')
$Commands.Add('setlocal')
$Commands.Add("call `"$VcVars`" $Architecture > nul")
$Commands.Add('if errorlevel 1 exit /b 91')
$Commands.Add('where cl')
$Commands.Add('if errorlevel 1 exit /b 92')
foreach ($file in $Sources) {
    $stem = [IO.Path]::GetFileNameWithoutExtension($file)
    $source = Join-Path (Join-Path $Repo 'tests') $file
    if (-not (Test-Path -LiteralPath $source)) { throw "Missing unit source: $source" }
    $exe = Join-Path $Work "$stem.exe"
    $obj = Join-Path $Work "$stem.obj"
    $optimization = if ($file -eq 'number_index_benchmark.cpp') { '/O2' } else { '' }
    $Commands.Add("cl /nologo /std:c++17 /EHsc /W4 /WX $optimization /Fo:`"$obj`" /Fe:`"$exe`" `"$source`"")
    $Commands.Add('if errorlevel 1 exit /b 93')
    $Commands.Add("`"$exe`"")
    $Commands.Add('if errorlevel 1 exit /b 94')
    if ($file -eq 'artwork_identity_native_test.cpp') {
        # The SDK component uses C++20/char8_t. Test the identical Unicode
        # fixture in that mode before launching the full SDK/DLL build.
        $cpp20Exe = Join-Path $Work "$stem-cpp20.exe"
        $cpp20Obj = Join-Path $Work "$stem-cpp20.obj"
        $Commands.Add("cl /nologo /std:c++20 /EHsc /W4 /WX /Fo:`"$cpp20Obj`" /Fe:`"$cpp20Exe`" `"$source`"")
        $Commands.Add('if errorlevel 1 exit /b 97')
        $Commands.Add("`"$cpp20Exe`"")
        $Commands.Add('if errorlevel 1 exit /b 98')
        $Commands.Add("echo DISCOGGER_NATIVE_IDENTITIES_CXX20_${Architecture}=PASS")
    }
    if ($file -eq 'duration_match_test.cpp') {
        # The production Release configurations use /fp:fast. Verify the
        # nonfinite guard in that mode as well as the ordinary unit build.
        $fastExe = Join-Path $Work "$stem-fast.exe"
        $fastObj = Join-Path $Work "$stem-fast.obj"
        $Commands.Add("cl /nologo /std:c++17 /EHsc /W4 /WX /fp:fast /Fo:`"$fastObj`" /Fe:`"$fastExe`" `"$source`"")
        $Commands.Add('if errorlevel 1 exit /b 95')
        $Commands.Add("`"$fastExe`"")
        $Commands.Add('if errorlevel 1 exit /b 96')
        $Commands.Add("echo DISCOGGER_DURATION_FP_FAST_${Architecture}=PASS")
    }
}
# Compile actual Fetcher OAuth method bodies with synthetic library/HTTP boundaries.
# Executes in this batch's exact x86/x64 VC environment; no OAuth or network.
$OauthOriginalTest = Join-Path $Repo 'tests/fetch_oauth_original_test.py'
$Commands.Add("python `"$OauthOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 99')
$Commands.Add("python `"$OauthOriginalTest`" --compiler cl --qa")
$Commands.Add('if errorlevel 1 exit /b 100')
$TitleOriginalTest = Join-Path $Repo 'tests/title_veto_original_test.py'
$Commands.Add("python `"$TitleOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 101')
$CacheOriginalTest = Join-Path $Repo 'tests/release_cache_original_test.py'
$Commands.Add("python `"$CacheOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 102')
$AutofillOriginalTest = Join-Path $Repo 'tests/tree_autofill_original_test.py'
$Commands.Add("python `"$AutofillOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 103')
$CoordinateOriginalTest = Join-Path $Repo 'tests/tree_coordinate_original_test.py'
$Commands.Add("python `"$CoordinateOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 104')
$PersistentOriginalTest = Join-Path $Repo 'tests/persistent_store_original_test.py'
$Commands.Add("python `"$PersistentOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 105')
$Commands.Add("python `"$PersistentOriginalTest`" --compiler cl --mode metrics")
$Commands.Add('if errorlevel 1 exit /b 106')
$FormatterOriginalTest = Join-Path $Repo 'tests/tree_formatter_original_test.py'
$Commands.Add("python `"$FormatterOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 107')
$VersionInsertOriginalTest = Join-Path $Repo 'tests/version_insert_original_test.py'
$Commands.Add("python `"$VersionInsertOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 108')
$VersionPublicationOriginalTest = Join-Path $Repo 'tests/version_publication_original_test.py'
$Commands.Add("python `"$VersionPublicationOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 109')
$MasterScopeOriginalTest = Join-Path $Repo 'tests/master_scope_original_test.py'
$Commands.Add("python `"$MasterScopeOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 110')
$FieldOriginalTest = Join-Path $Repo 'tests/formatter_field_original_test.py'
$FunctionOriginalTest = Join-Path $Repo 'tests/formatter_function_original_test.py'
$Commands.Add("python `"$FieldOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 111')
$Commands.Add("python `"$FunctionOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 112')
$ArithmeticOriginalTest = Join-Path $Repo 'tests/formatter_arithmetic_original_test.py'
$Commands.Add("python `"$ArithmeticOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 113')
$EncodedArrayOriginalTest = Join-Path $Repo 'tests/encoded_array_original_test.py'
$Commands.Add("python `"$EncodedArrayOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 114')
$JoinOriginalTest = Join-Path $Repo 'tests/join_original_test.py'
$Commands.Add("python `"$JoinOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 115')
$BranchStateOriginalTest = Join-Path $Repo 'tests/branch_state_original_test.py'
$Commands.Add("python `"$BranchStateOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 116')
$TrackerOriginalTest = Join-Path $Repo 'tests/tree_tracker_original_test.py'
$Commands.Add("python `"$TrackerOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 117')
$TrackerSelectionOriginalTest = Join-Path $Repo 'tests/tracker_selection_original_test.py'
$Commands.Add("python `"$TrackerSelectionOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 119')
$ArtworkVisibleOriginalTest = Join-Path $Repo 'tests/artwork_visible_original_test.py'
$Commands.Add("python `"$ArtworkVisibleOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 118')
$NegativeCacheEvictionOriginalTest = Join-Path $Repo 'tests/negative_cache_eviction_original_test.py'
$Commands.Add("python `"$NegativeCacheEvictionOriginalTest`" --compiler cl")
$Commands.Add('if errorlevel 1 exit /b 120')
$Commands.Add('exit /b 0')
[IO.File]::WriteAllLines($Batch, $Commands, [Text.Encoding]::ASCII)
Write-Host "Compiling portable Discogger unit tests with MSVC for $Architecture."
& $env:ComSpec /d /c $Batch
if ($LASTEXITCODE -ne 0) { throw "MSVC $Architecture unit tests failed with exit code $LASTEXITCODE" }
Write-Host "PASS: native MSVC $Architecture C++17 unit tests."
