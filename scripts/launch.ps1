[CmdletBinding(DefaultParameterSetName='Profile')]
param(
    [Parameter(Mandatory,ParameterSetName='Profile')][string]$Profile,
    [Parameter(Mandatory,ParameterSetName='Plan')][string]$PlanFile,
    [switch]$Execute
)
$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
if ($PSCmdlet.ParameterSetName -eq 'Profile') {
    $exe = Join-Path $project 'dist/devrelay.exe'
    if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) { throw 'Build the Blood CLI first.' }
    $raw = & $exe plan $Profile
    if ($LASTEXITCODE -ne 0) { throw 'Blood planner failed.' }
    $plan = ($raw -join "`n") | ConvertFrom-Json
} else {
    $plan = Get-Content -LiteralPath $PlanFile -Raw | ConvertFrom-Json
}
if ([string]::IsNullOrWhiteSpace($plan.workspace) -or @($plan.actions).Count -lt 1 -or @($plan.actions).Count -gt 3) { throw 'Invalid plan.' }
$seen = @{}
$validated = foreach ($action in $plan.actions) {
    $kind = [string]$action.kind
    if ($kind -cnotin @('editor','terminal','explorer') -or $seen.ContainsKey($kind)) { throw "Unknown or duplicate action: $kind" }
    $seen[$kind] = $true
    $path = [string]$action.path
    if ($path -notmatch '^[A-Za-z]:\\' -or $path.Contains('"') -or $path -match '[\x00-\x1f]') { throw 'Only normal absolute local Windows directory paths are accepted.' }
    if (-not (Test-Path -LiteralPath $path -PathType Container)) { throw "Workspace directory does not exist: $path" }
    $actual = (Resolve-Path -LiteralPath $path).Path
    [pscustomobject]@{ Kind = $kind; Path = $actual }
}
$validated | Format-Table -AutoSize
if (-not $Execute) { Write-Host 'Preview only. Pass -Execute to open these apps.'; return }
foreach ($action in $validated) {
    switch ($action.Kind) {
        editor {
            $candidates = @("$env:LOCALAPPDATA\Programs\Microsoft VS Code\Code.exe", "$env:ProgramFiles\Microsoft VS Code\Code.exe")
            $code = $candidates | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
            if (-not $code) { Write-Warning 'VS Code not found; skipping editor.'; continue }
            Start-Process -FilePath $code -ArgumentList ('"' + $action.Path.TrimEnd('\') + '\."') -WorkingDirectory $action.Path
        }
        terminal {
            Start-Process -FilePath "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" -NoNewWindow:$false -WorkingDirectory $action.Path
        }
        explorer {
            Start-Process -FilePath "$env:SystemRoot\explorer.exe" -ArgumentList ('"' + $action.Path.TrimEnd('\') + '\."')
        }
    }
}
