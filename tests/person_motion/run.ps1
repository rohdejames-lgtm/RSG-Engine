# Builds and runs the test with Visual Studio 2026; writes into %TEMP%\person_motion
param([string]$Src = "$PSScriptRoot\..\..\src")
$o = "$env:TEMP\person_motion"; New-Item -ItemType Directory -Force $o | Out-Null
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && cl /nologo /EHsc /O2 /std:c++17 /permissive /I`"$Src\xrGame`" /Fo`"$o\\`" /Fe`"$o\test.exe`" `"$PSScriptRoot\test.cpp`""
if ($LASTEXITCODE) { throw 'did not compile' }
& "$o\test.exe"; exit $LASTEXITCODE
