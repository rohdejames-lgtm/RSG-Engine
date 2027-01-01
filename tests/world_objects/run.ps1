# The objects of a cooked world through the engine's own code (src\xrEngine\world\world_format.h), and once with a planted fault.
#   powershell -NoProfile -ExecutionPolicy Bypass -File run.ps1 [-World ...\world.wmi] [-Pages 200]
param([string]$World='X:\Waymark Outlands Supermap\paged\objects-v1\29km\world.wmi',[int]$Pages=200)
$e=Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$out=Join-Path $env:TEMP 'world_objects_test'; New-Item -ItemType Directory -Force $out | Out-Null
$lzo="$e\tools\worldcook\_build\worldcook_lzo.dll"; if(!(Test-Path $lzo)){ "no $lzo : run tools\worldcook\native\build.cmd"; exit 1 }
Copy-Item $lzo $out -Force
g++ -std=c++17 -O2 -Wall -Wextra -I "$e\src\xrEngine\world" "$PSScriptRoot\objects_test.cpp" $lzo -o "$out\objects_test.exe"
if($LASTEXITCODE){ 'FAIL: does not compile'; exit 1 }
& "$out\objects_test.exe" $World $Pages; if($LASTEXITCODE){ exit 1 }
$text=& "$out\objects_test.exe" $World 20 fault; "planted fault: $text"; if(!$LASTEXITCODE){ 'FAIL: the planted fault was not found'; exit 1 }
$text=& "$out\objects_test.exe" $World 20 fault box; "planted fault: $text"; if(!$LASTEXITCODE -or $text -notmatch 'outside the box'){ 'FAIL: the planted vertex outside the box was not found'; exit 1 }
'PASS'
