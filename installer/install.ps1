# RSG Engine installer for S.T.A.L.K.E.R. Anomaly / GAMMA
# https://github.com/rohdejames-lgtm/RSG-Engine
#
# Finds the game, makes a backup, puts the newest RSG Engine and its mod in. -Uninstall takes it out again.
# It sends nothing anywhere; the only addresses it opens are api.github.com and github.com.
# It changes no Windows setting, no execution policy and nothing in your antivirus.
#
#   -GamePath <folder>  the Anomaly folder, skips the search
#   -Uninstall          puts back what was there before
#   -Package <zip>      uses a package you downloaded (its .sha256 file must lie beside it)
#   -Yes                asks nothing (stops where only you can decide)
#   -Root <folder>      searches only in this folder
#   -NoElevate          does not ask for administrator rights
param(
    [string]$GamePath, [switch]$Uninstall, [string]$Package, [switch]$Yes, [string]$Root, [switch]$NoElevate
)
$RsgMain = {
param(
    [string]$GamePath, [switch]$Uninstall, [string]$Package, [switch]$Yes, [string]$Root, [switch]$NoElevate,
    # the next three are set by the installer itself when it starts again as administrator
    [switch]$Elevated, [string]$StartIn, [string[]]$PlayerFolders
)
Set-StrictMode -Off
$ErrorActionPreference = 'Stop'
$Repo = 'rohdejames-lgtm/RSG-Engine'
$ApiUrl = "https://api.github.com/repos/$Repo/releases/latest"
$FileUrl = "https://github.com/$Repo/releases/download/"
$ModName = 'GAMMA Script Performance'
$BackupName = 'RSG-Engine-Backup'
$ExeRel = 'bin\AnomalyDX11AVX.exe'
$Ctx = @{ Log = New-Object 'System.Collections.Generic.List[string]'; LogFile = $null; Temp = $null; Pkg = $null
        Games = [ordered]@{}; Old = [ordered]@{}; Inis = [ordered]@{}; Open = $null; FullDone = $false }

# ---------------------------------------------------------------- messages
function Log([string]$t) {
    $line = (Get-Date -Format 'yyyy-MM-dd HH:mm:ss') + '  ' + $t
    if ($Ctx.LogFile) { try { [IO.File]::AppendAllText((L $Ctx.LogFile), $line + "`r`n") } catch { } } else { $Ctx.Log.Add($line) }
}
function Say([string]$t, [string]$color) {
    if ($color) { Write-Host $t -ForegroundColor $color } else { Write-Host $t }
    if ($t) { Log $t }
}
function Set-Log([string]$file) {
    $Ctx.LogFile = $file
    if ($Ctx.Log.Count) { [IO.File]::AppendAllText((L $file), ($Ctx.Log -join "`r`n") + "`r`n"); $Ctx.Log.Clear() }
}
# codes: 1 error, 2 stopped by the player, 3 game not found or not supported
function Fail([string]$t, [int]$code = 1) {
    $e = New-Object System.InvalidOperationException $t
    $e.Data['rsg'] = $code
    throw $e
}
function Ask([string]$q) {
    $a = $null
    try { $a = Read-Host $q } catch { }
    if ($null -eq $a) { Fail 'No answer came. Nothing more was done.' 2 }
    Log "$q -> $a"
    return $a.Trim().Trim('"').Trim()
}
function Is-Yes([string]$a) { $a -match '^(y|yes|j|ja|oui|si|s\u00ED|da|\u0434\u0430)$' }      # everything else is no
function Explain($err) {
    $e = $err.Exception; $all = @()
    while ($e) { $all += $e; $e = $e.InnerException }
    foreach ($x in $all) { if ($x.Data -and $x.Data.Contains('rsg')) { return $x.Message } }
    $last = $all[-1]
    foreach ($x in $all) {
        switch ('{0:X8}' -f $x.HResult) {
            { $_ -in '800700E1', '800700E2' } { return "Your antivirus blocked a file ($($last.Message)). Look into its history. If you trust this package, allow the file there yourself and start the installer again." }
            { $_ -in '80070020', '80070021' } { return "A file is in use by another program. Close the game, Mod Organizer, and open editors or Explorer windows, then try again. ($($last.Message))" }
            { $_ -in '80070070', '80070027' } { return 'The drive is full. Make some room and try again.' }
        }
        if ($x -is [UnauthorizedAccessException]) { return "Windows does not allow writing here. A cause can be 'Controlled folder access' in Windows Security, or missing rights. ($($last.Message))" }
    }
    return $last.Message
}

# ---------------------------------------------------------------- files
function L([string]$p) { if ($p.Length -ge 240 -and $p -notlike '\\*') { '\\?\' + $p } else { $p } }
function Has-File([string]$p) { [IO.File]::Exists((L $p)) }
function Has-Dir([string]$p) { [IO.Directory]::Exists((L $p)) }
function Up([string]$p) { [IO.Path]::GetDirectoryName($p) }
function Full([string]$p) {
    $f = [IO.Path]::GetFullPath($p)
    if ($f.Length -gt 3) { $f = $f.TrimEnd('\') }
    return $f
}
function Under([string]$p, [string]$dir) { $p.StartsWith($dir.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase) }
function Hash([string]$p) {
    if (-not (Has-File $p)) { return $null }
    $sha = [Security.Cryptography.SHA256]::Create()
    $f = New-Object IO.FileStream((L $p), [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]'ReadWrite,Delete')
    try { return ([BitConverter]::ToString($sha.ComputeHash($f)) -replace '-').ToLowerInvariant() } finally { $f.Dispose(); $sha.Dispose() }
}
function Attr([string]$p) { ([int][IO.File]::GetAttributes((L $p))) -band 39 }   # read-only, hidden, system, archive
function Set-Attr([string]$p, [int]$a) { [IO.File]::SetAttributes((L $p), [IO.FileAttributes]$(if ($a) { $a } else { 128 })) }
function Make-Dir([string]$p) { [void][IO.Directory]::CreateDirectory((L $p)) }
# Never writes into a file that is there: it can be a hard link, and then another copy of the game would change too.
# The new file is made beside it and takes its place.
function Put-File([string]$from, [string]$to, [int]$attr) {
    Make-Dir (Up $to)
    $new = "$to.rsg-new"
    try {
        for ($i = 1; ; $i++) {
            try {
                Drop-File $new
                [IO.File]::Copy((L $from), (L $new), $false)
                Drop-File $to
                [IO.File]::Move((L $new), (L $to))
                break
            } catch {
                $h = '{0:X8}' -f $_.Exception.GetBaseException().HResult
                if ($i -ge 4 -or $h -notin '80070020', '80070021') { throw }
                Start-Sleep -Milliseconds 400          # a virus scanner often holds a new file for a moment
            }
        }
    } catch { try { Drop-File $new } catch { }; throw }
    Set-Attr $to $attr
}
function Drop-File([string]$p) {
    if (-not (Has-File $p)) { return }
    $a = [IO.File]::GetAttributes((L $p))
    if (-not ($a -band 1)) { [IO.File]::Delete((L $p)); return }
    # read-only: must be taken off to delete, and is set again before the name goes, because a hard link shares it
    [IO.File]::SetAttributes((L $p), 'Normal')
    try { $f = New-Object IO.FileStream((L $p), [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]'ReadWrite,Delete', 4096, [IO.FileOptions]::DeleteOnClose) }
    finally { [IO.File]::SetAttributes((L $p), $a) }
    $f.Dispose()
}
function Drop-Dir([string]$p) {
    if (-not (Has-Dir $p)) { return }
    foreach ($f in [IO.Directory]::GetFiles((L $p), '*', 'AllDirectories')) {
        if ([IO.File]::GetAttributes($f) -band 1) { [IO.File]::SetAttributes($f, 'Normal') }
    }
    [IO.Directory]::Delete((L $p), $true)
}
function Is-Empty([string]$p) { @([IO.Directory]::GetFileSystemEntries((L $p))).Count -eq 0 }
function Save-Json($o, [string]$file) {
    $tmp = "$file.new"
    [IO.File]::WriteAllText((L $tmp), ($o | ConvertTo-Json -Depth 6), (New-Object Text.UTF8Encoding $false))
    Drop-File $file
    [IO.File]::Move((L $tmp), (L $file))
}
function Load-Json([string]$file) {
    try { return ([IO.File]::ReadAllText((L $file)) | ConvertFrom-Json) } catch { return $null }
}
# a relative path that can not leave its folder
function Safe-Rel([string]$r) {
    if (-not $r -or $r -match '[:*?"<>|\x00-\x1f]' -or $r -match '^[\\/]') { return $false }
    foreach ($part in ($r -split '[\\/]')) { if ($part -eq '' -or $part -match '^\.+$' -or $part -match '[. ]$') { return $false } }
    return $true
}
# empty, only zeros at the start (a power cut leaves such files), or a program that is none
function Is-Damaged([string]$p) {
    $f = New-Object IO.FileStream((L $p), [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]'ReadWrite,Delete')
    try { $b = New-Object byte[] 4096; $n = $f.Read($b, 0, 4096) } finally { $f.Dispose() }
    if ($p -match '\.(exe|dll)$') { return $n -lt 2 -or $b[0] -ne 77 -or $b[1] -ne 90 }
    return -not ($b -ne 0)
}
function Free-Space([string]$p) {
    try { return (New-Object IO.DriveInfo ([IO.Path]::GetPathRoot($p))).AvailableFreeSpace } catch { return [long]::MaxValue }
}
function Need-Space([string]$p, [long]$bytes) {
    if ((Free-Space $p) -lt $bytes) {
        Fail ('Not enough free space on {0} : {1:N0} MB are needed, {2:N0} MB are free. Nothing was changed.' -f [IO.Path]::GetPathRoot($p), ($bytes / 1MB), ((Free-Space $p) / 1MB))
    }
}
function New-Temp {
    if (-not $Ctx.Temp) {
        $Ctx.Temp = Join-Path ([IO.Path]::GetTempPath()) ('rsg-' + [Guid]::NewGuid().ToString('N'))
        Make-Dir $Ctx.Temp
    }
    return $Ctx.Temp
}

# ---------------------------------------------------------------- one safe change of many files
# Every file that will change is copied and checked first, a journal is written, then the files change.
# Undo-Changes brings everything back from the journal, also after a power cut.
function Do-Changes([string]$dir, [string]$game, $changes, $moves) {
    $j = @{ Format = 1; State = 'preparing'; Game = $game; Items = @(); Dirs = @(); Moves = @($moves); Mos = @($Ctx.Mos | ForEach-Object { $_.Dir }); Was = $Ctx.Was }
    $items = New-Object System.Collections.ArrayList
    foreach ($c in $changes) {
        $h = Hash $c.To; $a = 32
        if ($h) {
            $a = Attr $c.To
            $copy = "$dir\before\$($c.Rel)"
            Put-File $c.To $copy 128
            if ((Hash $copy) -ne $h) { Fail "The backup of $($c.To) is not equal to the file. Nothing was changed." }
        }
        [void]$items.Add(@{ To = $c.To; Rel = $c.Rel; H = $h; A = $a })
    }
    $j.Items = @($items)
    $missing = @{}
    foreach ($c in $changes) {
        if (-not $c.From) { continue }
        $d = Up $c.To
        while ($d -and -not $missing.ContainsKey($d) -and -not (Has-Dir $d)) { $missing[$d] = 1; $d = Up $d }
    }
    $j.Dirs = @($missing.Keys | Sort-Object { $_.Length })
    $j.State = 'working'
    Save-Json $j "$dir\journal.json"
    $Ctx.Open = $dir; $Ctx.Half = $null
    foreach ($m in $moves) { [IO.Directory]::Move((L $m.From), (L $m.To)) }
    foreach ($c in $changes) {
        if ($c.From) {
            Put-File $c.From $c.To $c.Attr
            if ((Hash $c.To) -ne $c.Hash) { Fail "The file $($c.To) is not right after copying. An antivirus program can be the cause: look into its history." }
        } else { Drop-File $c.To }
        Log "$(if ($c.From) { 'written' } else { 'removed' })  $($c.To)"
    }
    return $j.Dirs
}
function Close-Changes([string]$dir) {
    $j = Load-Json "$dir\journal.json"; $j.State = 'done'; Save-Json $j "$dir\journal.json"
    $Ctx.Open = $null
}
function Undo-Changes([string]$dir, [string]$game) {
    $j = Load-Json "$dir\journal.json"
    $Ctx.Open = $null
    if (-not $j -or $j.Game -ne $game) { Fail "The journal in $dir can not be read. Your old files are in $dir\before." }
    $bad = 0; $mos = @(Find-Mos $game $j.Mos $j.Was); $app = App-Data $game
    foreach ($i in @($j.Items)) {
        if (-not (Safe-Rel $i.Rel) -or -not (Is-OwnPlace $i.To $game $mos)) {
            if (Has-Dir (Up $i.To)) { $bad++; Say "  not put back: $($i.To)  (this place does not belong to the game or its Mod Organizer)" Red }
            continue
        }
        try {
            Drop-File "$($i.To).rsg-new"
            if ((Hash $i.To) -ne $i.H) {
                if ($i.H) { Put-File "$dir\before\$($i.Rel)" $i.To $i.A } else { Drop-File $i.To }
            } elseif ($i.H -and (Attr $i.To) -ne $i.A) { Set-Attr $i.To $i.A }
            if ((Hash $i.To) -ne $i.H) { throw 'not equal' }
        } catch { $bad++; Say "  not put back: $($i.To)  ($(Explain $_))" Red }
    }
    foreach ($m in @($j.Moves)) {
        if (-not $m -or -not (Is-Cache $m.From $app) -or -not (Is-Cache $m.To $app)) { continue }
        try { if ((Has-Dir $m.To) -and -not (Has-Dir $m.From)) { [IO.Directory]::Move((L $m.To), (L $m.From)) } } catch { Log "shader cache not moved back: $($_.Exception.Message)" }
    }
    Remove-EmptyDirs $j.Dirs $game $mos
    $j.State = $(if ($bad) { 'working' } else { 'rolled-back' })
    Save-Json $j "$dir\journal.json"
    if (Has-File "$dir\backup.json") { $m = Load-Json "$dir\backup.json"; if ($m -and -not $bad -and $dir -notlike '*\undo') { $m.State = 'rolled-back'; Save-Json $m "$dir\backup.json" } }
    if ($bad) { Say "$bad files could not be put back. Your old files are safe in $dir\before . Start the installer again, it tries once more." Red; return $false }
    try { Drop-Dir "$dir\before"; Drop-Dir "$dir\original" } catch { }
    return $true
}
function Remove-EmptyDirs($dirs, [string]$game, $mos) {
    foreach ($d in @(@($dirs) | Where-Object { $_ } | Sort-Object { $_.Length } -Descending)) {
        try { if ((Is-OwnPlace "$d\x" $game $mos) -and (Has-Dir $d) -and (Is-Empty $d)) { [IO.Directory]::Delete((L $d)) } } catch { }
    }
}

# ---------------------------------------------------------------- what belongs to the game
# The backup and journal files lie where every program can change them, and this runs as administrator.
# So a place named in them counts only if it is in the game itself or in a Mod Organizer that starts this game.
function Is-OwnPlace([string]$p, [string]$game, $mos) {
    if (-not (Safe-Rel ($p -replace '^([A-Za-z]:\\+|\\\\)'))) { return $false }
    if ((Under $p "$game\bin") -or (Under $p "$game\gamedata")) { return $true }
    foreach ($m in $mos) {
        if (Under $p "$($m.Mods)\$ModName") { return $true }
        if ([IO.Path]::GetFileName($p) -eq 'modlist.txt' -and (Up (Up $p)) -eq $m.Profiles) { return $true }
    }
    return $false
}
function Is-Cache([string]$p, [string]$app) { $p -and (Up $p) -eq $app -and [IO.Path]::GetFileName($p) -match '^shaders_cache(-[\w-]+)?$' }
# all Mod Organizers of this game: beside it, already found, or named in $dirs. $oldGame: where the game was before its folder was moved.
function Find-Mos([string]$game, $dirs, [string]$oldGame) {
    foreach ($d in @($dirs)) { if ($d) { try { Add-Ini (Full $d) } catch { } } }
    foreach ($n in (Up $game), $game) {
        if (-not $n) { continue }
        Add-Ini $n.TrimEnd('\')
        foreach ($d in @(try { [IO.Directory]::GetDirectories($n) } catch { })) { Add-Ini $d }
    }
    foreach ($m in $Ctx.Inis.Values) {
        if ($m.Game -eq $game) { $m }
        elseif ($oldGame -and $m.Game -eq $oldGame -and -not (Has-Dir $oldGame)) { @{ Ini = $m.Ini; Dir = $m.Dir; Game = $game; Mods = (Moved $m.Mods $oldGame $game); Profiles = (Moved $m.Profiles $oldGame $game) } }
    }
}
# the same path after the folder around the game was moved
function Moved([string]$p, [string]$from, [string]$to) {
    $a = Up $from
    if ($p -and $a -and (Under $p $a)) { return (Up $to) + $p.Substring($a.Length) }
    return $p
}
function Area([int]$i) { if ($i) { "mod$i" } else { 'mod' } }      # the backup keeps the mod of each Mod Organizer in a folder of its own

# ---------------------------------------------------------------- finding the game
function Is-Game([string]$d) {
    if (-not $d -or -not (Has-File "$d\fsgame.ltx") -or -not (Has-File "$d\$ExeRel")) { return $false }
    return (Has-Dir "$d\db") -or (Has-Dir "$d\gamedata") -or (Has-File "$d\AnomalyLauncher.exe")
}
function Add-Game([string]$d) {
    $d = Full $d
    if ($Ctx.Games.Contains($d) -or $Ctx.Old.Contains($d)) { return }
    $short = $d; if ($Root -and (Under $d $Root)) { $short = $d.Substring($Root.Length) }
    if ($short -match '(?i)backup|back-up|sicherung|\.bak(\\|$)|(\\|^)copy of |- (copy|kopie)( \(\d+\))?(\\|$)') { $Ctx.Old[$d] = 1 } else { $Ctx.Games[$d] = 1 }
}
# values as Qt writes them: plain, "quoted", @ByteArray(...), \\ and \x escapes
function Qt-Value([string]$v) {
    $v = $v.Trim()
    if ($v.Length -ge 2 -and $v[0] -eq '"' -and $v[-1] -eq '"') { $v = $v.Substring(1, $v.Length - 2) }
    $bytes = $false
    if ($v -match '^@ByteArray\((.*)\)$') { $v = $Matches[1]; $bytes = $true }
    $u = [Text.Encoding]::UTF8; $out = New-Object IO.MemoryStream
    foreach ($m in [regex]::Matches($v, '\\x([0-9a-fA-F]+)|\\(.)|([^\\]+)')) {
        if ($m.Groups[1].Success) {
            $n = [Convert]::ToInt32($m.Groups[1].Value, 16)
            $b = $(if ($bytes) { , [byte]($n -band 255) } else { $u.GetBytes([string][char]$n) })
        } elseif ($m.Groups[2].Success) { $b = $u.GetBytes($m.Groups[2].Value) } else { $b = $u.GetBytes($m.Groups[3].Value) }
        $out.Write($b, 0, $b.Length)
    }
    return $u.GetString($out.ToArray())
}
function Read-Mo([string]$ini) {
    $v = @{}; $sec = ''
    try { $lines = [IO.File]::ReadAllLines((L $ini)) } catch { return $null }
    foreach ($line in $lines) {
        if ($line -match '^\[(.+)\]\s*$') { $sec = $Matches[1] }
        elseif ($sec -in 'General', 'Settings' -and $line -match '^(gamePath|selected_profile|base_directory|mod_directory|profiles_directory)=(.*)$') { $v[$Matches[1]] = Qt-Value $Matches[2] }
    }
    if (-not $v.gamePath) { return $null }
    try {
        $dir = Up $ini
        $base = $(if ($v.base_directory) { $v.base_directory } else { $dir })
        $mods = $(if ($v.mod_directory) { $v.mod_directory } else { '%BASE_DIR%/mods' })
        $prof = $(if ($v.profiles_directory) { $v.profiles_directory } else { '%BASE_DIR%/profiles' })
        return @{ Ini = $ini; Dir = $dir; Game = Full $v.gamePath; Profile = $v.selected_profile
                  Mods = Full ($mods.Replace('%BASE_DIR%', $base)); Profiles = Full ($prof.Replace('%BASE_DIR%', $base)) }
    } catch { return $null }
}
function Add-Ini([string]$dir) {
    $ini = "$dir\ModOrganizer.ini"
    if ($Ctx.Inis.Contains($ini) -or -not (Has-File $ini)) { return }
    $m = Read-Mo $ini
    if (-not $m -or -not (Has-Dir $m.Mods) -or -not (Has-Dir $m.Profiles)) { return }
    $Ctx.Inis[$ini] = $m
    if (Is-Game $m.Game) { Add-Game $m.Game }
}
# looks at one place and the folders around it
function Look-At([string]$p) {
    if (-not $p) { return }
    try { $d = Full $p } catch { return }
    if (Has-File $d) { $d = Up $d }
    for ($i = 0; $i -lt 3 -and $d; $i++) {
        foreach ($x in $d, "$($d.TrimEnd('\'))\Anomaly") { if (Is-Game $x) { Add-Game $x } }
        foreach ($x in $d, "$($d.TrimEnd('\'))\GAMMA") { Add-Ini $x }
        $d = Up $d
    }
}
function Look-AtShortcuts {
    try { $sh = New-Object -ComObject WScript.Shell } catch { return }
    foreach ($f in $PlayerFolders) {
        if (-not $f -or -not (Has-Dir $f)) { continue }
        foreach ($d in @(try { [IO.Directory]::GetDirectories($f) } catch { })) { Add-Ini $d }     # Mod Organizer keeps instances in AppData\Local\ModOrganizer
        if ($f -like '*\ModOrganizer') { continue }
        $links = @(); $level = @($f)            # three levels, never through links: a desktop can hold very large folders
        for ($i = 0; $i -lt 3 -and $level.Count -and $level.Count -lt 1000; $i++) {
            $below = @()
            foreach ($d in $level) {
                try {
                    $links += [IO.Directory]::GetFiles($d, '*.lnk')
                    foreach ($k in (New-Object IO.DirectoryInfo $d).GetDirectories()) { if (-not ([int]$k.Attributes -band 1024)) { $below += $k.FullName } }
                } catch { }
            }
            $level = $below
        }
        foreach ($l in $links) {
            try { $t = $sh.CreateShortcut($l).TargetPath } catch { continue }
            if ($t -match '(?i)anomaly|gamma|stalker|s\.t\.a\.l\.k|ModOrganizer') { Look-At $t }
        }
    }
}
function Drives {
    if ($Root) { return , $Root }
    return @([IO.DriveInfo]::GetDrives() | Where-Object { $_.DriveType -eq 'Fixed' -and $_.IsReady } | ForEach-Object { $_.RootDirectory.FullName })
}
# quick: two levels of every drive, deeper only in folders with a fitting name. full: everything.
function Scan([bool]$full) {
    $skip = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
    foreach ($n in '$Recycle.Bin', 'System Volume Information', 'node_modules', '.git', 'WinSxS', 'WindowsApps', 'Package Cache', $BackupName) { [void]$skip.Add($n) }
    $q = New-Object System.Collections.Queue
    foreach ($r in (Drives)) { $q.Enqueue(@($r, 0, $false)) }
    $n = 0; $watch = [Diagnostics.Stopwatch]::StartNew(); $next = 0
    while ($q.Count) {
        $dir, $depth, $hot = $q.Dequeue()
        $n++
        if ($watch.ElapsedMilliseconds -ge $next) {
            $next = $watch.ElapsedMilliseconds + 400
            Write-Progress -Activity 'Looking for the game' -Status "$n folders, $($Ctx.Games.Count) found" -CurrentOperation $dir
        }
        try { $kids = (New-Object IO.DirectoryInfo (L $dir)).GetDirectories() } catch { continue }
        $base = $dir.TrimEnd('\'); $leave = $null
        foreach ($k in $kids) {
            if ($k.Name -eq 'bin' -and (Is-Game $dir)) { Add-Game $dir; $leave = 'bin', 'gamedata', 'db', 'appdata', 'tools' }
            elseif ($k.Name -in 'mods', 'profiles', 'platforms' -and -not $leave -and (Has-File "$base\ModOrganizer.ini")) { Add-Ini $base; $leave = 'mods', 'profiles', 'downloads', 'overwrite', 'platforms', 'plugins', 'webcache' }
        }
        foreach ($k in $kids) {
            if ($skip.Contains($k.Name) -or ($leave -and $k.Name -in $leave)) { continue }
            if ([int]$k.Attributes -band 1024) { continue }     # link or junction
            if ($depth -eq 0 -and -not $Root -and $k.Name -match '^(Windows|Windows\.old|Recovery|PerfLogs|Config\.Msi|\$.*)$') { continue }
            $h = $hot -or $k.Name -match '(?i)stalker|s\.t\.a\.l|anomaly|gamma|game|spiele|jeux|juegos|giochi|gry|igry'
            if ($full -or $depth -lt 1 -or ($h -and $depth -lt 5)) { $q.Enqueue(@("$base\$($k.Name)", ($depth + 1), $h)) }
        }
    }
    Write-Progress -Activity 'Looking for the game' -Completed
    Log "search (full: $full): $n folders in $([int]$watch.Elapsed.TotalSeconds) s"
}
function Scan-All { if (-not $Ctx.FullDone) { Say 'Searching all fixed drives. This can take some minutes.'; Scan $true; $Ctx.FullDone = $true } }
# what a player types or gives with -GamePath: the game folder, its bin, the exe, or the folder above
function From-Typed([string]$p) {
    try { $p = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($p); $d = Full $p } catch { return $null }
    if (Has-File $d) { $d = Up $d }
    foreach ($x in $d, (Up $d), "$d\Anomaly") { if ($x -and (Is-Game $x)) { return (Full $x) } }
    $m = $(if (Has-File "$d\ModOrganizer.ini") { Read-Mo "$d\ModOrganizer.ini" })
    if ($m -and (Is-Game $m.Game)) { return $m.Game }
    if ((Has-File "$d\fsgame.ltx") -and (Has-Dir "$d\bin")) { return $d }       # the engine file itself is missing: it can be put in again
    return $null
}
function Pick-Game([bool]$searchAll) {
    if ($GamePath -and -not $searchAll) {
        $g = From-Typed $GamePath
        if (-not $g) { Fail "In $GamePath is no Anomaly (bin\AnomalyDX11AVX.exe and fsgame.ltx are missing). Nothing was changed." 3 }
        return $g
    }
    if (-not $searchAll) {
        Say 'Looking for your game...'
        if ($StartIn) { Look-At $StartIn }
        if ($PlayerFolders) { Look-AtShortcuts }
        Scan $false
    }
    if ($searchAll -or -not $Ctx.Games.Count) { Scan-All }
    while ($true) {
        $list = @($Ctx.Games.Keys)
        if (-not $list.Count -and $Ctx.Old.Count) { Say 'Only folders that look like backups were found:'; $list = @($Ctx.Old.Keys) }
        elseif ($list.Count -eq 1 -and -not $searchAll) { return $list[0] }
        if ($Yes -and $list.Count) { foreach ($g in $list) { Say "  $g" }; Fail 'Only you can say which one is meant. Start again with -GamePath and one of these folders. Nothing was changed.' 3 }
        if (-not $list.Count) {
            if ($Yes) { Fail 'No Anomaly was found. Start again with -GamePath and your Anomaly folder. Nothing was changed.' 3 }
            Say 'No Anomaly was found.'
            $a = Ask 'Type or paste the path of your Anomaly folder (the one with bin and gamedata in it), or press Enter to stop'
        } else {
            if ($Ctx.Games.Count -gt 1) { Say "$($list.Count) games were found:" }
            for ($i = 0; $i -lt $list.Count; $i++) {
                $date = try { [IO.File]::GetLastWriteTime("$($list[$i])\$ExeRel").ToString('yyyy-MM-dd') } catch { '' }
                Say ('  {0}  {1}   (engine of {2})' -f ($i + 1), $list[$i], $date)
            }
            $a = Ask $(if ($Ctx.FullDone) { 'Which one? Type its number, or the path of another folder, or press Enter to stop' } else { 'Which one? Type its number, S to search everywhere, the path of another folder, or press Enter to stop' })
        }
        if (-not $a) { Fail 'Stopped. Nothing was changed.' 2 }
        if ($a -match '^\d{1,4}$') { if ([int]$a -ge 1 -and [int]$a -le $list.Count) { return $list[[int]$a - 1] }; Say 'That number is not in the list.'; continue }
        if ($a -eq 's' -and -not $Ctx.FullDone) { Scan-All; continue }
        $g = From-Typed $a
        if ($g) { return $g }
        Say "In $a is no Anomaly."
    }
}
function Pick-Mo([string]$game) {
    if ($PlayerFolders -and $GamePath) { Look-AtShortcuts }
    for ($round = 0; ; $round++) {
        $list = @(Find-Mos $game | Sort-Object { [IO.File]::GetLastWriteTime($_.Ini) } -Descending)
        if ($list.Count -or $round -ge 2) { break }
        if ($round -eq 0) { if (-not $Ctx.FullDone) { Say 'The Mod Organizer of this game is not beside it, looking for it...'; Scan $false } } else { Scan-All }
    }
    while (-not $list.Count) {
        Say ''
        Say 'No Mod Organizer was found that starts this game.' Yellow
        Say 'RSG Engine is made for GAMMA (Anomaly 1.5.3 with Mod Organizer). The engine and its mod must be used together,'
        Say 'so a plain Anomaly without Mod Organizer is not supported.'
        if ($Yes) { Fail 'Nothing was changed.' 3 }
        $a = Ask 'If you have GAMMA, type the folder with ModOrganizer.exe. Or press Enter to stop'
        if (-not $a) { Fail 'Stopped. Nothing was changed.' 3 }
        $m = $(if (Has-File "$a\ModOrganizer.ini") { Read-Mo (Full "$a\ModOrganizer.ini") })
        if (-not $m) { Say 'There is no usable ModOrganizer.ini in this folder.' }
        elseif ($m.Game -ne $game) { Say "This Mod Organizer starts another game: $($m.Game)" }
        elseif (-not (Has-Dir $m.Mods)) { Say "Its mods folder is missing: $($m.Mods)" }
        else { $list = @($m) }
    }
    $mo = $list[0]
    if ($list.Count -gt 1) {
        Say "$($list.Count) Mod Organizers start this game:"
        for ($i = 0; $i -lt $list.Count; $i++) { Say "  $($i + 1)  $($list[$i].Dir)" }
        if ($Yes) { Fail 'Only you can say which one is meant. Start again without -Yes. Nothing was changed.' 3 }
        $a = Ask 'Which one do you play with? Type its number'
        if ($a -notmatch '^\d{1,4}$' -or [int]$a -lt 1 -or [int]$a -gt $list.Count) { Fail 'Stopped. Nothing was changed.' 2 }
        $mo = $list[[int]$a - 1]
    }
    $mo.List = "$($mo.Profiles)\$($mo.Profile)\modlist.txt"
    if (-not $mo.Profile -or -not (Safe-Rel $mo.Profile) -or -not (Has-File $mo.List)) { Fail "The mod list of the profile '$($mo.Profile)' was not found in $($mo.Profiles). Start Mod Organizer once, choose your profile, close it, and try again. Nothing was changed." 3 }
    return $mo
}

# ---------------------------------------------------------------- checks
function Check-Pc {
    if (-not [Environment]::Is64BitOperatingSystem) { Fail 'RSG Engine needs a 64 bit Windows. Nothing was changed.' 3 }
    try {
        # Asks Windows which processor extensions are switched on; bit 2 is AVX. Made in memory: Add-Type would write and
        # compile files in the temp folder, where another program could change them before the administrator runs them.
        $t = [Reflection.Emit.AssemblyBuilder]::DefineDynamicAssembly((New-Object Reflection.AssemblyName 'RsgCpu'), 'Run').DefineDynamicModule('RsgCpu').DefineType('Cpu', 'Public')
        $t.DefinePInvokeMethod('GetEnabledXStateFeatures', 'kernel32.dll', 'Public,Static,PinvokeImpl', 'Standard', [uint64], [Type]::EmptyTypes, 'Winapi', 'Ansi').SetImplementationFlags('PreserveSig')
        $k = $t.CreateType()
        $avx = [bool]($k::GetEnabledXStateFeatures() -band 4)
    } catch { Log "AVX not tested: $($_.Exception.Message)"; Say 'It could not be tested if your processor knows AVX (all since about 2012 do).'; return }
    if (-not $avx) { Fail 'Your processor does not know AVX. RSG Engine needs it. Nothing was changed.' 3 }
}
function Check-Closed($dirs) {
    while ($true) {
        $run = @()
        try { $all = @(Get-CimInstance Win32_Process -Property Name, ProcessId, ExecutablePath | ForEach-Object { @{ N = $_.Name; I = $_.ProcessId; P = $_.ExecutablePath } }) }
        catch { $all = @(Get-Process | ForEach-Object { @{ N = $_.Name + '.exe'; I = $_.Id; P = $_.Path } }) }
        foreach ($p in $all) {
            if ($p.I -eq $PID) { continue }
            if ($p.P) { foreach ($d in $dirs) { if ($d -and (Under $p.P $d)) { $run += $p.N; break } } }
            elseif ($p.N -match '^(Anomaly(DX|Launcher).*|ModOrganizer)\.exe$') { $run += $p.N }
        }
        if (-not $run.Count) { return }
        Say "Still running: $((@($run) | Sort-Object -Unique) -join ', ')" Yellow
        if ($Yes) { Fail 'Close the game, its launcher and Mod Organizer first. Nothing was changed.' }
        if ((Ask 'Please close the game, its launcher and Mod Organizer. Then press Enter (or type N to stop)') -match '^(n|no)$') { Fail 'Stopped. Nothing was changed.' 2 }
    }
}
function Check-Writable($dirs) {
    foreach ($d in $dirs) {
        if (-not $d -or -not (Has-Dir $d)) { continue }
        $t = "$d\rsg-test-$([Guid]::NewGuid().ToString('N').Substring(0,8)).tmp"
        try { [IO.File]::WriteAllText((L $t), ''); [IO.File]::Delete((L $t)) }
        catch { Fail "The folder $d can not be written to. A cause can be 'Controlled folder access' in Windows Security, or missing rights. Nothing was changed." }
    }
}
function Check-Free($files) {
    foreach ($f in $files) {
        if (-not (Has-File $f)) { continue }
        try { (New-Object IO.FileStream((L $f), [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::None)).Dispose() }
        catch { Fail "This file is in use by another program: $f . Close that program and try again. Nothing was changed." }
    }
}

# ---------------------------------------------------------------- the package
function Open-Web([string]$url) {
    if ([int][Net.ServicePointManager]::SecurityProtocol -ne 0) {
        $p = 3072; if ([enum]::IsDefined([Net.SecurityProtocolType], 12288)) { $p = 3072 -bor 12288 }
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]$p      # TLS 1.2 or newer, only inside this program
    }
    $r = [Net.HttpWebRequest]::Create($url)
    $r.UserAgent = 'RSG-Engine-Installer'; $r.Timeout = 30000; $r.ReadWriteTimeout = 60000
    if ($r.Proxy) { $r.Proxy.Credentials = [Net.CredentialCache]::DefaultCredentials }
    try { return $r.GetResponse() } catch {
        $e = $_.Exception; while ($e -and $e -isnot [Net.WebException]) { $e = $e.InnerException }
        $code = 0; if ($e -and $e.Response) { $code = [int]$e.Response.StatusCode }
        $own = "You can also download the zip and its .sha256 file from https://github.com/$Repo/releases and give the zip with -Package. Nothing was changed."
        if ($code -in 403, 429) { Fail "GitHub allows only a number of requests per hour, and this internet address has used them up. Try again in an hour. $own" }
        if ($code -eq 404) { Fail "GitHub has no such file or release at the moment. $own" }
        if ($code) { Fail "GitHub answered with error $code. Try again later. $own" }
        Fail "GitHub can not be reached. Is this PC on the internet, and does a firewall let PowerShell through? ($($_.Exception.GetBaseException().Message)) $own"
    }
}
function Get-Text([string]$url) {
    $a = Open-Web $url
    try { $t = New-Object IO.StreamReader($a.GetResponseStream(), [Text.Encoding]::UTF8); return $t.ReadToEnd() } finally { $a.Close() }
}
function Get-File([string]$url, [string]$file) {
    $a = Open-Web $url; $out = [IO.File]::Create($file)
    try {
        $in = $a.GetResponseStream(); $buf = New-Object byte[] 1048576; $sum = 0L; $all = $a.ContentLength; $w = [Diagnostics.Stopwatch]::StartNew(); $next = 0
        while (($n = $in.Read($buf, 0, $buf.Length)) -gt 0) {
            $out.Write($buf, 0, $n); $sum += $n
            if ($w.ElapsedMilliseconds -ge $next) {
                $next = $w.ElapsedMilliseconds + 400
                Write-Progress -Activity 'Downloading RSG Engine' -Status ('{0:N0} MB' -f ($sum / 1MB)) -PercentComplete $(if ($all -gt 0) { [Math]::Min(100, 100 * $sum / $all) } else { 0 })
            }
        }
        if ($all -gt 0 -and $sum -ne $all) { Fail 'The download broke off. Please start the installer again. Nothing was changed.' }
    } catch {
        if ($_.Exception -is [InvalidOperationException] -and $_.Exception.Data.Contains('rsg')) { throw }
        $b = $_.Exception.GetBaseException()
        if (('{0:X8}' -f $b.HResult) -in '80070070', '80070027') { throw }
        Fail "The download broke off. Please start the installer again. ($($b.Message)) Nothing was changed."
    } finally { $out.Dispose(); $a.Close(); Write-Progress -Activity 'Downloading RSG Engine' -Completed }
}
function Get-Release {
    $r = Get-Text $ApiUrl | ConvertFrom-Json
    $zip = @($r.assets | Where-Object { $_.name -match '^rsg-engine-[0-9][0-9.]*\.zip$' })
    if ($zip.Count -ne 1) { Fail 'The newest release has no package that this installer knows. Nothing was changed.' }
    $sum = @($r.assets | Where-Object { $_.name -eq $zip[0].name + '.sha256' })
    if ($sum.Count -ne 1) { Fail 'The newest release has no check sum file. Nothing was changed.' }
    foreach ($x in $zip[0], $sum[0]) { if (-not $x.browser_download_url.StartsWith($FileUrl)) { Fail "GitHub named an address outside of $Repo. Nothing was changed." } }
    return @{ Name = $zip[0].name; Url = $zip[0].browser_download_url; SumUrl = $sum[0].browser_download_url; Size = [long]$zip[0].size; Digest = [string]$zip[0].digest
              Version = ($zip[0].name -replace '^rsg-engine-|\.zip$') }
}
# checks the zip and unpacks what is needed; every file is compared with the list SHA256.txt inside
function Open-Package([string]$zip, [string]$sumText, [string]$digest) {
    if ($sumText -notmatch '(?im)^\s*([0-9a-f]{64})\b') { Fail 'The .sha256 file has no check sum in it. Nothing was changed.' }
    $want = $Matches[1].ToLowerInvariant()
    Add-Type -AssemblyName System.IO.Compression
    $f = New-Object IO.FileStream($zip, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read)      # nobody can change it while it is open
    $a = $null
    try {
        $sha = [Security.Cryptography.SHA256]::Create()
        $got = ([BitConverter]::ToString($sha.ComputeHash($f)) -replace '-').ToLowerInvariant()
        if ($got -ne $want -or ($digest -and $digest -ne "sha256:$got")) { Fail 'The check sum of the package is wrong: the download is damaged or was changed. Nothing was changed. Please download it again.' }
        Log "package sha256 $got"
        $f.Position = 0
        try { $a = New-Object IO.Compression.ZipArchive($f, [IO.Compression.ZipArchiveMode]::Read); $entries = @($a.Entries) }
        catch { Fail 'The package is not a readable zip file. Nothing was changed.' }
        $top = $null; $total = 0L; $files = @{}
        foreach ($e in $entries) {
            $n = $e.FullName.Replace('\', '/')
            if (-not (Safe-Rel $n.TrimEnd('/'))) { Fail "The package has a file with a forbidden path ($n). Nothing was changed." }
            $t = $n.Split('/')[0]
            if (-not $top) { $top = $t } elseif ($top -ne $t) { Fail 'The package does not look like an RSG Engine package. Nothing was changed.' }
            if ($n.EndsWith('/')) { continue }
            $r = $n.Substring($t.Length + 1)
            $total += $e.Length
            $files[$r] = $e
        }
        if (-not $files.ContainsKey('SHA256.txt') -or -not $files.ContainsKey('1-engine/bin/AnomalyDX11AVX.exe') -or -not @($files.Keys | Where-Object { $_ -like "2-mod/$ModName/*" }).Count) {
            Fail 'The package does not look like an RSG Engine package. Nothing was changed.'
        }
        if ($top -notmatch '^rsg-engine-([0-9][0-9.]*)$') { Fail 'The package has no version number. Nothing was changed.' }
        $ver = $Matches[1]
        if ($total -gt 4GB) { Fail 'The package is far too large. Nothing was changed.' }
        $dir = "$(New-Temp)\package"
        Need-Space $dir ($total + 50MB)
        $rd = New-Object IO.StreamReader($files['SHA256.txt'].Open()); $listText = $rd.ReadToEnd(); $rd.Dispose()
        $sums = @{}
        foreach ($line in ($listText -split "`r?`n")) { if ($line -match '^([0-9a-fA-F]{64})\s+\*?(?:\./)?(.+?)\s*$') { $sums[$Matches[2].Replace('\', '/')] = $Matches[1].ToLowerInvariant() } }
        foreach ($k in $sums.Keys) { if ($k -match '^[12]-' -and -not $files.ContainsKey($k)) { Fail "The package is not complete: $k is missing. Nothing was changed." } }
        $out = New-Object System.Collections.ArrayList
        foreach ($k in @($files.Keys | Sort-Object)) {
            if ($k -match '^1-engine/((bin|gamedata)/.+)$') { $area = 'game'; $rel = $Matches[1] }
            elseif ($k -like "2-mod/$ModName/*") { $area = 'mod'; $rel = $k.Substring("2-mod/$ModName/".Length) }
            elseif ($k -match '^[12]-') { Fail "The package has a file at an unexpected place ($k). Nothing was changed." }
            else { continue }
            if (-not $sums[$k]) { Fail "The package has a file without check sum ($k). Nothing was changed." }
            $to = [IO.Path]::GetFullPath("$dir\$area\$($rel.Replace('/', '\'))")
            if (-not (Under $to $dir)) { Fail "The package has a file with a forbidden path ($k). Nothing was changed." }
            Make-Dir (Up $to)
            try { $src = $files[$k].Open(); $dst = [IO.File]::Create((L $to)); try { $src.CopyTo($dst) } finally { $dst.Dispose(); $src.Dispose() } }
            catch [IO.InvalidDataException] { Fail 'The package is damaged. Nothing was changed. Please download it again.' }
            if ((Hash $to) -ne $sums[$k]) { Fail "The file $k is not as it should be after unpacking. The package is damaged, or an antivirus program took the file away: look into its history. Nothing was changed." }
            [void]$out.Add(@{ Area = $area; Rel = $rel.Replace('/', '\'); From = $to; Hash = $sums[$k]; Size = $files[$k].Length })
        }
        return @{ Version = $ver; Files = $out; Size = [long](($out | ForEach-Object { $_.Size } | Measure-Object -Sum).Sum) }
    } finally { if ($a) { $a.Dispose() }; $f.Dispose() }
}

# ---------------------------------------------------------------- mod list
# Works on the bytes one to one, so that encoding, BOM, line ends and order stay as they are.
function List-Text([string]$file) {
    $b = [IO.File]::ReadAllBytes((L $file))
    $enc = $(if ($b.Length -ge 2 -and $b[0] -eq 255 -and $b[1] -eq 254) { [Text.Encoding]::Unicode } else { [Text.Encoding]::GetEncoding(28591) })
    return @{ Enc = $enc; Text = $enc.GetString($b) }
}
$LinePattern = '(?im)^((?:\u00EF\u00BB\u00BF|\uFEFF)?)([+\-*])' + [regex]::Escape($ModName) + '[ \t]*(\r\n|\n|\r|\z)'
function List-State([string]$file) {
    $m = [regex]::Match((List-Text $file).Text, $LinePattern)
    if ($m.Success) { return $m.Groups[2].Value } else { return '' }
}
# state: + on, - off, empty: no line. Returns the path of a changed copy.
function List-Copy([string]$file, [string]$state) {
    $t = List-Text $file; $x = $t.Text
    $m = [regex]::Match($x, $LinePattern)
    if ($m.Success) {
        $new = $m.Groups[1].Value + $(if ($state) { $state + $ModName + $m.Groups[3].Value })
        $x = $x.Substring(0, $m.Index) + $new + $x.Substring($m.Index + $m.Length)
    } elseif ($state) {
        $nl = $(if ($x -match '\r\n') { "`r`n" } elseif ($x -match '\n') { "`n" } else { "`r`n" })
        # Mod Organizer writes the strongest mod first, and the mods of a separator above it.
        # Place: end of the section "G.A.M.M.A. End of List", else the strongest place, below the comment.
        $s = [regex]::Match($x, '(?im)^[+\-]G\.A\.M\.M\.A\. End of List_separator')
        if ($s.Success) { $at = $s.Index } else { $at = [regex]::Match($x, '\A(?:\u00EF\u00BB\u00BF|\uFEFF)?(?:#[^\r\n]*(?:\r\n|\n|\r|\z))*').Length }
        $pre = $(if ($at -gt 0 -and $x[$at - 1] -notin "`n", "`r" -and $x[$at - 1] -notin [char]0xBF, [char]0xFEFF) { $nl } else { '' })
        $x = $x.Substring(0, $at) + $pre + $state + $ModName + $nl + $x.Substring($at)
    }
    $f = "$(New-Temp)\modlist-$([Guid]::NewGuid().ToString('N')).txt"
    [IO.File]::WriteAllBytes($f, $t.Enc.GetBytes($x))
    return $f
}

# ---------------------------------------------------------------- the state on this PC
function Backup-Root([string]$game) { $u = Up $game; if ($u) { "$($u.TrimEnd('\'))\$BackupName" } else { "$game\$BackupName" } }
function Get-Backups([string]$game) {
    $r = Backup-Root $game; $out = @()
    if (-not (Has-Dir $r)) { return , $out }
    foreach ($d in @([IO.Directory]::GetDirectories($r) | Sort-Object -Descending)) {
        $m = Load-Json "$d\backup.json"
        if (-not $m -or $m.State -ne 'installed' -or -not $m.Game) { continue }
        $was = $m.Game
        if ($was -ne $game) {      # the whole folder was moved or renamed after the installation?
            if ((Has-Dir $was) -or [IO.Path]::GetFileName($was) -ne [IO.Path]::GetFileName($game)) { continue }
            foreach ($n in 'ModDirs', 'Mos', 'Dirs') { $m.$n = @($m.$n | ForEach-Object { Moved $_ $was $game }) }
            $m.Cache = Moved $m.Cache $was $game; $m.Game = $game
            foreach ($l in @($m.Lists)) { $l.Path = Moved $l.Path $was $game }
        }
        $out += @{ Dir = $d; M = $m; Was = $was }
    }
    return , $out
}
function Repair-Broken([string]$game) {
    $r = Backup-Root $game
    if (-not (Has-Dir $r)) { return }
    foreach ($d in @([IO.Directory]::GetDirectories($r) | Sort-Object -Descending)) {
        foreach ($x in "$d\undo", $d) {
            $j = $(if (Has-File "$x\journal.json") { Load-Json "$x\journal.json" })
            if ($j -and $j.State -eq 'working' -and $j.Game -eq $game) {
                Say 'The last run was cut off in the middle. Putting everything back first...'
                if (-not (Undo-Changes $x $game)) { Fail 'Please close all programs that use the game folder and start the installer again.' }
                Say 'Done.'
            }
        }
    }
}
function App-Data([string]$game) {
    try { foreach ($l in [IO.File]::ReadAllLines("$game\fsgame.ltx")) {
        if ($l -match '^\s*\$app_data_root\$\s*=\s*[^|]*\|[^|]*\|\s*([^|]+?)\s*(?:\|\s*([^|;]*?)\s*)?(?:\||;|$)') {
            if ($Matches[1] -eq '$fs_root$') { return (Full "$game\$($Matches[2])") } else { return (Full ([IO.Path]::Combine($game, $Matches[1], [string]$Matches[2]))) }
        } } } catch { }
    return "$game\appdata"
}
function Engine-Name([string]$exe) {
    if (-not (Has-File $exe)) { return 'none' }
    $t = [Text.Encoding]::GetEncoding(28591).GetString([IO.File]::ReadAllBytes((L $exe)))
    if ($t -cmatch 'RSG Engine V([0-9]+(?:\.[0-9]+)+)') { return "RSG Engine V$($Matches[1])" }
    if ($t -cmatch 'X-Ray MT') { return 'X-Ray MT (the older name of RSG Engine)' }
    if ($t.StartsWith('MZ')) { return 'GAMMA''s own engine' }
    return 'damaged'
}
function New-BackupDir([string]$game) {
    $r = Backup-Root $game; $n = Get-Date -Format 'yyyy-MM-dd_HH-mm-ss'; $d = "$r\$n"; $i = 1
    while (Has-Dir $d) { $i++; $d = "$r\${n}_$i" }
    Make-Dir $d
    return $d
}

# ---------------------------------------------------------------- install
function Good-Entry($e) { (Safe-Rel $e.R) -and $e.A -match '^(game|mod\d*)$' -and ($e.A -ne 'game' -or $e.R -match '^(bin|gamedata)\\') }
function Install([string]$game, $mo) {
    $exe = "$game\$ExeRel"; $modDir = "$($mo.Mods)\$ModName"; $app = App-Data $game
    $prev = (Get-Backups $game)[0]
    $target = @{ game = $game }; $modDirs = @(); $area = $null; $Ctx.Mos = @($mo)
    if ($prev) { $modDirs = @($prev.M.ModDirs) }
    for ($i = 0; $i -lt $modDirs.Count; $i++) { if ($modDirs[$i] -eq $modDir) { $area = Area $i } }
    $newMo = -not $area
    if ($newMo) { $area = Area $modDirs.Count; $modDirs += $modDir }
    $target[$area] = $modDir

    if (-not $Ctx.Pkg) {
        if ($Package) {
            if (-not (Has-File $Package)) { Fail "The package $Package was not found. Nothing was changed." }
            if (-not (Has-File "$Package.sha256")) { Fail "The check sum file $Package.sha256 is missing. Put it beside the package. Nothing was changed." }
            Say 'Checking the package...'
            $Ctx.Pkg = Open-Package $Package ([IO.File]::ReadAllText("$Package.sha256")) ''
        } else {
            Say 'Asking GitHub for the newest version...'
            $rel = Get-Release
            if ($prev -and $prev.M.Version -eq $rel.Version -and -not $newMo -and (List-State $mo.List) -eq '+') {
                $same = $true
                foreach ($e in @($prev.M.Files)) { if ($target[$e.A] -and (Hash "$($target[$e.A])\$($e.R)") -ne $e.N) { $same = $false; break } }
                if ($same) { Say "RSG Engine V$($rel.Version) is already installed, it is the newest version, and all its files are right. Nothing to do." Green; return 0 }
            }
            $t = New-Temp
            Need-Space $t ($rel.Size + 50MB)
            Say ('Downloading RSG Engine V{0} ({1:N0} MB)...' -f $rel.Version, ($rel.Size / 1MB))
            $sum = Get-Text $rel.SumUrl
            Get-File $rel.Url "$t\$($rel.Name)"
            Say 'Checking the package...'
            $Ctx.Pkg = Open-Package "$t\$($rel.Name)" $sum $rel.Digest
        }
    }
    $pkg = $Ctx.Pkg

    # what is there, what will change
    $engine = Engine-Name $exe
    $before = [ordered]@{}; if ($prev) { foreach ($e in @($prev.M.Files)) { if (Good-Entry $e) { $before["$($e.A)|$($e.R)"] = $e } } }
    $updated = $prev -and $engine -eq 'GAMMA''s own engine'          # GAMMA put its own engine back since the last run
    $byHand = $prev -and $engine -match 'RSG|X-Ray MT' -and (Hash $exe) -ne $before["game|$ExeRel"].N      # another RSG Engine was put in by hand: its files are no originals
    $changes = New-Object System.Collections.ArrayList; $files = New-Object System.Collections.ArrayList; $keep = New-Object System.Collections.ArrayList
    $seen = @{}; $nNew = 0; $nReplace = 0; $nFresh = 0; $exeSame = $false
    # Every original of the list below gets a copy in this backup: in "before" if the file changes now, else in "original".
    foreach ($p in $pkg.Files) {
        $a = $(if ($p.Area -eq 'mod') { $area } else { 'game' })
        $key = "$a|$($p.Rel)"; $seen[$key] = 1; $to = "$($target[$a])\$($p.Rel)"; $cur = Hash $to; $change = $cur -ne $p.Hash
        $attr = $(if ($cur) { Attr $to } else { 32 })
        $e = $before[$key]
        # changed since the last run, by an update of GAMMA or by the player: that file is the original from now on
        $fresh = $e -and $a -eq 'game' -and $cur -and $cur -ne $e.N -and $cur -ne $e.O -and -not $byHand -and ($updated -or $change) -and -not (Is-Damaged $to)
        if ($fresh) { $nFresh++ }
        if ($e -and -not $fresh) { $f = @{ A = $a; R = $p.Rel; N = $p.Hash; O = $e.O; OA = $e.OA }; $from = @("$($prev.Dir)\$($e.In)\$a\$($p.Rel)", $to, $p.From) }
        else { $f = @{ A = $a; R = $p.Rel; N = $p.Hash; O = $cur; OA = $attr }; $from = @($to) }
        if ($f.O) {
            if ($change -and $f.O -eq $cur) { $f.In = 'before' }
            else { $f.In = 'original'; [void]$keep.Add(@{ From = $from; To = "original\$a\$($p.Rel)"; Hash = $f.O }) }
        }
        [void]$files.Add($f)
        if ($a -eq 'game' -and $p.Rel -eq $ExeRel) { $exeSame = -not $change }
        if ($change) {
            [void]$changes.Add(@{ To = $to; From = $p.From; Hash = $p.Hash; Attr = $attr; Rel = "$a\$($p.Rel)" })
            if ($cur) { $nReplace++ } else { $nNew++ }
        }
    }
    foreach ($key in $before.Keys) {
        if ($seen[$key]) { continue }
        $e = $before[$key]; $old = "$($prev.Dir)\$($e.In)\$($e.A)\$($e.R)"
        if (-not $e.N -or -not $target[$e.A]) {      # a file that was only taken away, or the mod of another Mod Organizer: stays in the list
            [void]$files.Add(@{ A = $e.A; R = $e.R; N = $e.N; O = $e.O; OA = $e.OA; In = $(if ($e.O) { 'original' }) })
            if ($e.O) { [void]$keep.Add(@{ From = @($old); To = "original\$($e.A)\$($e.R)"; Hash = $e.O }) }
            continue
        }
        # a file of an older RSG version that the new one no longer has: back to what was there before
        $to = "$($target[$e.A])\$($e.R)"; $cur = Hash $to
        if ($cur -eq $e.O -or ($cur -and $cur -ne $e.N)) { continue }
        [void]$changes.Add(@{ To = $to; From = $(if ($e.O) { $old }); Hash = $e.O; Attr = $e.OA; Rel = "$($e.A)\$($e.R)" })
    }
    # an old mod that was put in by hand: its other files go to the backup
    if ($newMo -and (Has-Dir $modDir)) {
        foreach ($x in [IO.Directory]::GetFiles((L $modDir), '*', 'AllDirectories')) {
            $r = $x.Replace('\\?\', '').Substring($modDir.Length + 1)
            if ($seen["$area|$r"] -or $r -eq 'meta.ini') { continue }
            [void]$files.Add(@{ A = $area; R = $r; N = $null; O = (Hash $x); OA = (Attr $x); In = 'before' })
            [void]$changes.Add(@{ To = "$modDir\$r"; From = $null; Rel = "$area\$r" })
        }
    }
    $state = List-State $mo.List
    $listFrom = $null
    if ($state -ne '+') {
        $listFrom = List-Copy $mo.List '+'
        [void]$changes.Add(@{ To = $mo.List; From = $listFrom; Hash = (Hash $listFrom); Attr = (Attr $mo.List); Rel = 'profile\modlist.txt' })
    }
    if (-not $changes.Count) { Say "RSG Engine V$($pkg.Version) is already installed and all its files are right. Nothing to do." Green; return 0 }

    # the question
    $repair = $exeSame -or ($prev -and $prev.M.Version -eq $pkg.Version)
    $root0 = Backup-Root $game
    Say ''
    if ($repair) { Say "RSG Engine V$($pkg.Version) is already installed, but $($changes.Count) files are missing or different. They can be repaired:" }
    else { Say "RSG Engine V$($pkg.Version) will be installed:" }
    Say "  Game           $game"
    Say "  Engine now     $engine"
    Say "  Mod Organizer  $($mo.Dir)   (profile: $($mo.Profile))"
    Say "  Files          $nReplace replaced, $nNew added; the mod '$ModName' is switched on"
    Say "  Backup         $root0"
    if (-not (List-Text $mo.List).Text.Contains('G.A.M.M.A.')) { Say '  Note           This mod list does not look like GAMMA. RSG Engine was tested with GAMMA only.' Yellow }
    if (-not $prev -and $engine -like '*RSG*') { Say '  Note           The engine there now was put in by hand. Undoing brings back that one, not GAMMA''s.' }
    if ($nFresh) { Say "  Note           $nFresh files were changed since the last time, most likely by an update of GAMMA. They go to the backup, and undoing brings them back." }
    if ($prev -and $modDirs.Count -gt 1 -and $prev.M.Version -ne $pkg.Version) { Say '  Note           You used this installer with another Mod Organizer too. Run it again for that one before you play with it.' }
    if (-not $Yes) {
        $a = Ask 'Go on? (Y = yes, N = no, O = other game folder)'
        if ($a -match '^(o|other)$') { return -1 }
        if (-not (Is-Yes $a)) { Fail 'Stopped. Nothing was changed.' 2 }
    }

    # last checks, then the backup
    Check-Closed @($game, $mo.Dir)
    $backSize = 0L
    foreach ($c in $changes) { if (Has-File $c.To) { $backSize += (New-Object IO.FileInfo (L $c.To)).Length } }
    foreach ($o in $keep) {
        $o.Src = $o.From | Where-Object { (Hash $_) -eq $o.Hash } | Select-Object -First 1
        if (-not $o.Src) { Fail "A file in the older backup is missing or damaged: $($o.From[0]) . Nothing was changed." }
        $backSize += (New-Object IO.FileInfo (L $o.Src)).Length
    }
    Need-Space $game ($pkg.Size + $backSize + 100MB)
    Need-Space $mo.Mods 50MB
    Check-Free @($changes | ForEach-Object { $_.To })
    $dir = New-BackupDir $game
    Set-Log "$dir\install.log"; $Ctx.Half = $dir
    Say 'Making the backup...'
    foreach ($o in $keep) {
        Put-File $o.Src "$dir\$($o.To)" 128
        if ((Hash "$dir\$($o.To)") -ne $o.Hash) { Fail "The backup of $($o.Src) is not equal to the file. Nothing was changed." }
    }
    # The mod lists. Was: the state of the mod before; In: the whole old list, used if nobody changed the list since (Inst).
    $listNow = Hash $mo.List; $lists = @(); $n = 0
    $olds = @(if ($prev) { @($prev.M.Lists) | Where-Object { $_ } })
    if (@($olds | ForEach-Object { $_.Path }) -notcontains $mo.List) { $olds += @{ Path = $mo.List; Was = $state; Inst = $listNow; H = $listNow } }
    foreach ($o in $olds) {
        $mine = $o.Path -eq $mo.List; $l = @{ Path = $o.Path; Was = $o.Was; Inst = $o.Inst; H = $null; In = $null }
        $src = $(if ($o.In) { "$($prev.Dir)\$($o.In)" } else { $mo.List })
        if ($o.H -and (-not $mine -or $o.Inst -eq $listNow) -and (Hash $src) -eq $o.H) {
            $l.H = $o.H; $l.In = "original\list$n\modlist.txt"; $n++
            Put-File $src "$dir\$($l.In)" 128
        }
        if ($mine) { $l.Inst = $(if ($listFrom) { Hash $listFrom } else { $listNow }) }
        $lists += $l
    }
    if (Has-File "$app\user.ltx") {
        Put-File "$app\user.ltx" "$dir\user.ltx" 128
        if ((Hash "$dir\user.ltx") -ne (Hash "$app\user.ltx")) { Fail 'The backup of user.ltx is not equal to the file. Nothing was changed.' }
    }

    # shader cache: the old one is renamed and stays beside the new one, so it is never moved to another drive
    $moves = @(); $cache = $null; $cacheNow = "$app\shaders_cache"; $drop = @()
    if ($prev -and (Is-Cache $prev.M.Cache $app)) { if ($updated) { $drop += $prev.M.Cache } else { $cache = $prev.M.Cache } }
    if ((-not $repair -or $updated) -and (Has-Dir $cacheNow) -and -not ([int][IO.File]::GetAttributes($cacheNow) -band 1024)) {
        $to = "$cacheNow-$([IO.Path]::GetFileName($dir))"
        $moves = @(@{ From = $cacheNow; To = $to })
        if ($prev) { $drop += $to } else { $cache = $to }
    }

    Say 'Copying the new files...'
    $dirs = Do-Changes $dir $game $changes $moves

    # what the undo needs to know
    $allDirs = @($dirs); if ($prev) { $allDirs = @($allDirs + @($prev.M.Dirs) | Where-Object { $_ } | Select-Object -Unique) }
    Save-Json @{ Format = 1; State = 'installed'; Version = $pkg.Version; EngineBefore = $(if ($prev -and -not $updated) { $prev.M.EngineBefore } else { $engine }); Date = (Get-Date -Format 'yyyy-MM-dd HH:mm'); Game = $game; ModDirs = @($modDirs); Mos = @(@($mo.Dir) + @($prev.M.Mos) | Where-Object { $_ } | Select-Object -Unique)
                 Files = @($files); Dirs = $allDirs; Lists = @($lists); Cache = $cache } "$dir\backup.json"
    $new = @($files | Where-Object { $_.N -and -not $_.O -and $target[$_.A] } | ForEach-Object { "$($target[$_.A])\$($_.R)" })
    [IO.File]::WriteAllText("$dir\READ-ME.txt", (@(
        "Backup made by the RSG Engine installer before V$($pkg.Version) was put in.", "Game: $game", '',
        'To undo it, run the installer with -Uninstall. By hand: copy the contents of the "game" folder in "before"',
        '(and in "original", if it is there; that one counts first) over your Anomaly folder, delete the files listed below,',
        'untick the mod in Mod Organizer, and delete the folder shaders_cache in appdata of the game.',
        'user.ltx: your settings as they were.', "Old shader cache (the game can build it again; delete it together with this backup): $(if ($cache) { $cache } else { 'none' })", '',
        'Files that were not there before:') + $new) -join "`r`n", (New-Object Text.UTF8Encoding $true))
    Close-Changes $dir
    if ($prev) { try { $prev.M.State = 'replaced'; Save-Json $prev.M "$($prev.Dir)\backup.json" } catch { Log 'older backup not marked' } }
    foreach ($d in $drop) { try { Drop-Dir $d } catch { } }

    Say ''
    Say "Done. RSG Engine V$($pkg.Version) is $(if ($repair) { 'repaired' } else { 'installed' }), every file was checked." Green
    Say 'Start the game as always from Mod Organizer, with "Anomaly (DX11-AVX)". The first start takes longer.'
    Say "At the top of the loading screen must stand: RSG Engine V$($pkg.Version)"
    Say 'After an update or repair of GAMMA run this installer again.'
    Say "Backup and log: $dir"
    try { if ((Has-File "$app\user.ltx") -and [IO.File]::ReadAllText("$app\user.ltx") -match '(?m)^(mt_save|r2_mt_render_dynamic)') { Say "Tip: delete the lines that start with mt_save and r2_mt_render_dynamic in $app\user.ltx . They are from X-Ray MT 1.0 and hold back this version." } } catch { }
    return 0
}

# ---------------------------------------------------------------- uninstall
function Uninstall-It([string]$game) {
    $b = (Get-Backups $game)[0]
    if (-not $b) { Fail "There is no backup of this installer for $game, so there is nothing it can undo. If you installed by hand, see BACK TO THE OLD ENGINE in the README. Nothing was changed." 3 }
    $m = $b.M; $app = App-Data $game; $target = @{ game = $game }; $left = @()
    $mos = @(Find-Mos $game $m.Mos $b.Was); $Ctx.Mos = $mos; $Ctx.Was = $b.Was
    $modDirs = @($m.ModDirs)
    for ($i = 0; $i -lt $modDirs.Count; $i++) {
        if (@($mos | ForEach-Object { "$($_.Mods)\$ModName" }) -contains $modDirs[$i]) { $target[(Area $i)] = $modDirs[$i] } elseif ($modDirs[$i] -and (Has-Dir $modDirs[$i])) { $left += $modDirs[$i] }
    }
    Check-Closed (@($game) + @($mos | ForEach-Object { $_.Dir }))
    Say 'Comparing the files...'
    $work = New-Object System.Collections.ArrayList; $changed = New-Object System.Collections.ArrayList
    foreach ($e in @($m.Files)) {
        if (-not $target[$e.A] -or -not (Good-Entry $e)) { continue }
        $to = "$($target[$e.A])\$($e.R)"; $cur = Hash $to
        if ($cur -eq $e.O) { continue }
        $c = @{ To = $to; From = $(if ($e.O) { "$($b.Dir)\$($e.In)\$($e.A)\$($e.R)" }); Hash = $e.O; Attr = $e.OA; Rel = "$($e.A)\$($e.R)" }
        if ($c.From -and (Hash $c.From) -ne $e.O) { Fail "A file of the backup is missing or damaged: $($c.From) . Nothing was changed." }
        if (-not $cur -or $cur -eq $e.N) { [void]$work.Add($c) } else { [void]$changed.Add($c) }
    }
    Say ''
    Say "RSG Engine V$($m.Version) will be taken out, and what was there before comes back ($($m.EngineBefore)):"
    Say "  Game    $game"
    Say "  Backup  $($b.Dir)   (of $($m.Date))"
    foreach ($d in $left) { Say "  Note    $d is left as it is: no Mod Organizer of this game was found for it. Do not use this mod with the old engine." Yellow }
    $keep = $false
    if ($changed.Count) {
        Say "$($changed.Count) files were changed after the installation, most likely by an update of GAMMA:" Yellow
        foreach ($c in @($changed | Select-Object -First 10)) { Say "  $($c.To)" }
        if ($changed.Count -gt 10) { Say "  ... and $($changed.Count - 10) more" }
        if ($Yes) { Say 'They stay as they are now.'; $keep = $true }
        else {
            $a = Ask 'K = keep these files as they are now (right after an update of GAMMA), B = put the older ones from the backup back, N = stop'
            if ($a -match '^(k|keep)$') { $keep = $true } elseif ($a -notmatch '^(b|back)$') { Fail 'Stopped. Nothing was changed.' 2 }
        }
        if (-not $keep) { foreach ($c in $changed) { [void]$work.Add($c) } }
    } elseif (-not $Yes) { if (-not (Is-Yes (Ask 'Go on? (Y = yes, N = no)'))) { Fail 'Stopped. Nothing was changed.' 2 } }

    $i = 0
    foreach ($l in @($m.Lists)) {
        if (-not $l.Path -or [IO.Path]::GetFileName($l.Path) -ne 'modlist.txt' -or -not (Is-OwnPlace $l.Path $game $mos) -or -not (Has-File $l.Path)) { continue }
        $from = $(if ($l.In -and (Safe-Rel $l.In) -and (Hash $l.Path) -eq $l.Inst -and (Hash "$($b.Dir)\$($l.In)") -eq $l.H) { "$($b.Dir)\$($l.In)" } elseif ((List-State $l.Path) -ne $l.Was) { List-Copy $l.Path $l.Was })
        if ($from -and (Hash $from) -ne (Hash $l.Path)) { [void]$work.Add(@{ To = $l.Path; From = $from; Hash = (Hash $from); Attr = (Attr $l.Path); Rel = "profile$i\modlist.txt" }) }
        $i++
    }
    foreach ($a in @($target.Keys)) {      # Mod Organizer's own note about the mod goes with it
        $meta = "$($target[$a])\meta.ini"
        if ($a -eq 'game' -or @($m.Dirs) -notcontains $target[$a] -or -not (Has-File $meta) -or ($keep -and @($changed | Where-Object { $_.Rel -like "$a\*" }).Count)) { continue }
        [void]$work.Add(@{ To = $meta; From = $null; Rel = "$a\meta.ini" })
    }
    $undo = "$($b.Dir)\undo"
    $size = 0L; foreach ($c in $work) { foreach ($x in $c.To, $c.From) { if ($x -and (Has-File $x)) { $size += (New-Object IO.FileInfo (L $x)).Length } } }
    Need-Space $game ($size + 50MB)
    Check-Writable (@("$game\bin", "$game\gamedata") + @($target.Values))
    Check-Free @($work | ForEach-Object { $_.To })
    Drop-Dir $undo; Make-Dir $undo
    Set-Log "$($b.Dir)\uninstall.log"; $Ctx.Half = $undo
    Say 'Putting the old files back...'
    $moves = @(); $drop = @(); $cacheNow = "$app\shaders_cache"; $old = $(if (Is-Cache $m.Cache $app) { $m.Cache })
    if ((Has-Dir $cacheNow) -and -not ([int][IO.File]::GetAttributes($cacheNow) -band 1024)) { $drop += "$cacheNow-undo-$(Get-Date -Format 'yyyyMMddHHmmss')"; $moves += @{ From = $cacheNow; To = $drop[0] } }
    if ($old -and $keep) { $drop += $old }
    elseif ($old -and (Has-Dir $old) -and ($moves.Count -or -not (Has-Dir $cacheNow))) { $moves += @{ From = $old; To = $cacheNow } }
    [void](Do-Changes $undo $game $work $moves)
    Remove-EmptyDirs $m.Dirs $game $mos
    Close-Changes $undo
    $m.State = 'undone'; Save-Json $m "$($b.Dir)\backup.json"
    foreach ($d in $drop) { try { Drop-Dir $d } catch { } }
    if (-not $changed.Count -or $keep) { try { Drop-Dir $undo } catch { } }
    Say ''
    Say "Done. RSG Engine is out, the files from before are back and were checked." Green
    if ($keep) { Say 'Because files were changed since: run the update or repair of GAMMA''s launcher once.' }
    if ($changed.Count -and -not $keep) { Say "The changed files are kept in $undo\before ." }
    if ($m.EngineBefore -like '*RSG*' -or $m.EngineBefore -like '*X-Ray MT*') { Say "The engine there now is again: $($m.EngineBefore) (it had been put in by hand)." }
    Say "Your settings from before are in $($b.Dir)\user.ltx , if the old engine complains about a setting."
    Say 'You can delete the backup folder when the game runs well.'
    return 0
}

# ---------------------------------------------------------------- start
$code = 1; $tls = [Net.ServicePointManager]::SecurityProtocol; $ProgressPreference = 'Continue'
try {
    if ([Environment]::OSVersion.Platform -ne 'Win32NT') { Fail 'This installer is for Windows.' 3 }
    if (-not $StartIn -and -not $Root) { try { $StartIn = (Get-Location -PSProvider FileSystem).ProviderPath; if ($StartIn -eq $PSHOME) { $StartIn = [Environment]::CurrentDirectory } } catch { } }
    if (-not $PlayerFolders -and -not $Root) {
        $PlayerFolders = @(foreach ($n in 'Desktop', 'CommonDesktopDirectory', 'StartMenu', 'CommonStartMenu') { [Environment]::GetFolderPath($n) }) + "$([Environment]::GetFolderPath('LocalApplicationData'))\ModOrganizer"
    }
    foreach ($n in 'Package', 'Root', 'GamePath') {
        $v = Get-Variable $n -ValueOnly
        if ($v) { Set-Variable $n (Full $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($v)) }
    }
    $admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
    if (-not $admin -and -not $NoElevate) {
        if ($Elevated) { Fail 'Windows did not give administrator rights. Nothing was changed.' }
        Say 'The game can lie in a protected folder, so Windows will now ask you to let PowerShell run as administrator.'
        # This text is saved to a new file. The administrator window reads it, compares it with the check sum of the text
        # in memory here (never of the file, which another program could have changed), and runs what it read.
        $t = Join-Path ([IO.Path]::GetTempPath()) ('rsg-' + [Guid]::NewGuid().ToString('N'))
        Make-Dir $t
        $file = "$t\install.ps1"
        $bytes = [Text.Encoding]::UTF8.GetBytes($RsgMain.ToString())
        $sum = [BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash($bytes)) -replace '-'
        [IO.File]::WriteAllBytes($file, $bytes)
        $q = { param($x) "'" + [Management.Automation.Language.CodeGeneration]::EscapeSingleQuotedStringContent($x) + "'" }
        $arg = '-Elevated'
        foreach ($n in 'Package', 'Root', 'GamePath', 'StartIn') { $v = Get-Variable $n -ValueOnly; if ($v) { $arg += " -$n " + (& $q $v) } }
        if ($PlayerFolders) { $arg += ' -PlayerFolders ' + ((@($PlayerFolders) | Where-Object { $_ } | ForEach-Object { & $q $_ }) -join ',') }
        if ($Uninstall) { $arg += ' -Uninstall' }; if ($Yes) { $arg += ' -Yes' }
        $cmd = "`$env:PSModulePath=[Environment]::GetEnvironmentVariable('PSModulePath','Machine'); `$b=[IO.File]::ReadAllBytes($(& $q $file)); [IO.Directory]::Delete($(& $q $t),`$true); " +
               "if (([BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash(`$b)) -replace '-') -ne '$sum') { Read-Host 'The installer file was changed by another program. Stopped' } " +
               "else { `$RsgMain=[scriptblock]::Create([Text.Encoding]::UTF8.GetString(`$b)); [void](& `$RsgMain $arg) }"
        $ps = "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe"
        try { Start-Process -FilePath $ps -Verb RunAs -ArgumentList "-NoProfile -Command `"$cmd`"" }
        catch { Drop-Dir $t; Fail 'Windows was not allowed to start the installer as administrator. Nothing was changed.' 2 }
        Say 'It goes on in the new window.'
        $code = 0
    } else {
        if ($Elevated) { try { $Host.UI.RawUI.WindowTitle = 'RSG Engine installer' } catch { } }
        Say 'RSG Engine installer' Cyan
        if (-not $Uninstall) { Check-Pc }
        $other = $false
        do {
            $game = Pick-Game $other
            Say "Game: $game"
            if ($Uninstall) { Check-Closed @($game); Repair-Broken $game; $code = Uninstall-It $game }
            else {
                $mo = Pick-Mo $game
                Check-Closed @($game, $mo.Dir)
                Check-Writable @($game, "$game\bin", "$game\gamedata", $mo.Mods, (Up $mo.List))
                Repair-Broken $game
                $code = Install $game $mo
            }
            $other = $true
        } while ($code -eq -1)
    }
} catch {
    $err = $_; $text = Explain $err
    $code = $(if ($err.Exception.Data -and $err.Exception.Data.Contains('rsg')) { [int]$err.Exception.Data['rsg'] } else { 1 })
    if (-not $Ctx.Open -and $Ctx.LogFile -and $text -notlike '*Nothing was changed*') { $text += ' Nothing was changed.' }
    Say ''
    Say $text $(if ($code -eq 2) { 'Gray' } else { 'Red' })
    Log "at: $($err.InvocationInfo.ScriptLineNumber) $($err.Exception.GetType().FullName) $($err.ScriptStackTrace)"
} finally {
    if ($Ctx.Open) {      # an error, or Ctrl+C in the middle
        Say 'Putting everything back as it was...'
        try { if (Undo-Changes $Ctx.Open $game) { Say 'Everything is back as it was before.' } } catch { Say "$(Explain $_)" Red }
    }
    if ($Ctx.Half) { foreach ($n in 'before', 'original') { try { Drop-Dir "$($Ctx.Half)\$n" } catch { } } }      # a backup that was not finished
    if ($Ctx.LogFile -and $code) { Say "Log: $($Ctx.LogFile)" }
    if ($Ctx.Temp) { try { Drop-Dir $Ctx.Temp } catch { } }
    [Net.ServicePointManager]::SecurityProtocol = $tls
    if ($Elevated) { try { [void](Read-Host "`nPress Enter to close this window") } catch { } }
}
return $code
}
$RsgCode = & $RsgMain @PSBoundParameters
if ($PSCommandPath) { exit $RsgCode }
