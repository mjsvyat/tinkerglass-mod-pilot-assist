# Makes assets/map.tgf (tinkerglass's glyph atlas) from a TrueType font, with the letters of the map's names: Latin, Cyrillic, Kazakh.
# powershell -File tools/font.ps1 -Ttf NotoSans-Medium.ttf -Size 24 -Out assets/map.tgf
# SPDX-License-Identifier: AGPL-3.0-or-later
param([string]$Ttf, [int]$Size = 24, [string]$Out)
Add-Type -AssemblyName System.Drawing
$pfc = New-Object System.Drawing.Text.PrivateFontCollection
$pfc.AddFontFile((Resolve-Path $Ttf).Path)
$fam = $pfc.Families[0]
$style = [System.Drawing.FontStyle]::Regular
if (-not $fam.IsStyleAvailable($style)) { $style = [System.Drawing.FontStyle]::Bold }
$font = New-Object System.Drawing.Font($fam, $Size, $style, [System.Drawing.GraphicsUnit]::Pixel)
$em = $fam.GetEmHeight($style)
$ascent = [int][math]::Ceiling($Size * $fam.GetCellAscent($style) / $em)
$lineh = $ascent + [int][math]::Ceiling($Size * $fam.GetCellDescent($style) / $em)
$cps = @(32..126) + @(0xA9, 0xB0, 0xB7, 0x2013, 0x2019, 0x2116) + @(0xC0..0x17F) + @(0x400..0x45F) + @(0x490, 0x491, 0x492, 0x493, 0x49A, 0x49B, 0x4A2, 0x4A3, 0x4AE, 0x4AF, 0x4B0, 0x4B1, 0x4BA, 0x4BB, 0x4D8, 0x4D9, 0x4E8, 0x4E9)
$fmt = New-Object System.Drawing.StringFormat([System.Drawing.StringFormat]::GenericTypographic)
$fmt.FormatFlags = $fmt.FormatFlags -bor [System.Drawing.StringFormatFlags]::MeasureTrailingSpaces
$W = $Size * 3; $H = $lineh + 16; $ox = $Size
$bmp = New-Object System.Drawing.Bitmap($W, $H, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAlias
$table = New-Object System.IO.MemoryStream; $data = New-Object System.IO.MemoryStream
$tw = New-Object System.IO.BinaryWriter($table)
foreach ($cp in $cps) {
    $s = [char]::ConvertFromUtf32($cp)
    $adv = [int][math]::Round($g.MeasureString($s, $font, 1000, $fmt).Width)
    $g.Clear([System.Drawing.Color]::Black)
    $g.DrawString($s, $font, [System.Drawing.Brushes]::White, [single]$ox, [single]8, $fmt)
    $lock = $bmp.LockBits((New-Object System.Drawing.Rectangle(0, 0, $W, $H)), 'ReadOnly', $bmp.PixelFormat)
    $px = New-Object byte[] ($lock.Stride * $H)
    [System.Runtime.InteropServices.Marshal]::Copy($lock.Scan0, $px, 0, $px.Length)
    $bmp.UnlockBits($lock)
    $x0 = $W; $x1 = -1; $y0 = $H; $y1 = -1
    for ($y = 0; $y -lt $H; $y++) { for ($x = 0; $x -lt $W; $x++) { if ($px[$y * $lock.Stride + $x * 4] -gt 3) {
        if ($x -lt $x0) { $x0 = $x }; if ($x -gt $x1) { $x1 = $x }; if ($y -lt $y0) { $y0 = $y }; if ($y -gt $y1) { $y1 = $y } } } }
    $gw = 0; $gh = 0; $xo = 0; $yo = 0; $off = [uint32]$data.Length
    if ($x1 -ge 0) {
        $gw = $x1 - $x0 + 1; $gh = $y1 - $y0 + 1; $xo = $x0 - $ox; $yo = $y0 - 8
        for ($y = $y0; $y -le $y1; $y++) { for ($x = $x0; $x -le $x1; $x++) { $data.WriteByte($px[$y * $lock.Stride + $x * 4]) } }
    }
    $tw.Write([uint32]$cp); $tw.Write([uint16]$gw); $tw.Write([uint16]$gh); $tw.Write([int16]$xo); $tw.Write([int16]$yo); $tw.Write([uint16]$adv); $tw.Write([uint16]0); $tw.Write($off)
}
$tw.Flush()
$fs = [System.IO.File]::Create([System.IO.Path]::GetFullPath([System.IO.Path]::Combine((Get-Location).Path, $Out)))
$bw = New-Object System.IO.BinaryWriter($fs)
$bw.Write([System.Text.Encoding]::ASCII.GetBytes('TGF1')); $bw.Write([uint16]$Size); $bw.Write([uint16]$lineh); $bw.Write([uint16]$ascent); $bw.Write([uint16]$cps.Count); $bw.Write([uint32]0)
$bw.Write($table.ToArray()); $bw.Write($data.ToArray()); $bw.Close()
"$($fam.Name) $Size px: $($cps.Count) letters, line $lineh, ascent $ascent"
