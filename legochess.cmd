@echo off
setlocal
cd /d "%~dp0"
set "HOST=%~dp0build\host-x64\legochess_recomp.exe"
set "CFG=%~dp0legochess.ini"
if defined LEGOCHESS_CONFIG set "CFG=%LEGOCHESS_CONFIG%"
if not exist "%HOST%" (
  echo LEGO Chess host not built: "%HOST%" 1>&2
  pause
  exit /b 1
)
if not exist "%CFG%" (
  echo LEGO Chess config not found: "%CFG%" 1>&2
  pause
  exit /b 1
)
"%HOST%" --config "%CFG%" %*
endlocal
