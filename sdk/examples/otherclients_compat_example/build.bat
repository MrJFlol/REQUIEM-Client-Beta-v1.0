@echo off
rem Builds otherclients_example.dll as a Windows x64 DLL (clang-cl or MSVC cl).
setlocal
cd /d "%~dp0"
set "INC=%~dp0..\..\otherclients-sdk"
where clang-cl >nul 2>&1
if not errorlevel 1 (
  clang-cl /nologo /LD /O2 /std:c++17 /I "%INC%" dllmain.cpp /Fe:otherclients_example.dll
  exit /b %errorlevel%
)
where cl >nul 2>&1
if not errorlevel 1 (
  cl /nologo /LD /O2 /std:c++17 /EHsc /I "%INC%" dllmain.cpp /Fe:otherclients_example.dll
  exit /b %errorlevel%
)
echo [erro] clang-cl ou cl (Visual Studio x64) nao encontrado no PATH.
exit /b 1
