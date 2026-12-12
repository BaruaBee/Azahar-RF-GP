param([string]$Remote = 'https://github.com/rfandango/azahar-rf.git')
$ErrorActionPreference = 'Stop'
$baseline = Get-Content -Raw (Join-Path $PSScriptRoot 'baseline.json') | ConvertFrom-Json
$line = git ls-remote --exit-code $Remote refs/heads/experimental
if ($LASTEXITCODE -ne 0) { throw 'Cannot query RF experimental' }
$sha = ($line -split '\s+')[0]
if ($sha -notmatch '^[a-f0-9]{40}$') { throw 'Unexpected Git response' }
if ($sha -eq $baseline.rf) {
    Write-Output "RF experimental is at the recorded base ($sha)."
} else {
    Write-Output "Review RF changes before merging."
    Write-Output "https://github.com/rfandango/azahar-rf/compare/$($baseline.rf)...$sha"
}
