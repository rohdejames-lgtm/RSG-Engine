# Builds the RSG engine (DX11-AVX) with the version rules of ENGINE_PLAN.md (M0 0.2, R7).
# Version source: src\xrCore\engine_name.h XRAY_MT_VERSION. Ledger of delivered versions: tools\versions.txt (tracked).
#   powershell -File tools\build.ps1             build and deliver to _build\delivered
#   powershell -File tools\build.ps1 -CheckOnly  run the refusals and version checks only
param([switch]$CheckOnly, [string]$Configuration = 'DX11-AVX')
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$src = Join-Path $repo 'src'
$ledger = Join-Path $PSScriptRoot 'versions.txt'
function Fail($m) { Write-Host "BUILD FAILED: $m"; exit 1 }
function Git { $r = & git.exe -C $repo @args; if ($LASTEXITCODE -ne 0) { Fail "git $args" }; $r }

# 1. no game and no other build while we work
$busy = Get-Process -Name 'Anomaly*', 'RSG*', 'xrEngine*', 'MSBuild' -ErrorAction SilentlyContinue
if ($busy) { Fail ("running: " + (($busy | ForEach-Object { "$($_.ProcessName) pid $($_.Id)" }) -join ', ')) }

# 2. one version; resource.rc and the exe name must agree with it
$head = Get-Content (Join-Path $src 'xrCore\engine_name.h') -Raw
if ($head -notmatch '#define\s+XRAY_MT_VERSION\s+"(\d+)\.(\d+)\.(\d+)"') { Fail 'XRAY_MT_VERSION not found in engine_name.h' }
$ver = "$($Matches[1]).$($Matches[2]).$($Matches[3])"
$comma = $ver.Replace('.', ',') + ',0'
$rc = Get-Content (Join-Path $src 'xrEngine\resource.rc') -Raw
foreach ($p in "FILEVERSION\s+$comma\b", "PRODUCTVERSION\s+$comma\b", "`"FileVersion`",\s*`"$([regex]::Escape($ver)).0`"", "`"ProductVersion`",\s*`"$([regex]::Escape($ver)).0`"") {
    if ($rc -notmatch $p) { Fail "version mismatch: engine_name.h says $ver, resource.rc does not match /$p/" }
}
if ($rc -notmatch "`"OriginalFilename`",\s*`"(RSG-$([regex]::Escape($ver))(-[A-Za-z0-9]+)?\.exe)`"") { Fail "version mismatch: resource.rc OriginalFilename is not RSG-$ver[-tag].exe" }
$exeName = $Matches[1]

# 3. hash of the engine source (git tree of src as it is on disk); a changed source needs a raised version
function SourceHash {
    $tmp = Join-Path $repo '.git\index.build'
    Copy-Item (Join-Path $repo '.git\index') $tmp -Force
    $env:GIT_INDEX_FILE = $tmp
    try {
        Git -c core.safecrlf=false add -A -- src 2>$null | Out-Null
        $tree = Git write-tree
        Git rev-parse "${tree}:src"
    } finally { $env:GIT_INDEX_FILE = $null; Remove-Item $tmp -Force }
}
$hash = SourceHash
$delivered = @()
if (Test-Path $ledger) { $delivered = @(Get-Content $ledger | Where-Object { $_ -and $_ -notmatch '^#' } | ForEach-Object { $f = $_ -split '\s+'; [pscustomobject]@{ Version = $f[0]; Hash = $f[1] } }) }
$same = @($delivered | Where-Object { $_.Version -eq $ver })
if ($same -and $same[-1].Hash -ne $hash) { Fail "source changed but the version was not raised: $ver was delivered with source $($same[-1].Hash), now $hash" }
if ($delivered -and -not $same) {
    $top = ($delivered | ForEach-Object { [version]$_.Version } | Sort-Object)[-1]
    if ([version]$ver -le $top) { Fail "version $ver is not above the last delivered $top" }
}

# 4. commit stamp (ignored by git, so it is not part of the source hash)
$commit = Git rev-parse --short HEAD
if (Git status --porcelain -- src) { $commit += '+dirty' }
Write-Host "version $ver  exe $exeName  commit $commit  source $hash"
if ($CheckOnly) { Write-Host 'CHECKS PASSED'; exit 0 }
$stamp = Join-Path $src 'xrCore\engine_commit.generated.h'
$text = "#define XRAY_MT_COMMIT `"$commit`""
if (!(Test-Path $stamp) -or (Get-Content $stamp -Raw).Trim() -ne $text) { Set-Content $stamp $text -Encoding Ascii }

# 5. clean link
$build = Join-Path $repo '_build'
if (Test-Path $build) { Get-ChildItem $build -Recurse -File -Include *.iobj, *.ipdb | Remove-Item -Force }
$out = Join-Path $build '_game\bin_dbg\AnomalyDX11AVX.exe'
if (Test-Path $out) { Remove-Item $out -Force }
$dist = Join-Path $build 'delivered'
New-Item -ItemType Directory $dist -Force | Out-Null
$log = Join-Path $dist "build-$ver.log"
$msbuild = 'C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\amd64\MSBuild.exe'
$sw = [Diagnostics.Stopwatch]::StartNew()
& $msbuild (Join-Path $src 'engine-vs2026.sln') /t:xrEngine "/p:Configuration=$Configuration" /p:Platform=x64 /m /nr:false /nologo /v:q "/flp:LogFile=$log;Verbosity=normal" | Select-Object -Last 3
$code = $LASTEXITCODE
$sw.Stop()
Write-Host ("build time {0:n0} s, log $log" -f $sw.Elapsed.TotalSeconds)
if ($code -ne 0) { Fail "MSBuild exit $code" }
if (!(Select-String -Path $log -Pattern '^\s*0 Error\(s\)' -Quiet)) { Fail 'log does not say 0 Error(s)' }
$all = Select-String -Path $log -Pattern 'All \d+ functions were compiled' | Select-Object -First 1
if (!$all) { Fail 'log does not say "All N functions were compiled" (link was not clean)' }
Write-Host $all.Line.Trim()
if (!(Test-Path $out)) { Fail "no exe at $out" }
if ((SourceHash) -ne $hash) { Fail 'the source changed during the build' }

# 6. deliver; an earlier exe is never overwritten
$dest = Join-Path $dist $exeName
if (Test-Path $dest) { Rename-Item $dest ("{0}.{1:yyyyMMdd-HHmmss}.exe" -f [IO.Path]::GetFileNameWithoutExtension($exeName), (Get-Item $dest).LastWriteTime) }
Copy-Item $out $dest
$sha = (Get-FileHash $dest -Algorithm SHA256).Hash
if (!(Test-Path $ledger)) { Set-Content $ledger '# version source-tree commit exe-sha256' -Encoding Ascii }
Add-Content $ledger "$ver $hash $commit $sha" -Encoding Ascii
Write-Host "DELIVERED $dest"
Write-Host "SHA256 $sha"
Write-Host 'commit tools\versions.txt'
