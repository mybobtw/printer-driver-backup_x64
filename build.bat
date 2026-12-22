@echo off
setlocal
chcp 65001 >nul
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :err_vswhere

set "VSPATH="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH goto :err_vs
if not exist "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" goto :err_vs

call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 goto :err_vcvars

if not exist "%~dp0powerpoint.svg" goto :err_png

echo [1/3] Render SVG logo to PNG and ICO...
set "ICO_PNG=%~dp0app-logo.png"
set "ICO_OUT=%~dp0app-logo.ico"
powershell -NoProfile -ExecutionPolicy Bypass -Command "$t=[IO.File]::ReadAllText('%~f0'); $i=$t.IndexOf('#'+'PS_BEGIN'); Invoke-Expression $t.Substring($i)"
if errorlevel 1 goto :err_ico
if not exist "%~dp0app-logo.ico" goto :err_ico

echo Generate version.h...
powershell -NoProfile -ExecutionPolicy Bypass -Command "$d=Get-Date; $s=$d.ToString('yyyy.MM.dd.HHmmss'); $n='{0},{1},{2},{3}' -f $d.Year,($d.Month*100+$d.Day),($d.Hour*100+$d.Minute),$d.Second; Set-Content -Encoding ASCII -Path '%~dp0version.h' -Value ('#define APP_VER_NUM '+$n),('#define APP_VER_STR \"'+$s+'\"')"
if errorlevel 1 goto :err_rc
if not exist "%~dp0version.h" goto :err_rc

echo [2/3] Compile resources...
rc.exe /nologo app.rc
if errorlevel 1 goto :err_rc

echo [3/3] Compile and link...
cl.exe /nologo /std:c++17 /EHsc /MT /DUNICODE /D_UNICODE /utf-8 /W3 main.cpp app.res /Fe:PrinterDriverBackup.exe /link /SUBSYSTEM:WINDOWS /MANIFESTUAC:"level='requireAdministrator' uiAccess='false'"
if errorlevel 1 goto :err_cl

echo [4/4] Sign exe...
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0sign.ps1" -Path "%~dp0PrinterDriverBackup.exe"
if errorlevel 1 echo WARNING: signing failed, exe is unsigned.

echo.
echo Build OK: %~dp0PrinterDriverBackup.exe
pause
exit /b 0

:err_vswhere
echo ERROR: vswhere.exe not found.
pause
exit /b 1
:err_vs
echo ERROR: Visual Studio C++ tools not found.
pause
exit /b 1
:err_vcvars
echo ERROR: vcvars64.bat failed.
pause
exit /b 1
:err_png
echo ERROR: powerpoint.svg not found.
pause
exit /b 1
:err_ico
echo ERROR: PNG to ICO conversion failed.
pause
exit /b 1
:err_rc
echo ERROR: rc.exe failed.
pause
exit /b 1
:err_cl
echo ERROR: compile or link failed.
pause
exit /b 1

#PS_BEGIN
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
# Render powerpoint.svg geometry (48x48 viewBox) to 256px PNG
$sc = 256 / 48.0
$logo = New-Object System.Drawing.Bitmap(256, 256, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
$lg = [System.Drawing.Graphics]::FromImage($logo)
$lg.SmoothingMode = 'HighQuality'; $lg.Clear([System.Drawing.Color]::Transparent)
$rad = 3 * $sc * 2
$gp = New-Object System.Drawing.Drawing2D.GraphicsPath
$x = 6 * $sc; $y = 6 * $sc; $w = 36 * $sc
$gp.AddArc($x, $y, $rad, $rad, 180, 90); $gp.AddArc($x + $w - $rad, $y, $rad, $rad, 270, 90)
$gp.AddArc($x + $w - $rad, $y + $w - $rad, $rad, $rad, 0, 90); $gp.AddArc($x, $y + $w - $rad, $rad, $rad, 90, 90); $gp.CloseFigure()
$lg.FillPath((New-Object System.Drawing.SolidBrush([System.Drawing.ColorTranslator]::FromHtml('#2F88FF'))), $gp)
$pen = New-Object System.Drawing.Pen([System.Drawing.ColorTranslator]::FromHtml('#333333'), [single](4 * $sc))
$pen.LineJoin = 'Round'; $lg.DrawPath($pen, $gp)
$wp = New-Object System.Drawing.Pen([System.Drawing.Color]::White, [single](4 * $sc))
$wp.LineJoin = 'Round'; $wp.StartCap = 'Round'; $wp.EndCap = 'Round'
$lg.DrawRectangle($wp, 19 * $sc, 15 * $sc, 10 * $sc, 10 * $sc)
$lg.DrawLine($wp, 19 * $sc, 33 * $sc, 19 * $sc, 15 * $sc)
$lg.Dispose()
$logo.Save($env:ICO_PNG, [System.Drawing.Imaging.ImageFormat]::Png); $logo.Dispose()
$src = [System.Drawing.Image]::FromFile($env:ICO_PNG)
$sizes = 16,32,48,256
$imgs = @()
foreach ($s in $sizes) {
  $bmp = New-Object System.Drawing.Bitmap($s, $s, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.InterpolationMode = 'HighQualityBicubic'
  $g.SmoothingMode = 'HighQuality'
  $g.PixelOffsetMode = 'HighQuality'
  $g.Clear([System.Drawing.Color]::Transparent)
  $r = [Math]::Min($s / $src.Width, $s / $src.Height)
  $w = $src.Width * $r
  $h = $src.Height * $r
  $g.DrawImage($src, ($s - $w) / 2, ($s - $h) / 2, $w, $h)
  $g.Dispose()
  $p = New-Object System.IO.MemoryStream
  $bmp.Save($p, [System.Drawing.Imaging.ImageFormat]::Png)
  $imgs += ,($p.ToArray())
  $bmp.Dispose()
}
$src.Dispose()
$ms = New-Object System.IO.MemoryStream
$bw = New-Object System.IO.BinaryWriter($ms)
$bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]$sizes.Count)
$off = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
  $s = $sizes[$i]
  if ($s -ge 256) { $d = 0 } else { $d = $s }
  $bw.Write([byte]$d); $bw.Write([byte]$d); $bw.Write([byte]0); $bw.Write([byte]0)
  $bw.Write([uint16]1); $bw.Write([uint16]32)
  $bw.Write([uint32]$imgs[$i].Length); $bw.Write([uint32]$off)
  $off += $imgs[$i].Length
}
foreach ($b in $imgs) { $bw.Write([byte[]]$b) }
$bw.Flush()
[System.IO.File]::WriteAllBytes($env:ICO_OUT, $ms.ToArray())
