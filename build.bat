@echo off
setlocal
chcp 65001 >nul
if not exist "%~dp0build" mkdir "%~dp0build"
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :err_vswhere

set "VSPATH="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH goto :err_vs
if not exist "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" goto :err_vs

call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 goto :err_vcvars

call :clean
echo [1/4] Generate version.h...
cl.exe /nologo /EHsc /MT /utf-8 /W3 "%~dp0src\genver.cpp" /Fe:genver.exe >nul
if errorlevel 1 goto :err_ver
.\genver.exe
if errorlevel 1 goto :err_ver

echo [2/4] Compile resources...
rc.exe /nologo /i "%~dp0." /i "%~dp0src" /fo app.res "%~dp0src\app.rc"
if errorlevel 1 goto :err_rc

echo [3/4] Compile and link...
cl.exe /nologo /std:c++17 /EHsc /MT /DUNICODE /D_UNICODE /utf-8 /W3 "%~dp0src\main.cpp" app.res /Fe:build\PrinterDriverBackup.exe /link /MANIFEST:EMBED /SUBSYSTEM:WINDOWS /MANIFESTUAC:"level='requireAdministrator' uiAccess='false'"
if errorlevel 1 goto :err_cl

echo [4/4] Sign exe...
call :sign
if errorlevel 1 echo WARNING: signing failed, exe is unsigned.

call :clean
echo.
echo Build OK: %~dp0build\PrinterDriverBackup.exe
pause
exit /b 0

rem remove intermediate files from the project folder
:clean
del /q app.res main.obj genver.obj genver.exe version.h cert.inf >nul 2>&1
exit /b 0

rem Certificate source: SIGN_PFX (+SIGN_PFX_PASSWORD), else SIGN_THUMBPRINT, else a self-signed cert.
:sign
set "TS="
if defined SIGN_TIMESTAMP_URL set TS=/tr "%SIGN_TIMESTAMP_URL%" /td SHA256
if defined SIGN_PFX (
  signtool.exe sign /fd SHA256 %TS% /f "%SIGN_PFX%" /p "%SIGN_PFX_PASSWORD%" build\PrinterDriverBackup.exe
  exit /b
)
if defined SIGN_THUMBPRINT (
  signtool.exe sign /fd SHA256 %TS% /sha1 %SIGN_THUMBPRINT% build\PrinterDriverBackup.exe
  exit /b
)
set "CN=PrinterDriverBackup Self-Signed"
certutil.exe -user -store My "%CN%" >nul 2>&1
if not errorlevel 1 goto :sign_self
> cert.inf echo [NewRequest]
>> cert.inf echo Subject = "CN=%CN%"
>> cert.inf echo RequestType = Cert
>> cert.inf echo KeyLength = 2048
>> cert.inf echo KeyUsage = 0x80
>> cert.inf echo HashAlgorithm = SHA256
>> cert.inf echo Exportable = TRUE
>> cert.inf echo ValidityPeriod = Years
>> cert.inf echo ValidityPeriodUnits = 5
>> cert.inf echo [EnhancedKeyUsageExtension]
>> cert.inf echo OID = 1.3.6.1.5.5.7.3.3
certreq.exe -new -q -f cert.inf PrinterDriverBackup.cer >nul
if errorlevel 1 exit /b 1
:sign_self
signtool.exe sign /fd SHA256 %TS% /a /s My /n "%CN%" build\PrinterDriverBackup.exe
if errorlevel 1 exit /b 1
del PrinterDriverBackup.cer >nul 2>&1
certutil.exe -user -store My "%CN%" PrinterDriverBackup.cer >nul
exit /b 0

:err_vswhere
echo ERROR: vswhere.exe not found.
goto :fail
:err_vs
echo ERROR: Visual Studio C++ tools not found.
goto :fail
:err_vcvars
echo ERROR: vcvars64.bat failed.
goto :fail
:err_ver
echo ERROR: version.h generation failed.
goto :fail
:err_rc
echo ERROR: rc.exe failed.
goto :fail
:err_cl
echo ERROR: compile or link failed.
:fail
call :clean
pause
exit /b 1
