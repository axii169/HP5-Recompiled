# Run from a PowerShell 7 session with the x64 MSVC environment.
# Only the files named below enter the ZIP, never a previous installation.
param([string] $SchemaFile)
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    $profilePath = Join-Path $PSScriptRoot 'recomplauncher.json'
    if ($SchemaFile -and !(Test-Json -Path $profilePath -SchemaFile $SchemaFile)) {
        throw 'Invalid RecompLauncher profile'
    }
    $sdk = 'inputs/RecompAchievements'
    $pin = '493eca89f4951a6055008bcdba83e00ed39aeae5'
    if (!(Test-Path "$sdk/.git") -or (git -C $sdk rev-parse HEAD) -ne $pin) {
        throw "Check out RecompAchievements at $pin in $sdk"
    }
    $dirty = git -C $sdk status --porcelain --untracked-files=all --ignored -- sdk LICENSE README.md
    if ($LASTEXITCODE -or $dirty) { throw 'Use an unmodified SDK checkout' }
    if (!(Test-Path inputs/rexui.dll -PathType Leaf)) { throw 'Build the patched rexui.dll as described in BUILD.md' }
    $work = Join-Path $PSScriptRoot 'out/portable'
    if (Test-Path $work) { throw 'Move the previous out/portable build aside before packaging.' }
    & .\build.cmd portable
    if ($LASTEXITCODE) { throw 'Portable build failed' }
    $version = [regex]::Match((Get-Content CMakeLists.txt -Raw),'project\(hp5 VERSION (\d+\.\d+\.\d+) ').Groups[1].Value
    if (!$version) { throw 'No HP5 version found' }
    $zip = Join-Path $PSScriptRoot "out/HP5-Recompiled-$version-Windows-x64.zip"
    $files = [ordered]@{
        'recomplauncher.json' = $profilePath
        'HP5.Recompiled.exe' = "$work/HP5.Recompiled.exe"
        'hp5-build.hp5' = "$work/hp5-build.hp5"
        'licenses/ReXGlue.txt' = 'renderer/ReXGlue-LICENSE.txt'
        'licenses/RecompAchievements.txt' = "$sdk/LICENSE"
        'licenses/cJSON.txt' = "$sdk/sdk/third_party/cjson/LICENSE"
        'licenses/rcheevos.txt' = "$sdk/sdk/third_party/rcheevos/LICENSE"
    }
    $archive = [IO.Compression.ZipFile]::Open("$zip.partial", 'Create')
    try {
        foreach ($entry in $files.GetEnumerator()) {
            $file = (Resolve-Path -LiteralPath $entry.Value).Path
            $null = [IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                $archive, $file, $entry.Key, [IO.Compression.CompressionLevel]::NoCompression)
        }
    } finally {
        $archive.Dispose()
    }
    [IO.File]::Move("$zip.partial", $zip, $true)
    Get-FileHash $zip -Algorithm SHA256
} finally {
    Pop-Location
}
