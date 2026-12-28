# PowerShell 7, Windows x64. Keep the test installation under out/ for inspection.
param(
    [Parameter(Mandatory)][string] $Game,
    [Parameter(Mandatory)][string] $SchemaFile,
    [string] $Archive = "$PSScriptRoot/../out/HP5-Recompiled-0.7.2-Windows-x64.zip"
)
$ErrorActionPreference = 'Stop'
$root = Join-Path (Resolve-Path "$PSScriptRoot/../out").Path ("RL test " + [guid]::NewGuid())
$install = Join-Path $root 'install'
$data = Join-Path $root 'data'
$gamePath = (Resolve-Path -LiteralPath $Game).Path
[IO.Compression.ZipFile]::ExtractToDirectory((Resolve-Path $Archive).Path, $install)
$profilePath = "$install/recomplauncher.json"
if (!(Test-Json -Path $profilePath -SchemaFile $SchemaFile)) { throw 'Schema check failed' }
if ((Get-FileHash $profilePath).Hash -ne (Get-FileHash "$PSScriptRoot/../recomplauncher.json").Hash) {
    throw 'The ZIP has an outdated profile'
}
$manifest = Get-Content $profilePath -Raw | ConvertFrom-Json
$exe = Join-Path $install $manifest.start.program[0]
if ($manifest.prepare.program[0] -ne $manifest.start.program[0]) { throw 'Entry point changed' }

function New-TestProcess {
    $info = [Diagnostics.ProcessStartInfo]::new($exe)
    $info.UseShellExecute = $false
    $info.WorkingDirectory = $install
    $info.Environment['RECOMPLAUNCHER'] = '1'
    $info.Environment['RECOMPLAUNCHER_DATA'] = $data
    $info.Environment['RECOMPLAUNCHER_MODE'] = 'desktop'
    $null = $info.Environment.Remove('RL_SESSION')
    $null = $info.Environment.Remove('RL_ACH_TEST')
    return $info
}

function Invoke-TestSetup([string]$source, [int]$expected, [string]$lastLine) {
    $info = New-TestProcess
    $info.RedirectStandardOutput = $true
    $info.StandardOutputEncoding = [Text.Encoding]::UTF8
    foreach ($arg in $manifest.prepare.args) {
        if (!$source -and $arg.Contains('{input:game}')) { continue }
        $info.ArgumentList.Add($arg.Replace('{input:game}', $source))
    }
    $process = [Diagnostics.Process]::Start($info)
    $last = ''
    while (!$process.StandardOutput.EndOfStream) {
        $last = $process.StandardOutput.ReadLine()
        Write-Host $last
    }
    $process.WaitForExit()
    if ($process.ExitCode -ne $expected -or $last -notlike $lastLine) {
        throw "Setup failed ($($process.ExitCode)) in $root"
    }
}

Invoke-TestSetup $install 20 'wrong-input game *'
Invoke-TestSetup $gamePath 0 'progress 1 Ready'
foreach ($path in $manifest.prepare.done) {
    if (!(Test-Path -LiteralPath $path.Replace('{data}', $data) -PathType Leaf)) { throw "Missing $path" }
}
Invoke-TestSetup '' 0 'progress 1 Already built'

# Supply an earlier unlock only in this fresh test tree. Use a private local
# pipe, never a launcher account or a real player's save.
$null = New-Item -ItemType Directory "$data/saves/achievements" -Force
Set-Content "$data/saves/achievements/45410819.toml" -Encoding ascii -Value @(
    '[unlocked.40]', 'filetime = 134412277457520420'
)
$pipeName = 'hp5-test-' + [guid]::NewGuid()
$server = [IO.Pipes.NamedPipeServerStream]::new($pipeName, 'InOut', 1, 'Byte', 'Asynchronous', 65536, 65536)
$process = $null
try {
    $wait = $server.WaitForConnectionAsync()
    $info = New-TestProcess
    $info.Environment['RL_SESSION'] = $pipeName
    $info.ArgumentList.Add('--play')
    $process = [Diagnostics.Process]::Start($info)
    if (!$wait.Wait(25000)) { throw 'SDK did not connect' }
    $reader = [IO.StreamReader]::new($server)
    $events = foreach ($i in 1..3) {
        $line = $reader.ReadLineAsync()
        if (!$line.Wait(5000) -or !$line.Result) { throw 'No message from the game' }
        $line.Result | ConvertFrom-Json
    }
    $list = ($events | Where-Object t -eq native_list).achievements
    $unlock = $events | Where-Object t -eq native
    if ($events[0].console -ne 'x360' -or $list.Count -ne 41 -or
        ($list | Measure-Object gamerscore -Sum).Sum -ne 1000 -or
        $unlock.id -ne 40 -or !$unlock.earlier) { throw 'Incorrect Xbox achievement state' }
    Write-Host "Verified 41 achievements, 1000 G and an earlier unlock in $root"
} finally {
    $server.Dispose()
    if ($process -and !$process.HasExited) {
        $child = Get-Process -Name hp5 -ErrorAction SilentlyContinue |
            Where-Object { $_.Path -eq "$data\game\hp5.exe" }
        if ($child) { $null = $child.CloseMainWindow() }
        if (!$process.WaitForExit(30000)) {
            $process.Kill($true)
            throw 'Test game did not shut down'
        }
    }
}
if ($process.ExitCode) { throw "Play exited with $($process.ExitCode)" }
