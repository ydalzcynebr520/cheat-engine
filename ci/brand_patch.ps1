<#
  brand_patch.ps1 - apply the "BlackCat" rebrand to a fresh checkout before build.

  The upstream Cheat Engine sources stay structurally untouched in git; this script
  patches the CI working tree (and is safe to run repeatedly on a fresh checkout):

    1. Generates the BlackCat multi-size application icon and replaces
       "Cheat Engine\cheatengine.ico" (lazbuild embeds it via cheatengine.lpi).
    2. Patches cheatengine.lpi: project title, XP manifest name/description,
       version-info StringTable and the Release 64-Bit output filename
       (bin\cheatengine-x86_64 -> bin\blackcat).
    3. Replaces user-visible "Cheat Engine" / "Dark Byte" branding, website links,
       executable names, translation (.po/.chm) file names and registry path text
       across Pascal / LFM / LPI / Lua / PO files.
       Internal identifiers (cheatenginedir, cheatenginebla, ...) and internal
       file-format signatures are intentionally left alone so Lua bindings and
       saved scans keep working.
    4. Forces the bundled translation to Simplified Chinese in language.ini.
#>
[CmdletBinding()]
param(
    [string]$RepoRoot = (Split-Path -Parent $PSScriptRoot)
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$root = (Resolve-Path -LiteralPath $RepoRoot).Path
$ce   = Join-Path $root 'Cheat Engine'
if (-not (Test-Path -LiteralPath $ce)) { throw "Cheat Engine source dir not found: $ce" }

# ===========================================================================
# 1) BlackCat icon (drawn procedurally at 512x512, packed into a 7-size .ico)
# ===========================================================================
function New-RoundedRectPath([single]$x, [single]$y, [single]$w, [single]$h, [single]$r) {
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = $r * 2
    $p.AddArc($x, $y, $d, $d, 180, 90)
    $p.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
    $p.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
    $p.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
    $p.CloseFigure()
    return $p
}

function Draw-BlackCatIcon([System.Drawing.Graphics]$g) {
    $g.SmoothingMode      = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode    = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.CompositingQuality = [System.Drawing.Drawing2D.CompositingQuality]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    # dark rounded plate
    $bgPath  = New-RoundedRectPath 16 16 480 480 108
    $bgBrush = New-Object System.Drawing.Drawing2D.LinearGradientBrush (
        [System.Drawing.RectangleF]::new(16, 16, 480, 480)),
        ([System.Drawing.Color]::FromArgb(255, 20, 25, 33)),
        ([System.Drawing.Color]::FromArgb(255, 4, 6, 10)), 90
    $g.FillPath($bgBrush, $bgPath)
    $rimPen = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(70, 70, 210, 255)), 3
    $g.DrawPath($rimPen, $bgPath)

    # cat head silhouette (ears + forehead + cheeks)
    $cat = New-Object System.Drawing.Drawing2D.GraphicsPath
    $cat.StartFigure()
    $cat.AddLine(82, 258, 100, 86)
    $cat.AddLine(100, 86, 190, 160)
    $cat.AddLine(190, 160, 256, 150)
    $cat.AddLine(256, 150, 322, 160)
    $cat.AddLine(322, 160, 412, 86)
    $cat.AddLine(412, 86, 430, 258)
    $cat.AddBezier(430, 258, 478, 366, 400, 456, 256, 458)
    $cat.AddBezier(256, 458, 112, 456, 34, 366, 82, 258)
    $cat.CloseFigure()

    $catBrush = New-Object System.Drawing.Drawing2D.LinearGradientBrush (
        [System.Drawing.RectangleF]::new(50, 80, 412, 380)),
        ([System.Drawing.Color]::FromArgb(255, 15, 19, 26)),
        ([System.Drawing.Color]::FromArgb(255, 2, 3, 6)), 90
    $g.FillPath($catBrush, $cat)

    # neon cyan outline (3 glow passes + crisp stroke)
    foreach ($glow in @(@(34, 18), @(22, 32), @(13, 55))) {
        $pen = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb($glow[1], 90, 225, 255)), ([single]$glow[0])
        $pen.LineJoin = [System.Drawing.Drawing2D.LineJoin]::Round
        $g.DrawPath($pen, $cat)
        $pen.Dispose()
    }
    $outPen = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(235, 130, 235, 255)), 7
    $outPen.LineJoin = [System.Drawing.Drawing2D.LineJoin]::Round
    $g.DrawPath($outPen, $cat)

    # inner ears
    $earL = New-Object System.Drawing.Drawing2D.GraphicsPath
    $earL.AddPolygon([System.Drawing.PointF[]]@(
        [System.Drawing.PointF]::new(112, 118),
        [System.Drawing.PointF]::new(178, 164),
        [System.Drawing.PointF]::new(108, 214)))
    $earR = New-Object System.Drawing.Drawing2D.GraphicsPath
    $earR.AddPolygon([System.Drawing.PointF[]]@(
        [System.Drawing.PointF]::new(400, 118),
        [System.Drawing.PointF]::new(334, 164),
        [System.Drawing.PointF]::new(404, 214)))
    $earBrush = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(90, 60, 190, 230))
    $g.FillPath($earBrush, $earL)
    $g.FillPath($earBrush, $earR)
    $earPen = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(120, 110, 225, 255)), 3
    $g.DrawPath($earPen, $earL)
    $g.DrawPath($earPen, $earR)

    # glowing almond eyes
    $eyeL = New-Object System.Drawing.Drawing2D.GraphicsPath
    $eyeL.StartFigure()
    $eyeL.AddBezier(120, 286, 154, 246, 208, 250, 242, 300)
    $eyeL.AddBezier(242, 300, 204, 326, 152, 322, 120, 286)
    $eyeL.CloseFigure()
    $eyeR = New-Object System.Drawing.Drawing2D.GraphicsPath
    $eyeR.StartFigure()
    $eyeR.AddBezier(392, 286, 358, 246, 304, 250, 270, 300)
    $eyeR.AddBezier(270, 300, 308, 326, 360, 322, 392, 286)
    $eyeR.CloseFigure()

    foreach ($eye in @($eyeL, $eyeR)) {
        foreach ($glow in @(@(24, 22), @(14, 40))) {
            $p = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb($glow[1], 80, 235, 255)), ([single]$glow[0])
            $g.DrawPath($p, $eye)
            $p.Dispose()
        }
        $br = New-Object System.Drawing.Drawing2D.LinearGradientBrush (
            [System.Drawing.RectangleF]::new(110, 240, 280, 90)),
            ([System.Drawing.Color]::FromArgb(255, 245, 255, 255)),
            ([System.Drawing.Color]::FromArgb(255, 75, 225, 255)), 90
        $g.FillPath($br, $eye)
        $br.Dispose()
        $ep = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(255, 150, 240, 255)), 4
        $g.DrawPath($ep, $eye)
        $ep.Dispose()
    }

    # slit pupils
    foreach ($pt in @([System.Drawing.PointF]::new(181, 288), [System.Drawing.PointF]::new(331, 288))) {
        $pb = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 3, 8, 14))
        $g.FillEllipse($pb, $pt.X - 8, $pt.Y - 31, 16, 62)
        $pb.Dispose()
    }

    # nose
    $nose = New-Object System.Drawing.Drawing2D.GraphicsPath
    $nose.AddPolygon([System.Drawing.PointF[]]@(
        [System.Drawing.PointF]::new(240, 346),
        [System.Drawing.PointF]::new(272, 346),
        [System.Drawing.PointF]::new(256, 366)))
    $nb = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(220, 90, 220, 245))
    $g.FillPath($nb, $nose)

    # mouth
    $mp = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(190, 110, 225, 250)), 4
    $mp.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
    $mp.EndCap   = [System.Drawing.Drawing2D.LineCap]::Round
    $g.DrawLine($mp, 256, 366, 256, 380)
    $g.DrawBezier($mp, 256, 380, 248, 398, 226, 398, 214, 386)
    $g.DrawBezier($mp, 256, 380, 264, 398, 286, 398, 298, 386)

    # whiskers
    $wp = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(120, 120, 215, 240)), 3
    $g.DrawBezier($wp, 150, 368, 104, 356, 78, 358, 52, 368)
    $g.DrawBezier($wp, 154, 390, 108, 390, 82, 402, 58, 418)
    $g.DrawBezier($wp, 362, 368, 408, 356, 434, 358, 460, 368)
    $g.DrawBezier($wp, 358, 390, 404, 390, 430, 402, 454, 418)

    foreach ($o in @($wp, $mp, $nb, $earBrush, $earPen, $outPen, $catBrush, $cat,
                     $bgBrush, $rimPen, $bgPath, $earL, $earR, $eyeL, $eyeR, $nose)) {
        $o.Dispose()
    }
}

function New-BlackCatIco([string]$IcoPath) {
    # render master bitmap
    $master = New-Object System.Drawing.Bitmap 512, 512, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $mg = [System.Drawing.Graphics]::FromImage($master)
    Draw-BlackCatIcon $mg
    $mg.Dispose()

    $sizes = 16, 24, 32, 48, 64, 128, 256
    $frames = @()
    foreach ($s in $sizes) {
        $bmp = New-Object System.Drawing.Bitmap $s, $s, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $g.Clear([System.Drawing.Color]::Transparent)
        $g.InterpolationMode     = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
        $g.SmoothingMode         = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
        $g.PixelOffsetMode       = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
        $g.CompositingQuality    = [System.Drawing.Drawing2D.CompositingQuality]::HighQuality
        $g.DrawImage($master, 0, 0, $s, $s)
        $g.Dispose()

        if ($s -eq 256) {
            $ms = New-Object System.IO.MemoryStream
            $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
            $data = $ms.ToArray()
            $ms.Dispose()
        } else {
            $rect = New-Object System.Drawing.Rectangle 0, 0, $s, $s
            $bd = $bmp.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly,
                                [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
            $stride = $bd.Stride
            $raw = New-Object byte[] ($stride * $s)
            [System.Runtime.InteropServices.Marshal]::Copy($bd.Scan0, $raw, 0, $raw.Length)
            $bmp.UnlockBits($bd)

            $maskRow = [int][math]::Floor(($s + 31) / 32) * 4
            $xorSize = $s * $s * 4
            $andSize = $maskRow * $s
            $ms = New-Object System.IO.MemoryStream
            $bw = New-Object System.IO.BinaryWriter $ms
            $bw.Write([int32]40); $bw.Write([int32]$s); $bw.Write([int32]($s * 2))
            $bw.Write([int16]1); $bw.Write([int16]32); $bw.Write([int32]0)
            $bw.Write([int32]($xorSize + $andSize)); $bw.Write([int32]0); $bw.Write([int32]0)
            $bw.Write([int32]0); $bw.Write([int32]0)
            for ($y = $s - 1; $y -ge 0; $y--) { $bw.Write($raw, $y * $stride, $s * 4) }
            for ($y = $s - 1; $y -ge 0; $y--) {
                $row = New-Object byte[] $maskRow
                for ($x = 0; $x -lt $s; $x++) {
                    if ($raw[$y * $stride + $x * 4 + 3] -lt 128) {
                        $idx = [int][math]::Floor($x / 8)
                        $row[$idx] = $row[$idx] -bor (0x80 -shr ($x % 8))
                    }
                }
                $bw.Write($row)
            }
            $bw.Flush()
            $data = $ms.ToArray()
            $bw.Dispose(); $ms.Dispose()
        }
        $bmp.Dispose()
        $frames += [pscustomobject]@{ Size = $s; Data = $data }
    }
    $master.Dispose()

    $out = New-Object System.IO.MemoryStream
    $bw = New-Object System.IO.BinaryWriter $out
    $bw.Write([int16]0); $bw.Write([int16]1); $bw.Write([int16]$frames.Count)
    $offset = 6 + 16 * $frames.Count
    foreach ($f in $frames) {
        $b = if ($f.Size -eq 256) { 0 } else { $f.Size }
        $bw.Write([byte]$b); $bw.Write([byte]$b); $bw.Write([byte]0); $bw.Write([byte]0)
        $bw.Write([int16]1); $bw.Write([int16]32)
        $bw.Write([int32]$f.Data.Length); $bw.Write([int32]$offset)
        $offset += $f.Data.Length
    }
    foreach ($f in $frames) { $bw.Write($f.Data) }
    $bw.Flush()
    [System.IO.File]::WriteAllBytes($IcoPath, $out.ToArray())
    $bw.Dispose(); $out.Dispose()
}

$iconPath = Join-Path $ce 'cheatengine.ico'
New-BlackCatIco -IcoPath $iconPath
Write-Host ("[brand] icon generated -> {0} ({1} bytes)" -f $iconPath, (Get-Item -LiteralPath $iconPath).Length)

# ===========================================================================
# 2) byte-preserving text replacement helpers (ASCII search strings only)
# ===========================================================================
$latin1 = [System.Text.Encoding]::Latin1
$script:replaceCount = 0
$script:fileCount = 0

function Replace-LiteralInFile {
    param(
        [Parameter(Mandatory)][string]$Path,
        [Parameter(Mandatory)][string]$Old,
        [Parameter(Mandatory)][string]$New,
        [switch]$Silent
    )
    $bytes = [System.IO.File]::ReadAllBytes($Path)
    $text  = $latin1.GetString($bytes)
    if (-not $text.Contains($Old)) { return 0 }
    $count = 0
    $idx = 0
    while (($idx = $text.IndexOf($Old, $idx, [System.StringComparison]::Ordinal)) -ge 0) {
        $count++; $idx += $Old.Length
        if ($count -gt 50000) { break }
    }
    $newText = $text.Replace($Old, $New)
    [System.IO.File]::WriteAllBytes($Path, $latin1.GetBytes($newText))
    $script:replaceCount += $count
    $script:fileCount++
    if (-not $Silent) { Write-Host ("[brand]   {0}: '{1}' x{2}" -f (Split-Path -Leaf $Path), $Old, $count) }
    return $count
}

# ===========================================================================
# 3) cheatengine.lpi: title, manifest, version info, output exe name
# ===========================================================================
$lpi = Join-Path $ce 'cheatengine.lpi'
if (-not (Test-Path -LiteralPath $lpi)) { throw "lpi not found: $lpi" }
Replace-LiteralInFile $lpi '<Title Value="Cheat Engine 7.5"/>' '<Title Value="BlackCat 7.5"/>' | Out-Null
Replace-LiteralInFile $lpi '<TextName Value="Cheat Engine"/>' '<TextName Value="BlackCat"/>' | Out-Null
Replace-LiteralInFile $lpi '<TextDesc Value="Scripting language and tools"/>' '<TextDesc Value="BlackCat memory tool"/>' | Out-Null
Replace-LiteralInFile $lpi '<StringTable CompanyName="Cheat Engine" FileDescription="Cheat Engine" ProductVersion="7.5"/>' `
    '<StringTable CompanyName="BlackCat" FileDescription="BlackCat" InternalName="blackcat" OriginalFilename="blackcat.exe" ProductName="BlackCat" ProductVersion="7.5"/>' | Out-Null
Replace-LiteralInFile $lpi '<Filename Value="bin\cheatengine-$(TargetCPU)"/>' '<Filename Value="bin\blackcat"/>' | Out-Null
Replace-LiteralInFile $lpi '<Filename Value="bin\cheatengine-$(TargetCPU)-SSE4-AVX2"/>' '<Filename Value="bin\blackcat-SSE4-AVX2"/>' | Out-Null
Write-Host '[brand] patched cheatengine.lpi'

# ===========================================================================
# 4) force Simplified Chinese in language.ini
# ===========================================================================
$langIni = Join-Path $ce 'bin\languages\language.ini'
if (Test-Path -LiteralPath $langIni) {
    Replace-LiteralInFile $langIni 'PreferedLanguage=*' 'PreferedLanguage=zh_CN' | Out-Null
    Write-Host '[brand] language.ini -> PreferedLanguage=zh_CN'
}

# ===========================================================================
# 5) rebrand source / lua / translations
# ===========================================================================
# Ordered: longest / most specific first. All patterns are ASCII.
$rules = @(
    @('cheatengine-x86_64.exe.sig',  'blackcat.exe.sig'),
    @('cheatengine-x86_64.exe',      'blackcat.exe'),
    @('cheatengine-i386.exe.sig',    'blackcat.exe.sig'),
    @('cheatengine-i386.exe',        'blackcat.exe'),
    @('cheatengine-x86_64.po',       'blackcat-x86_64.po'),
    @('cheatengine-i386.po',         'blackcat-i386.po'),
    @('cheatengine.po',              'blackcat.po'),
    @("'cheatengine-x86_64'+LCEXT",  "'blackcat-x86_64'+LCEXT"),
    @("'cheatengine-i386'+LCEXT",    "'blackcat-i386'+LCEXT"),
    @("'cheatengine'+LCEXT",         "'blackcat'+LCEXT"),
    @('cheatengine.chm',             'blackcat.chm'),
    @("basename:='cheatengine'",     "basename:='blackcat'"),
    @('cheatenginebla',              'blackcatlua'),
    @('patreon.com/cheatengine',     'blackcat.local'),
    @('cheatengine.org',             'blackcat.local'),
    @('CHEATENGINE-X86_64.EXE',      'BLACKCAT.EXE'),
    @('CHEATENGINE.EXE',             'BLACKCAT.EXE'),
    @('cheatengine-x86_64',          'blackcat-x86_64'),
    @('cheatengine-i386',            'blackcat-i386'),
    # strings that upstream splits across adjacent Pascal literals
    @("'Do you want Cheat '",        "'Do you want BlackCat '"),
    @("'Engine to try and fill in the most basic types of the struct using the '",
      "'to try and fill in the most basic types of the struct using the '"),
    @('Cheatengine is being a fag',  'BlackCat Lua internal error')
)
$caseRe = @('cheat engine', 'dark byte')
$icOpt = [System.Text.RegularExpressions.RegexOptions]::IgnoreCase

$extAllow = @('.pas', '.lpr', '.lfm', '.lpi', '.inc', '.lua', '.po', '.txt', '.md', '.rc', '.cfg')
$excludeDirRe = '(?i)\\(bin\\include|bin\\win32|bin\\win64|lib|backup|\.git)(\\|$)'
$sourceFiles = Get-ChildItem -LiteralPath $ce -Recurse -File -ErrorAction SilentlyContinue | Where-Object {
    ($extAllow -contains $_.Extension.ToLowerInvariant()) -and ($_.FullName -notmatch $excludeDirRe)
}
$patched = 0
foreach ($f in $sourceFiles) {
    $bytes = [System.IO.File]::ReadAllBytes($f.FullName)
    $text  = $latin1.GetString($bytes)
    $orig  = $text
    foreach ($r in $rules) { $text = $text.Replace($r[0], $r[1]) }
    foreach ($pat in $caseRe) {
        $text = [regex]::Replace($text, [regex]::Escape($pat), 'BlackCat', $icOpt)
    }
    if (-not [string]::Equals($text, $orig, [System.StringComparison]::Ordinal)) {
        [System.IO.File]::WriteAllBytes($f.FullName, $latin1.GetBytes($text))
        $patched++
    }
}
$script:fileCount += $patched
Write-Host ("[brand] rebranded {0} files under Cheat Engine (brand rules: {1})" -f $patched, $rules.Count)

# ===========================================================================
# 6) also rebrand the EvoDrv plugin strings (compiled right after this script)
# ===========================================================================
$pluginC = Join-Path $root 'evodrv\evodrv_plugin.c'
if (Test-Path -LiteralPath $pluginC) {
    Replace-LiteralInFile $pluginC 'Cheat Engine plugin bridging Lua' 'BlackCat plugin bridging Lua' | Out-Null
    Replace-LiteralInFile $pluginC 'run Cheat Engine as Administrator' 'run BlackCat as Administrator' | Out-Null
    Write-Host '[brand] patched evodrv_plugin.c brand strings'
}

# quick sanity summary in CI log
$leftTitle = Select-String -LiteralPath $lpi -Pattern 'BlackCat' -SimpleMatch | Select-Object -First 1
if (-not $leftTitle) { throw '[brand] lpi patch verification failed' }
Write-Host '[brand] done.'