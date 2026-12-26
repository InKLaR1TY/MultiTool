param(
    [Parameter(Mandatory)][string]$Target,
    [string]$Packs,
    [string[]]$Names = @('pdfium', 'qpdf', '7zip-extra', 'imagemagick', 'resvg')
)
$ErrorActionPreference = 'Stop'
if (!$Packs) {
    $folder = Split-Path $PSScriptRoot
    while ($folder -and !(Test-Path -LiteralPath (Join-Path $folder '.engines'))) { $folder = Split-Path $folder }
    if (!$folder) { 'No engine packs found'; return }
    $Packs = Join-Path $folder '.engines'
}
$manifest = [IO.File]::ReadAllText((Join-Path (Split-Path $PSScriptRoot) 'assets\engines.json')) | ConvertFrom-Json
$known = if ($manifest.engines) { $manifest.engines } else { $manifest }
foreach ($name in $Names) {
    $info = $known | Where-Object id -eq $name
    $source = Join-Path $Packs $name
    if (!$info -or !(Test-Path -LiteralPath (Join-Path $source $info.file))) { "Skipped: $name"; continue }
    $version = $info.version -replace '[^A-Za-z0-9._-]', '_'
    $place = Join-Path $Target "engines\$name\$version"
    if (Test-Path -LiteralPath (Join-Path $place $info.file)) { continue }
    $ready = $place
    $place = "$ready.part"
    foreach ($old in $place, $ready) { if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Recurse -Force } }
    New-Item -ItemType Directory -Force $place | Out-Null
    $extra = 'compare.exe', 'composite.exe', 'conjure.exe', 'identify.exe', 'mogrify.exe', 'montage.exe', 'stream.exe',
        'ChangeLog.md', 'fix-qdf.exe', 'zlib-flate.exe'
    foreach ($file in Get-ChildItem -LiteralPath $source -Recurse -File) {
        $relative = $file.FullName.Substring($source.Length + 1)
        if ($file.Name -in $extra -or $relative -match '(^|\\)(Far|arm64|include|cmake|pkgconfig)\\' -or $file.Extension -eq '.lib') { continue }
        $copy = Join-Path $place $relative
        New-Item -ItemType Directory -Force (Split-Path $copy) | Out-Null
        Copy-Item -LiteralPath $file.FullName -Destination $copy -Force
    }
    Move-Item -LiteralPath $place -Destination $ready
}
