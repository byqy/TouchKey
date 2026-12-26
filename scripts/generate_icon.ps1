$ErrorActionPreference = 'Stop'

Add-Type -AssemblyName System.Drawing

$Root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$AssetsDir = Join-Path $Root 'assets'
$BuildDir = Join-Path $Root 'build'

foreach ($d in @($AssetsDir, $BuildDir)) {
    if (-not (Test-Path $d)) {
        New-Item -ItemType Directory -Path $d | Out-Null
    }
}

function New-RoundedRectPath([float]$x, [float]$y, [float]$w, [float]$h, [float]$r) {
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = [Math]::Min([Math]::Min($w, $h), $r * 2.0)
    $path.AddArc($x, $y, $d, $d, 180, 90)
    $path.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
    $path.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
    $path.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
    $path.CloseFigure()
    return $path
}

function Render-TouchKeyBitmap([int]$size) {
    $bmp = New-Object System.Drawing.Bitmap($size, $size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.CompositingQuality = [System.Drawing.Drawing2D.CompositingQuality]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    $s = [float]$size
    $pad = $s * 0.04
    $box = $s - $pad * 2.0
    $radius = $box * 0.23

    # Deep slate-navy rounded squircle background
    $bgPath = New-RoundedRectPath $pad $pad $box $box $radius
    $bgBrush = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
        (New-Object System.Drawing.PointF(0, $pad)),
        (New-Object System.Drawing.PointF($s, ($pad + $box))),
        [System.Drawing.Color]::FromArgb(255, 30, 41, 59),
        [System.Drawing.Color]::FromArgb(255, 15, 23, 42)
    )
    $g.FillPath($bgBrush, $bgPath)

    # Subtle ambient top-right glow clipped to squircle
    $g.SetClip($bgPath)
    $glowPath = New-Object System.Drawing.Drawing2D.GraphicsPath
    $glowPath.AddEllipse(($s * 0.28), (-$s * 0.14), ($s * 0.90), ($s * 0.85))
    $glowBrush = New-Object System.Drawing.Drawing2D.PathGradientBrush($glowPath)
    $glowBrush.CenterColor = [System.Drawing.Color]::FromArgb(62, 56, 189, 248)
    $glowBrush.SurroundColors = @([System.Drawing.Color]::FromArgb(0, 56, 189, 248))
    $g.FillPath($glowBrush, $glowPath)
    $glowBrush.Dispose()
    $glowPath.Dispose()
    $g.ResetClip()

    # Subtle rim highlight
    $rimWidth = [Math]::Max(1.0, $s * 0.018)
    $rimPen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(115, 100, 116, 139), $rimWidth)
    $g.DrawPath($rimPen, $bgPath)
    $rimPen.Dispose()
    $bgBrush.Dispose()
    $bgPath.Dispose()

    # Left vertical column: 3 glowing trigger-bar circles (Green, Yellow, Red)
    $dotCx = $s * 0.275
    $dotR = $s * 0.068
    $dotYs = @(($s * 0.275), ($s * 0.50), ($s * 0.725))
    $dotColors = @(
        [System.Drawing.Color]::FromArgb(255, 34, 197, 94),
        [System.Drawing.Color]::FromArgb(255, 245, 158, 11),
        [System.Drawing.Color]::FromArgb(255, 239, 68, 68)
    )
    $pillW = $dotR * 3.10
    $pillX = $dotCx - $pillW * 0.5
    $pillY = $dotYs[0] - $dotR * 1.55
    $pillH = ($dotYs[2] - $dotYs[0]) + $dotR * 3.10
    $barPath = New-RoundedRectPath $pillX $pillY $pillW $pillH ($pillW * 0.5)
    $barBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(110, 15, 23, 42))
    $barPen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(85, 148, 163, 184), ([Math]::Max(0.8, $s * 0.012)))
    if ($size -ge 24) {
        $g.FillPath($barBrush, $barPath)
        $g.DrawPath($barPen, $barPath)
    }
    $barPen.Dispose()
    $barBrush.Dispose()
    $barPath.Dispose()

    for ($i = 0; $i -lt 3; $i++) {
        $c = $dotColors[$i]
        $cy = $dotYs[$i]
        if ($size -ge 32) {
            $hr = $dotR * 1.32
            $hBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(46, $c.R, $c.G, $c.B))
            $g.FillEllipse($hBrush, $dotCx - $hr, $cy - $hr, $hr * 2.0, $hr * 2.0)
            $hBrush.Dispose()
        }
        $dBrush = New-Object System.Drawing.SolidBrush($c)
        $g.FillEllipse($dBrush, $dotCx - $dotR, $cy - $dotR, $dotR * 2.0, $dotR * 2.0)
        $dBrush.Dispose()
        if ($size -ge 32) {
            $hiR = $dotR * 0.30
            $hiBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(95, 255, 255, 255))
            $g.FillEllipse($hiBrush, $dotCx - $dotR * 0.44, $cy - $dotR * 0.48, $hiR * 2.0, $hiR * 1.55)
            $hiBrush.Dispose()
        }
    }

    # Right side: sweeping sky-blue to crisp-white gesture curve rising to touch dot
    $curvePath = New-Object System.Drawing.Drawing2D.GraphicsPath
    $p0 = New-Object System.Drawing.PointF(($s * 0.50), ($s * 0.745))
    $p1 = New-Object System.Drawing.PointF(($s * 0.79), ($s * 0.725))
    $p2 = New-Object System.Drawing.PointF(($s * 0.47), ($s * 0.445))
    $p3 = New-Object System.Drawing.PointF(($s * 0.735), ($s * 0.285))
    $curvePath.AddBezier($p0, $p1, $p2, $p3)

    # Outer soft blue glow along stroke for larger icons
    if ($size -ge 32) {
        $glowPen = New-Object System.Drawing.Pen(
            [System.Drawing.Color]::FromArgb(58, 56, 189, 248),
            ([Math]::Max(2.0, $s * 0.135))
        )
        $glowPen.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
        $glowPen.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
        $glowPen.LineJoin = [System.Drawing.Drawing2D.LineJoin]::Round
        $g.DrawPath($glowPen, $curvePath)
        $glowPen.Dispose()
    }

    $strokeW = [Math]::Max(1.8, $s * 0.080)
    $curveBrush = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
        (New-Object System.Drawing.PointF(($s * 0.40), ($s * 0.86))),
        (New-Object System.Drawing.PointF(($s * 0.84), ($s * 0.16))),
        [System.Drawing.Color]::FromArgb(255, 56, 189, 248),
        [System.Drawing.Color]::FromArgb(255, 248, 250, 252)
    )
    $curveBrush.WrapMode = [System.Drawing.Drawing2D.WrapMode]::TileFlipXY
    $curvePen = New-Object System.Drawing.Pen($curveBrush, $strokeW)
    $curvePen.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
    $curvePen.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
    $curvePen.LineJoin = [System.Drawing.Drawing2D.LineJoin]::Round
    $g.DrawPath($curvePen, $curvePath)
    $curvePen.Dispose()
    $curveBrush.Dispose()
    $curvePath.Dispose()

    # Touch ripple ring + glowing white endpoint dot
    $endX = $s * 0.735
    $endY = $s * 0.285
    if ($size -ge 24) {
        $ringR = $s * 0.118
        $ringPen = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(145, 125, 211, 252), ([Math]::Max(1.0, $s * 0.020)))
        $g.DrawEllipse($ringPen, ($endX - $ringR), ($endY - $ringR), ($ringR * 2.0), ($ringR * 2.0))
        $ringPen.Dispose()
    }
    $tipR = $s * 0.056
    $tipBrush = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 248, 250, 252))
    $g.FillEllipse($tipBrush, ($endX - $tipR), ($endY - $tipR), ($tipR * 2.0), ($tipR * 2.0))
    $tipBrush.Dispose()

    $g.Dispose()
    return $bmp
}

$sizes = @(16, 24, 32, 48, 64, 128, 256)
$pngFrames = New-Object System.Collections.Generic.List[byte[]]

foreach ($sz in $sizes) {
    $bmp = Render-TouchKeyBitmap $sz
    if ($sz -eq 256) {
        $previewPath = Join-Path $BuildDir 'icon_preview.png'
        $bmp.Save($previewPath, [System.Drawing.Imaging.ImageFormat]::Png)
    }
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
    $pngFrames.Add($ms.ToArray())
    $ms.Dispose()
    $bmp.Dispose()
}

# Write multi-size PNG-encoded ICO
$icoPath = Join-Path $AssetsDir 'touchkey.ico'
$fs = [System.IO.File]::Create($icoPath)
$bw = New-Object System.IO.BinaryWriter($fs)

# ICONDIR header
$bw.Write([uint16]0)             # reserved
$bw.Write([uint16]1)             # type: 1 = icon
$bw.Write([uint16]$sizes.Count)  # image count

$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $sz = $sizes[$i]
    $data = $pngFrames[$i]
    $dimByte = if ($sz -ge 256) { [byte]0 } else { [byte]$sz }
    $bw.Write($dimByte)              # width
    $bw.Write($dimByte)              # height
    $bw.Write([byte]0)               # color count
    $bw.Write([byte]0)               # reserved
    $bw.Write([uint16]1)             # color planes
    $bw.Write([uint16]32)            # bits per pixel
    $bw.Write([uint32]$data.Length)  # size of PNG data
    $bw.Write([uint32]$offset)       # offset to PNG data
    $offset += $data.Length
}

for ($i = 0; $i -lt $pngFrames.Count; $i++) {
    $bw.Write($pngFrames[$i])
}

$bw.Flush()
$bw.Dispose()
$fs.Dispose()

Write-Host "Generated $icoPath ($((Get-Item $icoPath).Length) bytes) and preview."
