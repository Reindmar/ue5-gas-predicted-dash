@echo off
rem Runs the automatic Play test (Tools\pie_test.py) and prints its result lines. Close the editor first.
rem   RunPieTest.bat          every ability on a clean network
rem   RunPieTest.bat badnet   the same abilities with lag and packet loss on the first client
rem Exit code 0 only when the run passed.
setlocal
set ENGINE=C:\Program Files\Epic Games\UE_5.8\Engine
set LOG=%~dp0..\Saved\Logs\PieTest.log
"%ENGINE%\Binaries\Win64\UnrealEditor.exe" "%~dp0..\OnlineThirdPerson.uproject" -EnablePlugins=PythonScriptPlugin -unattended -nosplash -ExecCmds="py %~dp0pie_test.py %1" -abslog="%LOG%"
findstr /C:"NetDemoTest:" "%LOG%"
findstr /C:"NetDemoTest: RESULT PASS" "%LOG%" >nul
exit /b %ERRORLEVEL%
