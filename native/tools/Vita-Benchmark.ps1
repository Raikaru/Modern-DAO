# Windows PowerShell 5.1+ and the curl shipped with Windows 10/11.
# Run on the same trusted LAN as VitaShell. No login, discovery, or cloud upload.
[CmdletBinding()]
param(
    [string]$Address,
    [string]$Package,
    [string]$OutputFolder,
    [switch]$AlreadyInstalled,
    [switch]$Linked,
    [string]$QueueFolder,
    [ValidatePattern('^[0-9a-f]{32}$')][string]$Collect,
    [ValidateRange(1,120)][int]$WaitMinutes = 12
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# Windows PowerShell 5.1 can bind parameter defaults before it establishes
# the script directory. Resolve the extracted kit once the script is running.
$kitFolder = [IO.Path]::GetDirectoryName($MyInvocation.MyCommand.Path)
if (!$Package) { $Package = Join-Path $kitFolder 'dao-physics.vpk' }
if (!$OutputFolder) { $OutputFolder = Join-Path $kitFolder 'results' }

function Get-VitaEndpoint([string]$Text) {
    $m = [regex]::Match($Text.Trim(), '^(?:ftp://)?([0-9]{1,3}(?:\.[0-9]{1,3}){3})(?::([0-9]{1,5}))?/?$')
    if (!$m.Success) { throw 'Enter only the IPv4 address and port shown by VitaShell.' }
    $ip = [ipaddress]::Parse($m.Groups[1].Value)
    $b = $ip.GetAddressBytes()
    $port = if ($m.Groups[2].Success) { [int]$m.Groups[2].Value } else { 1337 }
    if ($ip.ToString() -ne $m.Groups[1].Value -or $port -lt 1 -or $port -gt 65535) {
        throw 'Invalid address or port.'
    }
    if (!($b[0] -eq 10 -or ($b[0] -eq 172 -and $b[1] -ge 16 -and $b[1] -le 31) -or
          ($b[0] -eq 192 -and $b[1] -eq 168) -or [ipaddress]::IsLoopback($ip))) {
        throw 'Use the private Wi-Fi address in VitaShell. Do not forward the FTP port.'
    }
    return ('ftp://{0}:{1}//ux0:/data/dao-physics/' -f $ip, $port)
}

function Invoke-VitaTransfer([string]$File, [string]$Local, [switch]$Upload, [int]$Limit = 65536) {
    # Use the original control host for passive data. Never follow redirects.
    $opts = @('--disable', '--proto', '=ftp', '--noproxy', ([uri]$endpoint).Host,
              '--silent', '--fail', '--connect-timeout', '4',
              '--max-time', '50', '--ftp-skip-pasv-ip', '--disable-epsv', '--ftp-method', 'nocwd')
    if ($Upload) {
        $opts += @('--quote','*MKD /ux0:/data/dao-physics','--upload-file',$Local)
    } else {
        $opts += @('--max-filesize',"$Limit",'--output',$Local)
    }
    & $curlPath @opts --url ($endpoint + $File)
    return $LASTEXITCODE -eq 0
}

function Read-VitaResults([string]$Path, [string]$Expected, [string]$Platform = 'vita', [string]$Preset = 'standard') {
    $info = Get-Item -LiteralPath $Path
    if ($info.Length -lt 100 -or $info.Length -gt 65536) { return }
    $lines = [IO.File]::ReadAllLines($info.FullName)
    $header = 'run_id,pass,platform,box3d_revision,disable_simd,workload,iterations,items_per_iteration,finite,correct,elapsed_us,status'
    if ($lines.Count -ne 19 -or $lines[0] -cne $header) { return }
    $work = @('rays','sweeps','walking','active','sleeping','cloth')
    $counts = @(1024,384,384,120,120,90)
    $items = @(1,1,1,32,32,64)
    switch ($Preset) {
        'queries' { $counts[0] = 4096; $counts[1] = 1536; $counts[2] = 1536 }
        'crowd'   { $items[3] = 128; $items[4] = 128 }
        'cloth'   { $items[5] = 256 }
        'standard' { }
        default { return }
    }
    $revision = ''
    for ($i = 0; $i -lt 18; ++$i) {
        $v = $lines[$i+1].Split(',')
        if ($v.Length -ne 12 -or $v[0] -cne $Expected -or $v[1] -cne [string](1+[Math]::Floor($i/6)) -or
            $v[2] -cne $Platform -or $v[3] -cnotmatch '^([0-9a-f]{40}|unversioned)$' -or
            $v[4] -cnotmatch '^[01]$' -or $v[5] -cne $work[$i%6] -or $v[11] -cnotmatch '^(PASS|FAIL)$') { return }
        if ($i -eq 0) { $revision = $v[3] }
        if ($revision -cne $v[3]) { return }
        foreach ($n in 6..10) { if ($v[$n] -cnotmatch '^[0-9]{1,15}$') { return } }
        $ok = [long]$v[6] -gt 0 -and [long]$v[7] -gt 0 -and [long]$v[10] -gt 0 -and
              $v[8] -ceq $v[6] -and $v[9] -ceq $v[6]
        if ($ok -ne ($v[11] -ceq 'PASS')) { return }
        if ($ok -and ([long]$v[6] -ne $counts[$i%6] -or [long]$v[7] -ne $items[$i%6])) { return }
    }
    $lines | ConvertFrom-Csv
}

if ($Linked) {
    if ($Collect) { throw 'Use -Collect only for the offline test.' }
    . (Join-Path $kitFolder 'Vita-Link.ps1')
    $QueueFolder = Select-PhysicsFolder $QueueFolder
}
if (!$Address) { $Address = Read-Host 'VitaShell FTP address on your Wi-Fi, including the port' }
$endpoint = Get-VitaEndpoint $Address
$curlName = if ($env:OS -eq 'Windows_NT') { 'curl.exe' } else { 'curl' }
$curlPath = (Get-Command $curlName -CommandType Application | Select-Object -First 1).Source
$folder = [IO.Directory]::CreateDirectory($OutputFolder).FullName
$runId = if ($Collect) { $Collect } else { [guid]::NewGuid().ToString('N') }
$tmp = Join-Path ([IO.Path]::GetTempPath()) ('dao-' + [guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($tmp)
try {
    $copy = Join-Path $tmp 'verify.vpk'
    $ticket = Join-Path $tmp 'run.txt'
    $csv = Join-Path $tmp 'results.csv'
    if (!$Collect) {
        if (!$AlreadyInstalled) {
            $item = Get-Item -LiteralPath $Package
            if ($item.Length -lt 4096 -or $item.Length -gt 16777216) { throw 'Unexpected package size.' }
            $hash = (Get-FileHash -LiteralPath $item.FullName -Algorithm SHA256).Hash
            $check = [IO.File]::ReadAllText($item.FullName + '.sha256').Trim()
            if ($hash -ne $check) { throw 'Local package hash mismatch. No file sent.' }
            Write-Host 'Copying the test package to VitaShell and checking it on readback...'
            if (!(Invoke-VitaTransfer 'dao-physics.vpk' $item.FullName -Upload) -or
                !(Invoke-VitaTransfer 'dao-physics.vpk' $copy -Limit $item.Length) -or
                (Get-FileHash -LiteralPath $copy -Algorithm SHA256).Hash -ne $hash) {
                throw 'Package transfer failed. Check VitaShell FTP and the Wi-Fi address before installing.'
            }
        }
        if ($Linked) {
            $pair = New-PhysicsPairing
            [IO.File]::WriteAllText($ticket, $pair, [Text.Encoding]::ASCII)
            if (!(Invoke-VitaTransfer 'link.txt' $ticket -Upload)) { throw 'Could not stage the local pairing.' }
            [IO.File]::Delete($ticket)
        } else {
            [IO.File]::WriteAllText($ticket, $runId, [Text.Encoding]::ASCII)
            if (!(Invoke-VitaTransfer 'run.txt' $ticket -Upload)) { throw 'Could not send the test identifier.' }
        }
        if (!$AlreadyInstalled) {
            Write-Host 'Stop FTP and install ux0:data/dao-physics/dao-physics.vpk in VitaShell.'
        }
        if ($Linked) {
            Write-Host 'Stop FTP. Launch DAO Physics. After the startup checks press Triangle to link.'
            Write-Host 'Leave the app and this window open. Press Cross on the Vita to stop.'
            Start-PhysicsLink ([ipaddress]::Parse(([uri]$endpoint).Host)) $pair $QueueFolder $csv $WaitMinutes
            exit 0
        }
        Write-Host 'Launch DAO Physics once. After all three passes, exit and turn VitaShell FTP back on.'
    }
    Write-Host "Waiting for this test. To resume collection, run the script with -Collect $runId"
    $deadline = [datetime]::UtcNow.AddMinutes($WaitMinutes)
    do {
        if (Invoke-VitaTransfer 'results.csv' $csv) {
            $rows = @(Read-VitaResults $csv $runId)
            if ($rows.Count -eq 18) {
                $out = Join-Path $folder ('vita-' + $runId + '.csv')
                if (![IO.File]::Exists($out)) { [IO.File]::Copy($csv, $out, $false) }
                if ((Get-FileHash -LiteralPath $csv).Hash -ne (Get-FileHash -LiteralPath $out).Hash) {
                    throw 'A different result already exists for this run. Pick a fresh output folder.'
                }
                $rows | Group-Object workload | ForEach-Object {
                    $values = @($_.Group | ForEach-Object {
                        if ([long]$_.iterations -gt 0) { [double]$_.elapsed_us / [double]$_.iterations }
                    } | Sort-Object)
                    $status = if ($_.Group.status -contains 'FAIL') { 'FAIL' } else { 'PASS' }
                    $median = if ($values.Count -eq 3) { '{0:F2} us per iteration' -f $values[1] } else { 'incomplete' }
                    Write-Host ('{0}  {1,-10} {2}' -f $status, $_.Name, $median)
                }
                Write-Host "Saved $out"
                if ($rows.status -contains 'FAIL') { exit 2 }
                exit 0
            }
        }
        Start-Sleep -Seconds 4
    } while ([datetime]::UtcNow -lt $deadline)
    throw 'No matching complete CSV yet. Turn FTP back on and use the printed -Collect option.'
} finally {
    foreach ($file in @($ticket,$csv,$copy)) {
        if ([IO.File]::Exists($file)) { [IO.File]::Delete($file) }
    }
    [IO.Directory]::Delete($tmp)
}
