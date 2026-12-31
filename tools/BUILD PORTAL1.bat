@echo off
rem Builds the Portal 1 version of d3d9.dll into modfiles_portal1\bin
cd /d "%~dp0.."
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.Component.MSBuild -find MSBuild\**\Bin\MSBuild.exe`) do set "MSBUILD=%%i"
if not defined MSBUILD (echo Visual Studio with C++ was not found. & pause & exit /b 1)
"%MSBUILD%" l4d2vr.sln /t:Rebuild /m /p:Configuration=Release /p:Platform=x86 /p:PortalGame=1
pause
