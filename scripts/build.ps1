# Checks, tests and builds dist/DevRelay.exe. With -Package it also makes the zip people download.
param([switch]$Package)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location -LiteralPath $root
if (-not (Get-Command blood -ErrorAction SilentlyContinue)) { throw 'Install Blood 0.0.26 and put it on PATH.' }
if (-not (Get-Command clang -ErrorAction SilentlyContinue)) {
    $llvm = Join-Path $env:ProgramFiles 'LLVM\bin'
    if (-not (Test-Path -LiteralPath (Join-Path $llvm 'clang.exe'))) { throw 'Install LLVM/Clang.' }
    $env:Path = "$llvm;$env:Path"
}
function Invoke-Blood([string[]]$Arguments) {
    & blood @Arguments
    if ($LASTEXITCODE -ne 0) { throw "Blood failed: $($Arguments -join ' ')" }
}
$version = [regex]::Match((Get-Content -Raw package.blood), 'version: "([^"]+)"').Groups[1].Value
if ((Get-Content -Raw src\native\relay.h) -notmatch "DEVRELAY_VERSION `"$([regex]::Escape($version))`"") { throw 'relay.h and package.blood have different versions.' }
Invoke-Blood @('check')
Invoke-Blood @('test')
New-Item -ItemType Directory -Force -Path dist | Out-Null
$exe = Join-Path $root 'dist\DevRelay.exe'
Invoke-Blood @('build', 'devrelay.main', '--release', '-o', 'dist/DevRelay.exe')
& (Join-Path $PSScriptRoot 'embed-icon.ps1') -Exe $exe -Icon (Join-Path $root 'assets\devrelay.ico')

# The integration test writes only to its own folder.
$testHome = Join-Path $root 'dist\integration-test'
New-Item -ItemType Directory -Force -Path $testHome | Out-Null
$previous = $env:DEVRELAY_HOME
try {
    $env:DEVRELAY_HOME = $testHome
    $result = (& $exe --self-test | Out-String).Trim()
    if ($result -ne 'Windows integration self-test: 0') { throw "Integration test failed: $result" }
    Write-Host $result
    $plan = & $exe plan (Join-Path $root 'examples\workspace.json') | Out-String | ConvertFrom-Json
    if (@($plan.actions).Count -ne 3) { throw 'The plan command gave a wrong answer.' }
} finally { $env:DEVRELAY_HOME = $previous }
Write-Host "Built $exe"

if ($Package) {
    $stage = Join-Path $root "dist\DevRelay-$version-windows-x64"
    New-Item -ItemType Directory -Force -Path $stage | Out-Null
    # Blood's runtime needs vcruntime140.dll. Microsoft allows shipping it beside a program.
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = & $vswhere -latest -products * -property installationPath
    $runtime = Get-ChildItem -Path (Join-Path $vs 'VC\Redist\MSVC\*\x64\*.CRT\vcruntime140.dll') | Select-Object -Last 1
    if (-not $runtime) { throw 'vcruntime140.dll was not found in the Visual Studio redistributables.' }
    Copy-Item -LiteralPath $exe, $runtime.FullName, (Join-Path $root 'LICENSE'), (Join-Path $root 'README.md') -Destination $stage -Force
    $zip = "$stage.zip"
    Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip -Force
    Write-Host "Packaged $zip"
    Write-Host "SHA256 $((Get-FileHash -LiteralPath $zip).Hash)"
}
