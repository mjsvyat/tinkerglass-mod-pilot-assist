# Adds the Russian letters to a glyph atlas (.tgf) that has none, from a TrueType font, at the size where both fonts' letters are equally tall.
# powershell -File tools/cyrillic.ps1 -Base body.tgf -Ttf NotoSans-Medium.ttf -Out assets/ui/body.tgf
# SPDX-License-Identifier: AGPL-3.0-or-later
param([string]$Base, [string]$Ttf, [string]$Out)
Add-Type -AssemblyName System.Drawing
$b = [System.IO.File]::ReadAllBytes((Resolve-Path $Base).Path)
$count = [BitConverter]::ToUInt16($b, 10); $ascent = [BitConverter]::ToUInt16($b, 8)
$have = @{}; $tall = @{}
for ($i = 0; $i -lt $count; $i++) { $o = 16 + $i * 20; $cp = [BitConverter]::ToUInt32($b, $o); $have[[int]$cp] = 1; $tall[[int]$cp] = [BitConverter]::ToUInt16($b, $o + 6) }
$pfc = New-Object System.Drawing.Text.PrivateFontCollection
$pfc.AddFontFile((Resolve-Path $Ttf).Path)
$fam = $pfc.Families[0]
$style = [System.Drawing.FontStyle]::Regular
if (-not $fam.IsStyleAvailable($style)) { $style = [System.Drawing.FontStyle]::Bold }
# Noto Sans: capitals 0.714 em, small letters 0.536 em
$size = (($tall[72] / 0.714) + ($tall[120] / 0.536)) / 2
$font = New-Object System.Drawing.Font($fam, [single]$size, $style, [System.Drawing.GraphicsUnit]::Pixel)
$up = $size * $fam.GetCellAscent($style) / $fam.GetEmHeight($style)
$fmt = New-Object System.Drawing.StringFormat([System.Drawing.StringFormat]::GenericTypographic)
$fmt.FormatFlags = $fmt.FormatFlags -bor [System.Drawing.StringFormatFlags]::MeasureTrailingSpaces
$W = [int]($size * 3); $H = [int]($size * 2) + 24; $ox = [int]$size; $line = [int]($size * 1.4) + 8          # the letters stand on this row
$bmp = New-Object System.Drawing.Bitmap($W, $H, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAlias
$table = New-Object System.IO.MemoryStream; $data = New-Object System.IO.MemoryStream
$tw = New-Object System.IO.BinaryWriter($table)
$old = $b.Length - 16 - $count * 20
$n = 0
foreach ($cp in @(0xAB, 0xBB, 0x401) + @(0x410..0x44F) + @(0x451, 0x2014, 0x2116)) {
    if ($have[$cp]) { continue }
    $s = [string][char]$cp
    $adv = [int][math]::Round($g.MeasureString($s, $font, 4000, $fmt).Width)
    $g.Clear([System.Drawing.Color]::Black)
    $g.DrawString($s, $font, [System.Drawing.Brushes]::White, [single]$ox, [single]($line - $up), $fmt)
    $lock = $bmp.LockBits((New-Object System.Drawing.Rectangle(0, 0, $W, $H)), 'ReadOnly', $bmp.PixelFormat)
    $px = New-Object byte[] ($lock.Stride * $H)
    [System.Runtime.InteropServices.Marshal]::Copy($lock.Scan0, $px, 0, $px.Length)
    $bmp.UnlockBits($lock)
    $x0 = $W; $x1 = -1; $y0 = $H; $y1 = -1
    for ($y = 0; $y -lt $H; $y++) { for ($x = 0; $x -lt $W; $x++) { if ($px[$y * $lock.Stride + $x * 4] -gt 3) {
        if ($x -lt $x0) { $x0 = $x }; if ($x -gt $x1) { $x1 = $x }; if ($y -lt $y0) { $y0 = $y }; if ($y -gt $y1) { $y1 = $y } } } }
    $off = [uint32]($old + $data.Length)
    for ($y = $y0; $y -le $y1; $y++) { for ($x = $x0; $x -le $x1; $x++) { $data.WriteByte($px[$y * $lock.Stride + $x * 4]) } }
    $tw.Write([uint32]$cp); $tw.Write([uint16]($x1 - $x0 + 1)); $tw.Write([uint16]($y1 - $y0 + 1)); $tw.Write([int16]($x0 - $ox)); $tw.Write([int16]($y0 - $line + $ascent)); $tw.Write([uint16]$adv); $tw.Write([uint16]0); $tw.Write($off)
    $n++
}
$tw.Flush()
$path = [System.IO.Path]::GetFullPath([System.IO.Path]::Combine((Get-Location).Path, $Out))
$fs = [System.IO.File]::Create($path)
$bw = New-Object System.IO.BinaryWriter($fs)
$bw.Write($b, 0, 10); $bw.Write([uint16]($count + $n)); $bw.Write($b, 12, 4 + $count * 20)
$bw.Write($table.ToArray()); $bw.Write($b, 16 + $count * 20, $old); $bw.Write($data.ToArray()); $bw.Close()
"$Out`: $n letters of $([math]::Round($size, 1)) px added, $([math]::Round((Get-Item $path).Length / 1024)) KB"
