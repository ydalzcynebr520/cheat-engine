<#
  package_dist.ps1 - assemble the trimmed "BlackCat (EvoDrv Edition)" package

  Input : Cheat Engine\bin (after ci\brand_patch.ps1 + a 64-bit build) + build\evodrv.dll
  Output: dist\BlackCat-win64\...  and  dist\BlackCat-win64.zip

  What is KEPT (common 64-bit Windows debugging workflow, Simplified Chinese only):
    - blackcat.exe + lua53-64.dll (Lua runtime)
    - main.lua / class.lua / classwrapper.lua / defines.lua (Lua bootstrap)
    - commonmodulelist.txt, donottrace.txt, overlay.fx
    - win64\dbghelp.dll, sqlite3.dll, symsrv.dll, symsrv.yes (symbols / sqlite)
    - clibs64\lfs.dll (required by autorun scripts)
    - include\ : only the 6 headers needed by celib.lua / SpeedhackV3.lua ({$c} blocks)
    - plugins\evodrv.dll + autorun\evodrv.lua (EvoDrv driver bridge)
    - languages\language.ini (forced zh_CN) + languages\zh_CN\ (blackcat*.po + LCL/script po)
    - autorun\ : autosave, savesession, SpeedhackV3, evodrv, celib + small helper scripts
    - docs\EVODRV_INTERFACE.md

  What is REMOVED:
    - 32-bit exe / win32 dirs / clibs32 / lua53-32.dll / AVX2 exe (not built at all)
    - DirectX overlay hooks, libmikmod, libipt, trainer templates, lua_extra\, win64\old\
    - celua.txt (Lua API reference doc), duplicate root-level .po files
    - autorun scripts for java/dotnet/mono/ceshare/ceshare/patchscan/versioncheck/pseudocode etc.
    - other languages: only Simplified Chinese (zh_CN) is shipped
    - unused C headers: include\ keeps only 6 headers for SpeedhackV3 / celib
#>
[CmdletBinding()]
param(
    [string]$BinDir     = 'Cheat Engine\bin',
    [string]$PluginDll  = 'build\evodrv.dll',
    [string]$OutRoot    = 'dist',
    [string]$Name       = 'BlackCat-win64'
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$binFull  = Join-Path $repoRoot $BinDir
$outFull  = Join-Path $repoRoot $OutRoot
$stage    = Join-Path $outFull $Name
$zipPath  = Join-Path $outFull ($Name + '.zip')

if (-not (Test-Path -LiteralPath $binFull)) { throw "BinDir not found: $binFull" }

if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
if (Test-Path -LiteralPath $zipPath) { Remove-Item -LiteralPath $zipPath -Force }
New-Item -ItemType Directory -Force -Path $stage | Out-Null

$script:copied = 0

function Copy-Into {
    param(
        [Parameter(Mandatory)][string]$Source,
        [Parameter(Mandatory)][string]$DestRel,
        [switch]$Required
    )
    if (-not (Test-Path -LiteralPath $Source -PathType Leaf)) {
        if ($Required) { throw "Required file missing: $Source" }
        Write-Host "  [skip] missing: $Source"
        return
    }
    $dst = Join-Path $stage $DestRel
    $dstDir = Split-Path -Parent $dst
    if (-not (Test-Path -LiteralPath $dstDir)) { New-Item -ItemType Directory -Force -Path $dstDir | Out-Null }
    Copy-Item -LiteralPath $Source -Destination $dst -Force
    $script:copied++
}

function Copy-IntoFromBin {
    param([Parameter(Mandatory)][string]$Rel, [string]$DestRel = $Rel, [switch]$Required)
    Copy-Into -Source (Join-Path $binFull $Rel) -DestRel $DestRel -Required:$Required
}

Write-Host '== root runtime files =='
Copy-IntoFromBin 'blackcat.exe' -Required
Copy-IntoFromBin 'lua53-64.dll' -Required
foreach ($f in 'main.lua', 'class.lua', 'classwrapper.lua', 'defines.lua',
               'commonmodulelist.txt', 'donottrace.txt', 'overlay.fx') {
    Copy-IntoFromBin $f -Required:($f -in 'main.lua', 'class.lua', 'classwrapper.lua', 'defines.lua')
}

Write-Host '== win64 runtime dlls =='
foreach ($f in 'dbghelp.dll', 'sqlite3.dll', 'symsrv.dll', 'symsrv.yes') {
    Copy-IntoFromBin "win64\$f" -Required:($f -in 'dbghelp.dll', 'sqlite3.dll')
}

Write-Host '== lua c libraries =='
Copy-IntoFromBin 'clibs64\lfs.dll'

Write-Host '== C headers (minimal set for celib.lua / SpeedhackV3.lua) =='
foreach ($f in '_mingw.h', 'celib.h', 'stdarg.h', 'stddef.h', 'stdint.h', 'vadefs.h') {
    Copy-IntoFromBin "include\$f" -DestRel "include\$f" -Required:($f -in 'celib.h', 'stddef.h', 'stdint.h')
}

Write-Host '== EvoDrv plugin =='
Copy-Into -Source (Join-Path $repoRoot $PluginDll) -DestRel 'plugins\evodrv.dll' -Required

Write-Host '== autorun (trimmed) =='
$autorunKeep = @(
    'AddToNewGroup.LUA',
    'autosave.LUA',
    'celib.lua',
    'copytoclipboardastext.lua',
    'evodrv.lua',
    'luasymbols.lua',
    'savesession.lua',
    'SpeedhackV3.lua',
    'threadsafegui.lua',
    'Lua files in this folder get executed automatically.txt',
    'custom\Lua files in this folder get executed automatically as well.txt',
    'images\export128x128.png',
    'images\import128x128.png'
)
foreach ($f in $autorunKeep) {
    Copy-IntoFromBin "autorun\$f" -Required:($f -in 'evodrv.lua', 'celib.lua', 'SpeedhackV3.lua')
}

Write-Host '== languages (Simplified Chinese only) =='
$langOut = Join-Path $stage 'languages'
New-Item -ItemType Directory -Force -Path $langOut | Out-Null
# Force Simplified Chinese regardless of the host Windows display language.
[System.IO.File]::WriteAllText((Join-Path $langOut 'language.ini'),
    "[Language]`r`nPreferedLanguage=zh_CN`r`n", [System.Text.Encoding]::ASCII)

$langDir = Join-Path $binFull 'languages\zh_CN'
if (-not (Test-Path -LiteralPath $langDir -PathType Container)) { throw "Missing language dir: $langDir" }
$poMap = @(
    @{ Src = 'cheatengine.po';        Dest = 'blackcat.po';        Required = $false },
    @{ Src = 'cheatengine-x86_64.po'; Dest = 'blackcat-x86_64.po'; Required = $false },
    @{ Src = 'lclstrconsts.po';       Dest = 'lclstrconsts.po';    Required = $false },
    @{ Src = 'SaveSessions.po';       Dest = 'SaveSessions.po';    Required = $false }
)
$poCopied = 0
foreach ($m in $poMap) {
    $src = Join-Path $langDir $m.Src
    if (-not (Test-Path -LiteralPath $src -PathType Leaf)) {
        $alt = Join-Path $langDir ($m.Src -replace '^cheatengine', 'blackcat')
        if (Test-Path -LiteralPath $alt -PathType Leaf) { $src = $alt }
    }
    if (Test-Path -LiteralPath $src -PathType Leaf) {
        Copy-Into -Source $src -DestRel "languages\zh_CN\$($m.Dest)"
        $poCopied++
    } elseif ($m.Required) {
        throw "Required translation missing: $src"
    }
}
if ($poCopied -eq 0) { throw 'No zh_CN translation files were packaged' }

Write-Host '== docs =='
Copy-Into -Source (Join-Path $repoRoot 'evodrv\EVODRV_INTERFACE.md') -DestRel 'docs\EVODRV_INTERFACE.md' -Required

# ---------------------------------------------------------------------------
# Report + zip
# ---------------------------------------------------------------------------
$files = Get-ChildItem -LiteralPath $stage -Recurse -File | Sort-Object FullName
$total = ($files | Measure-Object Length -Sum).Sum
Write-Host ''
Write-Host "== package contents ($($files.Count) files, $([math]::Round($total / 1MB, 2)) MB) =="
foreach ($f in $files) {
    $rel = $f.FullName.Substring($stage.Length + 1)
    Write-Host ("{0,10}  {1}" -f $f.Length, $rel)
}

Write-Host ''
Write-Host '== zip =='
Compress-Archive -LiteralPath $stage -DestinationPath $zipPath -CompressionLevel Optimal -Force
$zip = Get-Item -LiteralPath $zipPath
$sha = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()
Write-Host "zip     : $($zip.FullName)"
Write-Host "size    : $([math]::Round($zip.Length / 1MB, 2)) MB"
Write-Host "sha256  : $sha"
Write-Host "copied  : $script:copied files"