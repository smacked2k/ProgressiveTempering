Add-Type -AssemblyName System.Drawing

$W = 1920; $H = 1080
$out = "C:\Modding\Dev\ProgressiveTempering\ProgressiveTempering_1920x1080.png"

$bmp = New-Object System.Drawing.Bitmap($W, $H)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
$g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAlias
$g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality

$bg    = New-Object System.Drawing.SolidBrush ([System.Drawing.ColorTranslator]::FromHtml("#2A2A2A"))
$white = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::White)
$steel = New-Object System.Drawing.SolidBrush ([System.Drawing.ColorTranslator]::FromHtml("#4682B4"))
$g.FillRectangle($bg, 0, 0, $W, $H)

$t1 = "Progressive"; $t2 = "Tempering"
$fmt = New-Object System.Drawing.StringFormat ([System.Drawing.StringFormat]::GenericTypographic)
$fmt.FormatFlags = $fmt.FormatFlags -bor [System.Drawing.StringFormatFlags]::NoWrap
$fmt.Alignment = [System.Drawing.StringAlignment]::Near
$fmt.LineAlignment = [System.Drawing.StringAlignment]::Near

# fit to 70% of the canvas width
$size = 200.0
while ($size -gt 60) {
  $f = New-Object System.Drawing.Font("Magic Cards", $size, [System.Drawing.FontStyle]::Regular, [System.Drawing.GraphicsUnit]::Pixel)
  $w1 = $g.MeasureString($t1, $f, [int]$W, $fmt).Width
  $w2 = $g.MeasureString($t2, $f, [int]$W, $fmt).Width
  if ([Math]::Max($w1, $w2) -le ($W * 0.70)) { $font = $f; break }
  $f.Dispose(); $size -= 4
}

# GenericTypographic measures TIGHT; GDI+ lays out on the font's real line
# height, so a rect shorter than GetHeight() silently clips the whole line.
$tightH = $g.MeasureString($t1, $font, [int]$W, $fmt).Height
$drawH  = $font.GetHeight($g) * 1.25
$lineGap = $tightH * 0.90

# whole composition (two text lines + gap + logo) centred vertically
$logoW   = 470.0
$logoH   = $logoW * 0.95      # local design space is 1000 x 950
$gapToLogo = 52.0
$blockH  = $tightH + $lineGap + $gapToLogo + $logoH
$blockTop = ($H - $blockH) / 2.0

# Centre each line on its MEASURED width. StringAlignment::Center centres the
# tight glyph box inside the rect, which lands the line off-centre whenever the
# glyphs' side bearings are asymmetric (they are, in this face).
$mw1 = $g.MeasureString($t1, $font, [int]$W, $fmt).Width
$mw2 = $g.MeasureString($t2, $font, [int]$W, $fmt).Width
$rect1 = New-Object System.Drawing.RectangleF((($W - $mw1) / 2.0), $blockTop, $mw1, $drawH)
$rect2 = New-Object System.Drawing.RectangleF((($W - $mw2) / 2.0), ($blockTop + $lineGap), $mw2, $drawH)
$g.DrawString($t1, $font, $white, $rect1, $fmt)
$g.DrawString($t2, $font, $steel, $rect2, $fmt)

# ---------------- logo: hammer + anvil ----------------
# Reproduced as vector paths from the supplied silhouette; local design space
# is 1000 wide x 950 tall, scaled and centred beneath the text.
$scale = $logoW / 1000.0
$logoX = ($W - $logoW) / 2.0
$logoY = $blockTop + $tightH + $lineGap + $gapToLogo

$state = $g.Save()
$g.TranslateTransform($logoX, $logoY)
$g.ScaleTransform($scale, $scale)

# hammer (white): head upper-left with its peen notch, handle sweeping down-right
$ham = New-Object System.Drawing.Drawing2D.GraphicsPath
$hamPts = @(
  (New-Object System.Drawing.PointF(268,   0)),
  (New-Object System.Drawing.PointF(330,  96)),
  (New-Object System.Drawing.PointF(905, 300)),
  (New-Object System.Drawing.PointF(880, 388)),
  (New-Object System.Drawing.PointF(300, 214)),
  (New-Object System.Drawing.PointF(243, 300)),
  (New-Object System.Drawing.PointF(108, 252)),
  (New-Object System.Drawing.PointF(140, 168)),
  (New-Object System.Drawing.PointF(112, 158)),
  (New-Object System.Drawing.PointF(150,  92)),
  (New-Object System.Drawing.PointF(178, 102))
)
$ham.AddPolygon([System.Drawing.PointF[]]$hamPts)
$g.FillPath($white, $ham)

# anvil (steel blue): horn, stepped top face, waisted body, arched base
$anv = New-Object System.Drawing.Drawing2D.GraphicsPath
$aTop = 430.0
$anv.AddLine(0.0, ($aTop+108), 300.0, ($aTop+58))
$anv.AddLine(300.0, ($aTop+58), 300.0, ($aTop+0))
$anv.AddLine(300.0, ($aTop+0), 995.0, ($aTop+0))
$anv.AddLine(995.0, ($aTop+0), 995.0, ($aTop+150))
$anv.AddLine(995.0, ($aTop+150), 840.0, ($aTop+150))
$anv.AddBezier(840.0, ($aTop+150), 762.0, ($aTop+205), 742.0, ($aTop+300), 748.0, ($aTop+392))
$anv.AddLine(748.0, ($aTop+392), 792.0, ($aTop+520))
$anv.AddLine(792.0, ($aTop+520), 648.0, ($aTop+520))
$anv.AddBezier(648.0, ($aTop+520), 624.0, ($aTop+436), 430.0, ($aTop+436), 406.0, ($aTop+520))
$anv.AddLine(406.0, ($aTop+520), 262.0, ($aTop+520))
$anv.AddLine(262.0, ($aTop+520), 306.0, ($aTop+392))
$anv.AddBezier(306.0, ($aTop+392), 312.0, ($aTop+300), 292.0, ($aTop+205), 214.0, ($aTop+150))
$anv.AddLine(214.0, ($aTop+150), 62.0, ($aTop+150))
$anv.CloseFigure()
$g.FillPath($steel, $anv)

$g.Restore($state)

$bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose(); $font.Dispose()
"font px  : $size"
"tightH   : {0:N1}   drawH: {1:N1}" -f $tightH, $drawH
"blockTop : {0:N0}   logoY: {1:N0}" -f $blockTop, $logoY
"saved    : {0:N0} B" -f (Get-Item $out).Length
