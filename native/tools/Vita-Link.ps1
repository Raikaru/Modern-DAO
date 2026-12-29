# Optional companion to Vita-Benchmark.ps1. Run it only from your local kit.
# The synchronized folder contains fixed test names and CSV data only.
function Select-PhysicsFolder([string]$Path) {
    if (!$Path) {
        Add-Type -AssemblyName System.Windows.Forms
        $dialog = [System.Windows.Forms.FolderBrowserDialog]::new()
        $dialog.Description = 'Select DAO Vita Bench in your mounted private Google Drive'
        $dialog.ShowNewFolderButton = $false
        try {
            if ($dialog.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) { $Path = $dialog.SelectedPath }
        } finally { $dialog.Dispose() }
        if (!$Path) { $Path = Read-Host 'Full path to the mounted DAO Vita Bench folder' }
    }
    if (!$Path) { throw 'A local synchronized folder is required.' }
    $dir = Get-Item -LiteralPath $Path
    if (!$dir.PSIsContainer) { throw 'Pick the DAO Vita Bench folder.' }
    $flag = Join-Path $dir.FullName 'DAO-VITA-1.txt'
    if (![IO.File]::Exists($flag) -or (Get-Item -LiteralPath $flag).Length -gt 128 -or
        [IO.File]::ReadAllText($flag).Trim() -cne 'DAO Physics - private linked benchmark folder. Protocol DAOB1.') {
        throw 'Folder marker is missing. Refresh the mount and select DAO Vita Bench.'
    }
    return $dir.FullName
}

function New-PhysicsPairing {
    $bytes = [byte[]]::new(16)
    $rng = [Security.Cryptography.RandomNumberGenerator]::Create()
    try { $rng.GetBytes($bytes) } finally { $rng.Dispose() }
    return [BitConverter]::ToString($bytes).Replace('-', '').ToLowerInvariant()
}

function Request-PhysicsSample([ipaddress]$Ip, [string]$Pairing, [string]$Id,
            [ValidateSet('standard','crowd','queries','cloth','ping')][string]$Preset) {
    if ($Id -cnotmatch '^[a-f0-9]{32}$' -or $Pairing -cnotmatch '^[a-f0-9]{32}$') {
        throw 'Invalid local pairing or request format.'
    }
    $connection = [Net.Sockets.TcpClient]::new([Net.Sockets.AddressFamily]::InterNetwork)
    try {
        $pending = $connection.BeginConnect($Ip,32187,$null,$null)
        if (!$pending.AsyncWaitHandle.WaitOne(2500)) { throw 'No response.' }
        $connection.EndConnect($pending)
        $stream = $connection.GetStream()
        $stream.ReadTimeout = if ($Preset -eq 'ping') { 4000 } else { 90000 }
        $stream.WriteTimeout = 3000
        $buf = [Text.Encoding]::ASCII.GetBytes("DAOB1 $Pairing $Id $Preset" + [char]10)
        $stream.Write($buf,0,$buf.Length)
        $data = [byte[]]::new(65537)
        $count = 0
        $cutoff = [datetime]::UtcNow.AddSeconds(95)
        do {
            $n = $stream.Read($data,$count,$data.Length-$count)
            $count += $n
            if ($count -gt 65536 -or [datetime]::UtcNow -gt $cutoff) { throw 'Oversized or incomplete response.' }
        } while ($n -gt 0)
        if (!$count) { throw 'Device declined the request.' }
        return [Text.Encoding]::ASCII.GetString($data,0,$count)
    } finally { $connection.Dispose() }
}

function Publish-PhysicsReport([string]$Path, [string]$Data) {
    # Never replace an existing result, even after a delayed sync.
    $bytes = [Text.Encoding]::ASCII.GetBytes($Data)
    $file = [IO.File]::Open($Path,[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::None)
    try { $file.Write($bytes,0,$bytes.Length) } finally { $file.Dispose() }
    if ([IO.File]::ReadAllText($Path) -cne $Data) { throw 'The synchronized file could not be verified.' }
}

function Start-PhysicsLink([ipaddress]$Ip, [string]$Pairing, [string]$Queue, [string]$Scratch, [int]$Wait) {
    $platform = if ([ipaddress]::IsLoopback($Ip)) { 'host' } else { 'vita' }
    $session = [guid]::NewGuid().ToString('N')
    $deadline = [datetime]::UtcNow.AddMinutes($Wait)
    do {
        try {
            if ((Request-PhysicsSample $Ip $Pairing $session 'ping') -ceq ('READY DAOB1' + [char]10)) { break }
        } catch { }
        if ([datetime]::UtcNow -ge $deadline) { throw 'No paired app. Check Wi-Fi, version 1.01 and Triangle.' }
        Start-Sleep -Seconds 3
    } while ($true)
    $started = [datetime]::UtcNow
    $limit = $started.AddHours(2)
    $stamp = $started.ToString('yyyyMMddTHHmmssZ')
    $lastPing = $started
    Publish-PhysicsReport (Join-Path $Queue "online-$session.txt") ("DAOB1 $platform $stamp" + [char]10)
    Write-Host 'Linked. Keep the app in the foreground on your trusted Wi-Fi. You may close this helper at any time.'
    $completed = 0
    $seen = @{}
    try {
        while ([datetime]::UtcNow -lt $limit -and $completed -lt 24) {
            $requests = @(Get-ChildItem -LiteralPath $Queue -Filter 'request-*.txt' -File | Sort-Object Name)
            foreach ($item in $requests) {
                if ($completed -ge 24 -or [datetime]::UtcNow -ge $limit) { break }
                if ($item.Name -cnotmatch '^request-([a-f0-9]{32})-(standard|crowd|cloth|queries)\.txt$') { continue }
                $id = $Matches[1]
                $preset = $Matches[2]
                $dest = Join-Path $Queue ("result-$id-$preset.csv")
                if ($seen.ContainsKey($id) -or [IO.File]::Exists($dest) -or $item.Length -gt 96) { continue }
                if ([IO.File]::ReadAllText($item.FullName).Trim() -cne "DAOB1 $id $preset") { continue }
                Write-Host "Running $preset..."
                $payload = Request-PhysicsSample $Ip $Pairing $id $preset
                [IO.File]::WriteAllText($Scratch,$payload,[Text.Encoding]::ASCII)
                $rows = @(Read-VitaResults $Scratch $id $platform $preset)
                if ($rows.Count -ne 18) { throw 'Rejected an incomplete or mismatched device result.' }
                Publish-PhysicsReport $dest $payload
                $seen[$id] = $true
                ++$completed
                $lastPing = [datetime]::UtcNow
                $failed = @($rows | Where-Object { $_.status -eq 'FAIL' }).Count
                Write-Host "Saved $preset with $failed failed checks."
            }
            if (([datetime]::UtcNow - $lastPing).TotalSeconds -ge 20) {
                try {
                    if ((Request-PhysicsSample $Ip $Pairing $session 'ping') -cne ('READY DAOB1' + [char]10)) { break }
                } catch { break }
                $lastPing = [datetime]::UtcNow
            }
            Start-Sleep -Seconds 4
        }
    } finally {
        Write-Host "Link closed after $completed tests. Press Cross on the Vita to stop linked mode."
        $stamp = [datetime]::UtcNow.ToString('yyyyMMddTHHmmssZ')
        Publish-PhysicsReport (Join-Path $Queue "closed-$session.txt") ("DAOB1 $platform $stamp $completed" + [char]10)
    }
}
