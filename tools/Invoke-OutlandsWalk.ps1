[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [ValidateSet('Status', 'Walk', 'Stop')]
    [string] $Action,

    [ValidatePattern('^(?:wm[0-9]{2}_[a-z_]+|rsg_outlands_junction)$')]
    [string] $Level,

    [double[]] $Waypoints,

    [ValidateSet('live-game','live-junction-game','live-works-streaming')]
    [string] $Profile = 'live-game',

    [ValidateRange(1, 300)]
    [int] $TimeoutSeconds = 90
)

$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
$play = Join-Path $project (Join-Path $Profile 'appdata/play')
if (-not (Test-Path -LiteralPath $play -PathType Container)) {
    throw 'The isolated Outlands game has no appdata/play directory.'
}

$culture = [Globalization.CultureInfo]::InvariantCulture
$command = $Action.ToLowerInvariant()
if ($Action -eq 'Walk') {
    if (-not $Level -or $Waypoints.Count -lt 2 -or $Waypoints.Count -gt 16 -or $Waypoints.Count % 2) {
        throw 'Specify a level and one to eight X,Z pairs for a walk.'
    }
    $coordinates = foreach ($coordinate in $Waypoints) {
        if ([double]::IsNaN($coordinate) -or [double]::IsInfinity($coordinate) -or [Math]::Abs($coordinate) -gt 10000) {
            throw 'Coordinates must be finite and within 10 km of the level origin.'
        }
        $coordinate.ToString('0.####', $culture)
    }
    $command = "$Level $($coordinates -join ' ')"
}

$inbox = Join-Path $play 'physics_walk_command.txt'
$outbox = Join-Path $play 'physics_walk_result.txt'
$commandLock = [Threading.Mutex]::new($false, 'Local\RsgOutlandsWalkCommand')
$completed = $false
$issued = $null
try {
    try { $locked = $commandLock.WaitOne(5000) } catch [Threading.AbandonedMutexException] { $locked = $true }
    if (-not $locked) { throw 'Another sender is publishing a command.' }
    try {
        $previousId = 0L
        if ((Test-Path -LiteralPath $inbox) -and ([IO.File]::ReadAllText($inbox) -match '^([0-9]{1,10}) ')) {
            $previousId = [long]$Matches[1]
        }
        if ((Test-Path -LiteralPath $outbox) -and ([IO.File]::ReadAllText($outbox) -match '^ID ([0-9]{1,10})')) {
            $previousId = [Math]::Max($previousId, [long]$Matches[1])
        }
        $id = [Math]::Max($previousId + 1, [DateTimeOffset]::UtcNow.ToUnixTimeSeconds())
        $pending = Join-Path $play ('physics_walk_' + [Guid]::NewGuid().ToString('N') + '.tmp')
        $issued = "$id $command`n"
        [IO.File]::WriteAllText($pending, $issued, [Text.Encoding]::ASCII)
        try {
            for ($attempt = 1; ; $attempt++) {
                try {
                    if (Test-Path -LiteralPath $inbox) {
                        [IO.File]::Replace($pending, $inbox, [NullString]::Value)
                    } else {
                        [IO.File]::Move($pending, $inbox)
                    }
                    break
                } catch [IO.IOException] {
                    if ($attempt -ge 5) { throw }
                    Start-Sleep -Milliseconds 100
                }
            }
        } finally {
            if (Test-Path -LiteralPath $pending) { Remove-Item -LiteralPath $pending }
        }
    } finally {
        $commandLock.ReleaseMutex()
    }

    $deadline = [DateTimeOffset]::UtcNow.AddSeconds($TimeoutSeconds)
    while ([DateTimeOffset]::UtcNow -lt $deadline) {
        $result = $null
        if (Test-Path -LiteralPath $outbox) {
            try { $result = [IO.File]::ReadAllText($outbox) } catch [IO.IOException] {}
        }
        if ($result -match "\AID $id\r?\n" -and $result -match '(?m)^DONE (PASS|FAIL)\b[^\r\n]*\r?\n\z') {
            $completed = $true
            $passed = $Matches[1] -eq 'PASS'
            Write-Output $result.TrimEnd()
            if (-not $passed) { exit 2 }
            exit 0
        }
        Start-Sleep -Milliseconds 200
    }
    throw "The actor did not finish command $id after $TimeoutSeconds seconds."
} finally {
    try {
        if ($Action -eq 'Walk' -and $issued -and -not $completed) {
            try { $locked = $commandLock.WaitOne(5000) } catch [Threading.AbandonedMutexException] { $locked = $true }
            if (-not $locked) { throw 'Could not withdraw the command. Send Stop to cancel the route.' }
            try {
                for ($attempt = 1; ; $attempt++) {
                    try {
                        if ((Test-Path -LiteralPath $inbox) -and [IO.File]::ReadAllText($inbox) -eq $issued) {
                            Remove-Item -LiteralPath $inbox -Force -ErrorAction Stop
                        }
                        break
                    } catch [IO.IOException] {
                        if ($attempt -ge 5) { throw }
                        Start-Sleep -Milliseconds 100
                    }
                }
            } finally {
                $commandLock.ReleaseMutex()
            }
        }
    } finally {
        $commandLock.Dispose()
    }
}
