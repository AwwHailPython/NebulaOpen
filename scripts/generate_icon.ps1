# Generates assets/nebula.ico (256x256 PNG-compressed icon).
param([string]$OutDir = (Join-Path $PSScriptRoot '..\assets'))
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$size = 256
$bmp = New-Object System.Drawing.Bitmap $size, $size
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
$g.Clear([System.Drawing.Color]::Transparent)
$path = New-Object System.Drawing.Drawing2D.GraphicsPath
$r = 48; $w = $size - 1; $h = $size - 1
$path.AddArc(0, 0, $r * 2, $r * 2, 180, 90)
$path.AddArc($w - $r * 2, 0, $r * 2, $r * 2, 270, 90)
$path.AddArc($w - $r * 2, $h - $r * 2, $r * 2, $r * 2, 0, 90)
$path.AddArc(0, $h - $r * 2, $r * 2, $r * 2, 90, 90)
$path.CloseFigure()
$bg = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 10, 17, 29))
$g.FillPath($bg, $path)
$border = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(255, 43, 66, 99)), 5
$g.DrawPath($border, $path)
$cx = 128; $cy = 128; $rad = 74
$accent = [System.Drawing.Color]::FromArgb(255, 74, 214, 230)
$ring = New-Object System.Drawing.Pen $accent, 14
$g.DrawEllipse($ring, ($cx - $rad), ($cy - $rad), ($rad * 2), ($rad * 2))
$white = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 233, 241, 252))
$g.FillEllipse($white, ($cx - 22), ($cy - 26), 44, 44)
$line = New-Object System.Drawing.Pen $accent, 11
$g.DrawLine($line, ($cx - 52), ($cy + 34), ($cx + 55), ($cy - 39))
$accentBrush = New-Object System.Drawing.SolidBrush $accent
$g.FillEllipse($accentBrush, ($cx + 55 - 10), ($cy - 44), 22, 22)
$bmp.Save((Join-Path $OutDir 'nebula.png'), [System.Drawing.Imaging.ImageFormat]::Png)
$ms = New-Object System.IO.MemoryStream
$bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
$png = $ms.ToArray()
$icoPath = Join-Path $OutDir 'nebula.ico'
$fs = [System.IO.File]::Create($icoPath)
$bw = New-Object System.IO.BinaryWriter($fs)
$bw.Write([UInt16]0); $bw.Write([UInt16]1); $bw.Write([UInt16]1)
$bw.Write([Byte]0); $bw.Write([Byte]0); $bw.Write([Byte]0); $bw.Write([Byte]0)
$bw.Write([UInt16]1); $bw.Write([UInt16]32)
$bw.Write([UInt32]$png.Length); $bw.Write([UInt32]22)
$bw.Write($png)
$bw.Flush(); $bw.Close(); $fs.Close()
$g.Dispose(); $bmp.Dispose()
Write-Host "Wrote $icoPath ($($png.Length) bytes)"
