param(
    [Parameter(Mandatory)][string]$EnvFile,
    [switch]$Generate
)

$workerToken = $env:GRPC_WORKER_TOKEN
if (!$workerToken -and (Test-Path -LiteralPath $EnvFile)) {
    foreach ($line in Get-Content -LiteralPath $EnvFile) {
        if ($line -match '^\s*GRPC_WORKER_TOKEN\s*=\s*(.*?)\s*$') {
            $workerToken = $Matches[1].Trim('"').Trim("'")
        }
    }
}
if (!$workerToken -and $Generate) {
    $bytes = [byte[]]::new(32)
    $random = [Security.Cryptography.RandomNumberGenerator]::Create()
    try { $random.GetBytes($bytes) } finally { $random.Dispose() }
    $workerToken = [BitConverter]::ToString($bytes).Replace('-', '').ToLowerInvariant()
    Add-Content -LiteralPath $EnvFile -Value "`nGRPC_WORKER_TOKEN=$workerToken"
}
if ($workerToken -notmatch '^[a-fA-F0-9]{64}$') {
    throw 'GRPC_WORKER_TOKEN is missing or invalid. Run ./scripts/setup-dev.ps1 or provide a 64-hex secret.'
}
$env:GRPC_WORKER_TOKEN = $workerToken
