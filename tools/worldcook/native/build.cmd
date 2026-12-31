@echo off
rem Windows: builds ..\_build\worldcook_lzo.dll with the engine's own LZO sources
setlocal
cd /d "%~dp0"
if not exist ..\_build mkdir ..\_build
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
rem /FIstdafx.h: a quoted include looks beside its own source first, and xrCore has a stdafx.h too
for %%f in (rt_lzo_init rt_lzo1x_9x rt_lzo1x_d2) do copy /y "..\..\..\src\xrCore\%%f.cpp" ..\_build\ >nul || exit /b 1
cl /nologo /O2 /MT /LD /w /I. /I..\..\..\src\xrCore /Fo..\_build\ /Fe..\_build\worldcook_lzo.dll ^
  lzo_wrap.cpp ..\_build\rt_lzo_init.cpp ..\_build\rt_lzo1x_9x.cpp ..\_build\rt_lzo1x_d2.cpp
