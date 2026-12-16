@echo off
rem Runs the automatic Play test (Tools\pie_test.py) and prints its result lines. Close the editor first.
rem   RunPieTest.bat          every ability on a clean network
rem   RunPieTest.bat badnet   the same abilities with lag and packet loss on the first client
rem   RunPieTest.bat series   a series of dashes on a clean and on a bad network, with a table of measurements
rem   RunPieTest.bat bursts   the same series with lag and packet loss in short bursts
rem   RunPieTest.bat runbursts   the burst series with dashes made while running
rem   RunPieTest.bat refusal  dashes the server refuses: how far the client got and how soon it was back
rem   RunPieTest.bat replay   corrections forced on moves without an error: the replay must not move the character
rem   RunPieTest.bat outage after   the connection is lost at the key press: how the server catches up with the dash
rem   RunPieTest.bat runoutage after   the connection is lost on the run, and the dash is pressed a moment later
rem   RunPieTest.bat capture  films one dash for README.md; needs ffmpeg, then Tools\make_gif.py
rem   RunPieTest.bat capturerun   the same for a dash on the run with the connection lost for 0.7 s
rem   RunPieTest.bat jumps    the series for jumps, whose command travels inside the movement updates
rem   RunPieTest.bat jumpbursts   the jump series with loss in bursts
rem A second word "after" (RunPieTest.bat series after) plays the scenario with netdemo.Mode 1; without it the dash is the stock one.
rem Exit code 0 only when the run passed.
setlocal
set ENGINE=C:\Program Files\Epic Games\UE_5.8\Engine
set LOG=%~dp0..\Saved\Logs\PieTest.log
rem An old log must not pass for the result of a run that never started.
if exist "%LOG%" del "%LOG%"
"%ENGINE%\Binaries\Win64\UnrealEditor.exe" "%~dp0..\OnlineThirdPerson.uproject" -EnablePlugins=PythonScriptPlugin -unattended -nosplash -ExecCmds="py %~dp0pie_test.py %1 %2" -abslog="%LOG%"
findstr /C:"NetDemoTest:" "%LOG%"
findstr /C:"NetDemoTest: RESULT PASS" "%LOG%" >nul
exit /b %ERRORLEVEL%
