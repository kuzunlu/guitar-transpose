@echo off
rem Build, then run the tp_core unit tests and the plugin tests.  Usage:  scripts\test.bat [Release^|Debug]
setlocal
set CONFIG=%~1
if "%CONFIG%"=="" set CONFIG=Release
call "%~dp0build.bat" %CONFIG% || exit /b 1
"%~dp0..\build\%CONFIG%\tests\tp_tests.exe" || exit /b 4
"%~dp0..\build\%CONFIG%\tests\tp_plugin_tests_artefacts\%CONFIG%\tp_plugin_tests.exe"
