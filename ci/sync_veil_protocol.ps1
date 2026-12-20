# Syncs the shared Veil protocol headers from the kernel driver repository
# (D:\project\driver_base\protocol) into evodrv\veil_protocol so the CE plugin
# compiles against the exact same IOCTL numbers / structs the driver ships.
#
# Usage:  pwsh -File ci\sync_veil_protocol.ps1 [-DriverRepo D:\project\driver_base]

[CmdletBinding()]
param(
    [string]$DriverRepo = 'D:\project\driver_base'
)

$ErrorActionPreference = 'Stop'

$src = Join-Path $DriverRepo 'protocol'
$dst = Join-Path (Split-Path -Parent $PSScriptRoot) 'evodrv\veil_protocol'

if (-not (Test-Path -LiteralPath $src -PathType Container)) {
    throw "Driver protocol directory not found: $src"
}
if (-not (Test-Path -LiteralPath $dst -PathType Container)) {
    New-Item -ItemType Directory -Force -Path $dst | Out-Null
}

foreach ($name in 'types.h', 'shm.h', 'protocol.h') {
    $from = Join-Path $src $name
    if (-not (Test-Path -LiteralPath $from -PathType Leaf)) {
        throw "Missing protocol header: $from"
    }
    $to = Join-Path $dst $name
    Copy-Item -LiteralPath $from -Destination $to -Force
    $h = (Get-FileHash -LiteralPath $to -Algorithm SHA256).Hash.ToLowerInvariant()
    $len = (Get-Item -LiteralPath $to).Length
    Write-Host ("[sync] {0} -> {1} ({2} bytes, sha256 {3})" -f $name, $to, $len, $h)
}