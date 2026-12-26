param(
    [string]$Output,
    [string[]]$Names = @('pdfium', 'qpdf', '7zip-extra', 'imagemagick', 'resvg')
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$root = Split-Path $PSScriptRoot
if (!$Output) { $Output = Join-Path $root '.engines' }
$packages = Join-Path $Output 'packages'
New-Item -ItemType Directory -Force $packages | Out-Null
$known = ([IO.File]::ReadAllText((Join-Path $root 'assets\engines.json')) | ConvertFrom-Json).engines

function Get-Package($Info) {
    $file = Join-Path $packages ([Uri]$Info.url).Segments[-1]
    if (Test-Path -LiteralPath $file) {
        if ((Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -eq $Info.sha256) { return $file }
        Remove-Item -LiteralPath $file -Force
    }
    Write-Host "Downloading / Скачивание: $($Info.name) $($Info.version)"
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    Invoke-WebRequest -Uri $Info.url -OutFile "$file.part" -UseBasicParsing
    if ((Get-FileHash -LiteralPath "$file.part" -Algorithm SHA256).Hash -ne $Info.sha256) {
        Remove-Item -LiteralPath "$file.part" -Force
        throw "Wrong checksum / Неверная контрольная сумма: $($Info.name)"
    }
    Move-Item -LiteralPath "$file.part" -Destination $file
    $file
}

foreach ($name in $Names) {
    $info = $known | Where-Object id -eq $name
    if (!$info) { throw "Unknown engine / Неизвестный модуль: $name" }
    $folder = Join-Path $Output $name
    if (Test-Path -LiteralPath (Join-Path $folder $info.file)) { "Ready / Готово: $name"; continue }
    $package = Get-Package $info
    if (Test-Path -LiteralPath $folder) { Remove-Item -LiteralPath $folder -Recurse -Force }
    New-Item -ItemType Directory -Force $folder | Out-Null
    switch ($info.archive) {
        'zip' { Expand-Archive -LiteralPath $package -DestinationPath $folder }
        'tgz' { & "$env:SystemRoot\System32\tar.exe" -xf $package -C $folder }
        '7z' {
            $unpacker = Get-Package ($known | Where-Object id -eq '7zr')
            & $unpacker x $package "-o$folder" -y | Out-Null
        }
        default { throw "Unsupported archive / Неподдерживаемый архив: $($info.archive)" }
    }
    if (!(Test-Path -LiteralPath (Join-Path $folder $info.file))) { throw "Extraction failed / Не удалось распаковать: $name" }
    "Ready / Готово: $name"
}
