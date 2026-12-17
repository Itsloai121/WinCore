# Draws the program icons in assets\. Only needed when the icon design changes; the results are kept in the repository.
Add-Type -AssemblyName System.Drawing
$out = Join-Path (Split-Path $PSScriptRoot) 'assets'
New-Item -ItemType Directory -Force $out | Out-Null

function New-Frame([int]$s, [string]$kind, $top, $bottom) {
    $b = New-Object Drawing.Bitmap $s, $s
    $g = [Drawing.Graphics]::FromImage($b); $g.SmoothingMode = 'AntiAlias'; $g.PixelOffsetMode = 'HighQuality'
    $k = $s / 32.0; $r = 7 * $k; $e = $s - 1.0
    $p = New-Object Drawing.Drawing2D.GraphicsPath
    $p.AddArc(0, 0, 2*$r, 2*$r, 180, 90); $p.AddArc($e-2*$r, 0, 2*$r, 2*$r, 270, 90); $p.AddArc($e-2*$r, $e-2*$r, 2*$r, 2*$r, 0, 90); $p.AddArc(0, $e-2*$r, 2*$r, 2*$r, 90, 90); $p.CloseFigure()
    $br = New-Object Drawing.Drawing2D.LinearGradientBrush (New-Object Drawing.PointF 0, 0), (New-Object Drawing.PointF 0, $s), $top, $bottom
    $g.FillPath($br, $p)
    $w = [Drawing.Brushes]::White; $soft = New-Object Drawing.SolidBrush ([Drawing.Color]::FromArgb(150, 255, 255, 255))
    $pen = New-Object Drawing.Pen ([Drawing.Color]::White), (3 * $k); $pen.StartCap = 'Round'; $pen.EndCap = 'Round'; $pen.LineJoin = 'Round'
    $rect = { param($x, $y, $ww, $hh, $c) $g.FillRectangle($c, [single]($x*$k), [single]($y*$k), [single]($ww*$k), [single]($hh*$k)) }
    switch ($kind) {
        'wincore' { & $rect 7 7 8 8 $w; & $rect 17 7 8 8 $soft; & $rect 7 17 8 8 $soft; & $rect 17 17 8 8 $w }
        'search'  { $g.DrawEllipse($pen, [single](7*$k), [single](7*$k), [single](12*$k), [single](12*$k)); $g.DrawLine($pen, [single](18*$k), [single](18*$k), [single](25*$k), [single](25*$k)) }
        'files'   { & $rect 6 8 9 4 $w; & $rect 6 11 20 13 $w; & $rect 6 15 20 1.2 $br }
        'monitor' { $pts = @((5,18),(10,18),(13,9),(18,24),(21,15),(27,15)) | ForEach-Object { New-Object Drawing.PointF ([single]($_[0]*$k)), ([single]($_[1]*$k)) }; $g.DrawLines($pen, [Drawing.PointF[]]$pts) }
        'disk'    { & $rect 6 6 11 20 $w; & $rect 19 6 7 9 $soft; & $rect 19 17 7 9 $w }
        'bar'     { & $rect 5 20 22 6 $w; & $rect 8 8 5 8 $soft; & $rect 15 8 9 8 $soft }
    }
    $g.Dispose(); $b
}
function Save-Icon([string]$kind, [string]$top, [string]$bottom) {
    $frames = foreach ($s in 16, 20, 24, 32, 48, 64, 256) {
        $bmp = New-Frame $s $kind ([Drawing.ColorTranslator]::FromHtml($top)) ([Drawing.ColorTranslator]::FromHtml($bottom))
        $m = New-Object IO.MemoryStream; $bmp.Save($m, [Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose(); , @($s, $m.ToArray())
    }
    $f = New-Object IO.BinaryWriter ([IO.File]::Create((Join-Path $out "$kind.ico")))
    $f.Write([uint16]0); $f.Write([uint16]1); $f.Write([uint16]$frames.Count); $at = 6 + 16 * $frames.Count
    foreach ($x in $frames) { $d = [byte]($x[0] % 256); $f.Write($d); $f.Write($d); $f.Write([uint16]0); $f.Write([uint16]1); $f.Write([uint16]32); $f.Write([uint32]$x[1].Length); $f.Write([uint32]$at); $at += $x[1].Length }
    foreach ($x in $frames) { $f.Write([byte[]]$x[1]) }
    $f.Close()
}
Save-Icon 'wincore' '#3B82F6' '#1D4ED8'
Save-Icon 'search'  '#8B5CF6' '#6D28D9'
Save-Icon 'files'   '#F59E0B' '#D97706'
Save-Icon 'monitor' '#10B981' '#047857'
Save-Icon 'disk'    '#EC4899' '#BE185D'
Save-Icon 'bar'     '#64748B' '#334155'
