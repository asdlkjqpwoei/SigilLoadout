@echo off
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0" || exit /b 1
set "PYTHONUTF8=1"
set "PYTHONDONTWRITEBYTECODE=1"
where.exe uv.exe >nul 2>nul
if errorlevel 1 goto SystemPython
uv.exe run --no-project --no-python-downloads --no-build --script "Tools\Pipeline.py" %*
goto Complete

:SystemPython
python.exe -B -X utf8 "Tools\Pipeline.py" %*

:Complete
set "Result=%errorlevel%"
popd
exit /b %Result%
