<#
  package_dist.ps1 - assemble the trimmed "Cheat Engine EvoDrv Edition" package

  Input : Cheat Engine\bin (after a 64-bit build) + build\evodrv.dll
  Output: dist\CheatEngine-Evo-win64\...  and  dist\CheatEngine-Evo-win64.zip

  What is KEPT (common / needed for a 64-bit Windows debugging workflow):
    - cheatengine-x86_64.exe + lua53-64.dll (Lua runtime)
    - main.lua / class.lua / classwrapper.lua / defines.lua (Lua bootstrap)
    - celua.txt (Lua API help), commonmodulelist.txt, donottrace.txt, overlay.fx
    - win64\dbghelp.dll, sqlite3.dll, symsrv.dll, symsrv.yes (symbols / pointer scan)
    - clibs64\lfs.dll (required by autorun:autosave / savesession)
    - include\ (header set used by {$c} C code and by SpeedhackV3)
    - plugins\evodrv.dll (our driver bridge) + autorun\evodrv.lua
    - languages: language.ini + zh_CN + zh_TW + translation files of kept scripts
    - autorun: only the scripts of kept features (scan/table/debug/Lua/speedhack/...)

  What is REMOVED:
    - 32-bit exe / win32 dirs / clibs32 / lua53-32.dll / AVX2 exe (not built at all)
    - DirectX overlay hooks (CED3D9/10/11Hook*.dll, d3dhook*.dll) -> trainer D3D overlay
    - libmikmod*.dll (trainer music), libipt-*.dll (Intel PT / Ultimap2)
    - trainer generator templates (standalonephase1.dat, tiny.dat)
    - lua_extra\ (standalone lua/luac dev tools), win64\old\ (legacy dbghelp)
    - autorun scripts: java*, dotnet*, monoscript, ceshare, andtools, babyce,
      bigendian, emurpm, ultimap2, patchscan, modulelistscan, splitscanintonewtab,
      affinity, cpuid, luahook, MethodInvokeDialog, versioncheck (update check)
    - their data folders: autorun\ceshare, autorun\java, autorun\dlls, autorun\forms,
      autorun\xml, autorun\andtools
    - languages other than Simplified/Traditional Chinese
#>
[CmdletBinding()]
param(
    [string]$BinDir     = 'Cheat Engine\bin',
    [string]$PluginDll  = 'build\evodrv.dll',
    [string]$OutRoot    = 'dist',
    [string]$Name       = 'CheatEngine-Evo-win64'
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
Copy-IntoFromBin 'cheatengine-x86_64.exe' -Required
Copy-IntoFromBin 'lua53-64.dll' -Required
foreach ($f in 'main.lua', 'class.lua', 'classwrapper.lua', 'defines.lua',
               'celua.txt', 'commonmodulelist.txt', 'donottrace.txt', 'overlay.fx') {
    Copy-IntoFromBin $f
}

Write-Host '== win64 runtime dlls =='
foreach ($f in 'dbghelp.dll', 'sqlite3.dll', 'symsrv.dll', 'symsrv.yes') {
    Copy-IntoFromBin "win64\$f" -Required:($f -in 'dbghelp.dll', 'sqlite3.dll')
}

Write-Host '== lua c libraries =='
Copy-IntoFromBin 'clibs64\lfs.dll'

Write-Host '== C headers (for {$c} blocks / SpeedhackV3) =='
$incSrc = Join-Path $binFull 'include'
if (Test-Path -LiteralPath $incSrc -PathType Container) {
    Copy-Item -LiteralPath $incSrc -Destination (Join-Path $stage 'include') -Recurse -Force
} else {
    Write-Host '  [skip] missing: include\'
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
    'pseudocode.lua',
    'pseudocodediagram.lua',
    'savesession.lua',
    'SpeedhackV3.lua',
    'threadsafegui.lua',
    'Lua files in this folder get executed automatically.txt',
    'images\export128x128.png',
    'images\import128x128.png',
    'custom\Lua files in this folder get executed automatically as well.txt'
)
foreach ($f in $autorunKeep) {
    Copy-IntoFromBin "autorun\$f" -Required:($f -eq 'evodrv.lua')
}

Write-Host '== languages (language.ini + zh_CN + zh_TW) =='
Copy-IntoFromBin 'languages\language.ini' -Required
$poSkip = @('CeShare.po', 'java.po', 'monoscript.po', 'patchscan.po', 'VersionCheck.po', 'tutorial-x86_64.po', 'tutorial.po')
foreach ($lang in 'zh_CN', 'zh_TW') {
    $langDir = Join-Path $binFull "languages\$lang"
    if (-not (Test-Path -LiteralPath $langDir -PathType Container)) { Write-Host "  [skip] missing language: $lang"; continue }
    Get-ChildItem -LiteralPath $langDir -File | Where-Object { $_.Name -notin $poSkip } | ForEach-Object {
        Copy-Into -Source $_.FullName -DestRel "languages\$lang\$($_.Name)"
    }
}
foreach ($f in 'lclstrconsts.po', 'SaveSessions.po', 'pseudocodediagram.po') {
    Copy-IntoFromBin "languages\$f"
}

Write-Host '== docs =='
Copy-Into -Source (Join-Path $repoRoot 'evodrv\EVODRV_INTERFACE.md') -DestRel 'EVODRV_INTERFACE.md' -Required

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