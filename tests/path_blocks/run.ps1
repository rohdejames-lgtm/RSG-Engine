# Builds and runs the test with Visual Studio 2026. usage: run.ps1 [-Src <src folder>] ; writes into %TEMP%\path_blocks
param([string]$Src = "$PSScriptRoot\..\..\src")
$o = "$env:TEMP\path_blocks"; New-Item -ItemType Directory -Force $o | Out-Null
$t = [IO.File]::ReadAllText("$Src\xrCore\_stl_extensions.h"); $a = $t.IndexOf("template <class T>`r`nclass xalloc"); if ($a -lt 0) { $a = $t.IndexOf("template <class T>`nclass xalloc") }
$b = $t.IndexOf("// vector<bool>", $a); if ($a -lt 0 -or $b -lt 0) { throw 'the containers were not found' }
[IO.File]::WriteAllText("$o\containers.inc", $t.Substring($a, $b - $a))
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && cl /nologo /EHsc /O2 /std:c++17 /permissive /I`"$o`" /I`"$Src\xrGame`" /Fo`"$o\\`" /Fe`"$o\test.exe`" `"$PSScriptRoot\test.cpp`""
if ($LASTEXITCODE) { throw 'did not compile' }
& "$o\test.exe"; exit $LASTEXITCODE
