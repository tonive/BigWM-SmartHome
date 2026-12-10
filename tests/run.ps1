[CmdletBinding()]
param(
    [string]$SdkRoot = (Join-Path $PSScriptRoot '../../one-os_dev-skill'),
    [string]$Compiler = 'gcc'
)

$ErrorActionPreference = 'Stop'
$project = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$sdk = (Resolve-Path -LiteralPath $SdkRoot).Path
$cc = (Get-Command $Compiler -CommandType Application).Source
$output = Join-Path $project '.local/host-tests'
New-Item -ItemType Directory -Force -Path $output | Out-Null

$checks = [ordered]@{
    check_model = @('app/ha.c')
    check_app_control = @('app/ha.c', 'app/live.c', 'app/pair.c', 'app/vendor/monocypher/monocypher.c')
    check_live_app = @('app/ha.c')
}
$flags = @('-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-attributes', '-fno-builtin', '-Iapp', "-I$sdk/sdk/include")

Push-Location -LiteralPath $project
try {
    foreach ($name in $checks.Keys) {
        $binary = Join-Path $output "$name.exe"
        $sources = $checks[$name]
        & $cc @flags "tests/$name.c" @sources -o $binary
        if ($LASTEXITCODE -ne 0) { throw "Compilation failed for $name" }
        & $binary
        if ($LASTEXITCODE -ne 0) { throw "Assertions failed for $name" }
        Write-Output "$name passed"
    }
} finally {
    Pop-Location
}
