@echo off
rem Builds the assets under Content\NetDemo from Tools\create_netdemo_assets.py. Close the editor first.
setlocal
set ENGINE=C:\Program Files\Epic Games\UE_5.8\Engine
"%ENGINE%\Binaries\Win64\UnrealEditor-Cmd.exe" "%~dp0..\OnlineThirdPerson.uproject" -run=pythonscript -script="%~dp0create_netdemo_assets.py" -EnablePlugins=PythonScriptPlugin -unattended -nosplash
exit /b %ERRORLEVEL%
