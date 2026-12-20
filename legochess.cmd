@echo off
setlocal
cd /d "%~dp0"
set "ROOT=%~dp0"
set "HOST=%ROOT%build\host-x64\legochess_recomp.exe"
set "CFG=%ROOT%legochess.ini"
if defined LEGOCHESS_CONFIG set "CFG=%LEGOCHESS_CONFIG%"
if not exist "%CFG%" (
  echo LEGO Chess config not found: "%CFG%" 1>&2
  pause
  exit /b 1
)
for /f "usebackq tokens=1,* delims==" %%A in ("%CFG%") do (
  if /i "%%~A"=="host_windows" set "HOST=%%~B"
)
for %%F in ("%HOST%") do set "HOST=%%~fF"
if not exist "%HOST%" (
  echo LEGO Chess host not built: "%HOST%" 1>&2
  pause
  exit /b 1
)
"%HOST%" --config "%CFG%" %*
endlocal
