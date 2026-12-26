param(
    [ValidateSet('Release', 'Debug')]
    [string]$Config = 'Release',
    [switch]$Test,
    [string]$Target
)

$ErrorActionPreference = 'Stop'

function Invoke-BuildTool {
    param([string]$Executable, [string[]]$Arguments)
    & $Executable @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$([IO.Path]::GetFileName($Executable)) $($Arguments -join ' ') exited with code $LASTEXITCODE. Код завершения: $LASTEXITCODE."
    }
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere -PathType Leaf)) {
    throw 'vswhere.exe was not found. Не найден vswhere.exe.'
}
$installation = & $vswhere -latest -products '*' -version '[17.0,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.CMake.Project -property installationPath
if ($LASTEXITCODE -ne 0 -or -not $installation) {
    throw 'Visual Studio 2022 with MSVC and CMake was not found. Не найдена Visual Studio 2022 с MSVC и CMake.'
}

$toolDirectory = Join-Path $installation 'Common7\IDE\CommonExtensions\Microsoft\CMake'
$cmake = Join-Path $toolDirectory 'CMake\bin\cmake.exe'
$ctest = Join-Path $toolDirectory 'CMake\bin\ctest.exe'
$ninja = Join-Path $toolDirectory 'Ninja\ninja.exe'
$vcvars = Join-Path $installation 'VC\Auxiliary\Build\vcvars64.bat'
foreach ($tool in @($cmake, $ctest, $ninja, $vcvars)) {
    if (-not (Test-Path -LiteralPath $tool -PathType Leaf)) {
        throw "Missing build tool / Не найден инструмент сборки: $tool"
    }
}

$env:Path = (Split-Path -Parent $vswhere) + ';' + $env:Path
$env:VSLANG = '1033'
try {
    [Console]::InputEncoding = [Text.Encoding]::GetEncoding([Globalization.CultureInfo]::InstalledUICulture.TextInfo.OEMCodePage)
    [Console]::OutputEncoding = [Console]::InputEncoding
} catch [IO.IOException] {
}
$readToolchain = @'
$names = 'Path', 'INCLUDE', 'LIB', 'LIBPATH'
$values = foreach ($name in $names) {
    @{ name = $name; value = [Environment]::GetEnvironmentVariable($name) }
}
[Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes((ConvertTo-Json -InputObject @($values) -Compress)))
'@
$encodedCommand = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($readToolchain))
$compilerEnvironment = & $env:ComSpec /d /c ('call "{0}" >nul && powershell.exe -NoProfile -NonInteractive -EncodedCommand {1}' -f $vcvars, $encodedCommand)
if ($LASTEXITCODE -ne 0 -or -not $compilerEnvironment) {
    throw 'MSVC x64 setup failed. Не удалось настроить MSVC x64.'
}
$toolchainJson = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($compilerEnvironment))
foreach ($entry in (ConvertFrom-Json $toolchainJson)) {
    [Environment]::SetEnvironmentVariable($entry.name, $entry.value, 'Process')
}

Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
try {
    $npm = Get-Command npm.cmd -CommandType Application -ErrorAction SilentlyContinue
    if ($npm -and (Test-Path -LiteralPath 'studio-ui/node_modules/.bin/vite.cmd')) {
        foreach ($page in @{ folder = 'studio-ui'; target = 'mt-studio' }, @{ folder = 'tools-ui'; target = 'mt-tools' }) {
            if ($Target -and $Target -ne $page.target -and !$Test) { continue }
            Invoke-BuildTool $npm.Source @('--prefix', $page.folder, 'run', 'build')
            if ($Test) {
                Invoke-BuildTool $npm.Source @('--prefix', $page.folder, 'test')
            }
        }
    }
    Invoke-BuildTool $cmake @('--preset', $Config, "-DCMAKE_MAKE_PROGRAM:FILEPATH=$ninja")
    $buildArguments = @('--build', '--preset', $Config)
    if ($Target) {
        $buildArguments += @('--target', $Target)
        if ($Test) {
            $buildArguments += 'mt_test_suite'
        }
    }
    Invoke-BuildTool $cmake $buildArguments
    if ($Test) {
        Invoke-BuildTool $ctest @('--preset', $Config)
    }
} finally {
    Pop-Location
}

