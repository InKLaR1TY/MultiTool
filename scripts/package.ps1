param(
    [string]$Output,
    [switch]$Light
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$source = Join-Path $root 'build\Release\bin'
if (!$Output) { $Output = Join-Path $root 'build\package' }
$version = [regex]::Match([IO.File]::ReadAllText((Join-Path $root 'CMakeLists.txt')), 'VERSION (\d+\.\d+\.\d+)').Groups[1].Value
$stage = Join-Path $Output 'files'
if (Test-Path -LiteralPath $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
New-Item -ItemType Directory -Force (Join-Path $stage 'setup') | Out-Null
$modules = [IO.File]::ReadAllText((Join-Path $root 'assets\modules.json')) | ConvertFrom-Json
$names = @($modules.files)
foreach ($group in $modules.groups) {
    $names += $group.files
    foreach ($item in $group.items) { if ($item -isnot [string]) { $names += $item.files } }
}
foreach ($name in $names | Where-Object { $_ } | Sort-Object -Unique) {
    $from = Join-Path $source $name
    if (!(Test-Path -LiteralPath $from)) { throw "Not built: $name" }
    $to = Join-Path $stage $name
    New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
    Copy-Item -LiteralPath $from -Destination $to -Recurse -Force
}
$setup = Join-Path $source 'mt-setup.exe'
Copy-Item -LiteralPath $setup -Destination (Join-Path $stage 'setup\mt-setup.exe')
function New-Setup([string]$Name) {
    $file = Join-Path $Output $Name
    $process = Start-Process -FilePath $setup -ArgumentList '--pack', "`"$stage`"", '--output', "`"$file`"" -Wait -PassThru -WindowStyle Hidden
    if ($process.ExitCode) { throw "Packing failed: $Name" }
    Get-Item -LiteralPath $file | Select-Object Name, Length
}
New-Setup "MultiTool-$version-light-setup.exe"
if (!$Light) {
    & (Join-Path $PSScriptRoot 'engine-packs.ps1') -Target $stage
    foreach ($name in $modules.groups.items.engines | Where-Object { $_ -and $_ -ne 'ffmpeg' } | Sort-Object -Unique) {
        if (!(Test-Path -LiteralPath (Join-Path $stage "engines\$name"))) { throw "No engine pack: $name" }
    }
    New-Setup "MultiTool-$version-setup.exe"
}
