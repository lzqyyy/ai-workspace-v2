[CmdletBinding()]
param(
    [switch]$Docker,
    [switch]$KeepUp
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$root = Split-Path -Parent $PSScriptRoot
$envFile = Join-Path $root '.env'
$composeFile = Join-Path $root 'deploy\docker-compose.yml'
$projectName = if ($env:WORKSPACE_SPECIALTY_TEST_PROJECT) {
    $env:WORKSPACE_SPECIALTY_TEST_PROJECT
} else {
    'aiworkspace-specialty-' + [guid]::NewGuid().ToString('N').Substring(0, 10)
}
$clientName = "$projectName-client"
$coreBName = "$projectName-core-b"
$proxyName = "$projectName-proxy"
$trustedCoreName = "$projectName-core-trusted"
$coreBEnvFile = Join-Path ([IO.Path]::GetTempPath()) "$projectName-core-b.env"
$trustedCoreEnvFile = Join-Path ([IO.Path]::GetTempPath()) "$projectName-core-trusted.env"
$createdContainers = [System.Collections.Generic.List[string]]::new()
$previous = @{}

if (!$Docker) {
    throw 'Run this suite with -Docker. It requires an isolated Compose stack and container network.'
}
if (!(Get-Command docker -ErrorAction SilentlyContinue)) {
    throw 'Docker CLI not found.'
}

function Save-Environment([string]$Name) {
    $previous[$Name] = [Environment]::GetEnvironmentVariable($Name, 'Process')
}

function Restore-Environment([string]$Name) {
    if (!$previous.ContainsKey($Name) -or $null -eq $previous[$Name]) {
        Remove-Item "Env:$Name" -ErrorAction SilentlyContinue
    } else {
        Set-Item "Env:$Name" $previous[$Name]
    }
}

function Invoke-Docker([string[]]$Arguments, [string]$Failure) {
    & docker @Arguments
    if ($LASTEXITCODE -ne 0) { throw $Failure }
}

function Invoke-Compose([string[]]$Arguments) {
    & docker @script:composeArgs @Arguments
    if ($LASTEXITCODE -ne 0) { throw "docker compose failed: $($Arguments -join ' ')" }
}

function Get-ComposeContainer([string]$Service) {
    $id = (& docker ps -a --filter "label=com.docker.compose.project=$projectName" --filter "label=com.docker.compose.service=$Service" --filter 'label=com.docker.compose.container-number=1' --format '{{.ID}}' 2>$null | Out-String).Trim()
    if ($LASTEXITCODE -ne 0) { throw "docker ps failed for service: $Service" }
    if (!$id) { throw "Compose service has no container: $Service" }
    return $id
}

function Wait-CoreHealth([string]$Container) {
    for ($i = 0; $i -lt 120; $i++) {
        $state = (& docker inspect --format '{{if .State.Health}}{{.State.Health.Status}}{{else}}{{.State.Status}}{{end}}' $Container 2>$null | Out-String).Trim()
        if ($state -eq 'healthy') { return }
        if ($state -in @('unhealthy', 'exited', 'dead')) { break }
        if ($state -eq 'running') {
            & docker exec $Container curl -fsS 'http://127.0.0.1:8080/api/v1/health' *> $null
            if ($LASTEXITCODE -eq 0) { return }
        }
        Start-Sleep -Seconds 1
    }
    throw "Core did not become healthy: $Container ($state)"
}

function New-RandomHex([int]$Bytes) {
    $buffer = [byte[]]::new($Bytes)
    $random = [Security.Cryptography.RandomNumberGenerator]::Create()
    try { $random.GetBytes($buffer) } finally { $random.Dispose() }
    return [BitConverter]::ToString($buffer).Replace('-', '').ToLowerInvariant()
}

function Get-NetworkName {
    $network = (& docker network ls --filter "label=com.docker.compose.project=$projectName" --filter 'label=com.docker.compose.network=internal' --format '{{.Name}}' | Out-String).Trim()
    if ($LASTEXITCODE -ne 0) { throw 'docker network ls failed' }
    if (!$network) { throw 'Compose internal network was not found' }
    return $network
}

function Get-ContainerIp([string]$Container) {
    $ip = (& docker inspect --format '{{range .NetworkSettings.Networks}}{{.IPAddress}}{{end}}' $Container | Out-String).Trim()
    if ($LASTEXITCODE -ne 0 -or !$ip) { throw "Container network address could not be resolved: $Container" }
    return $ip
}
function Invoke-ProjectSql([string]$Sql) {
    $Sql | & docker @script:composeArgs exec -T postgres sh -lc 'psql -U "$POSTGRES_USER" -d "$POSTGRES_DB" -v ON_ERROR_STOP=1' | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'Specialty fixture SQL failed' }
}

function Reset-RateLimits {
    Invoke-ProjectSql 'DELETE FROM request_rate_limits;'
}

function Invoke-ClientPython([string]$Command, [hashtable]$Environment = @{}) {
    $arguments = @('exec')
    $baseUrl = "http://${proxyIp}:8080"
    foreach ($value in @(
        "BASE_URL=$baseUrl",
        'GRPC_ADDR=core:50051',
        ('GRPC_WORKER_TOKEN=' + $env:GRPC_WORKER_TOKEN),
        'PYTHONPATH=/tmp:/src/tests',
        'PYTHONDONTWRITEBYTECODE=1',
        'PYTHONPYCACHEPREFIX=/tmp/pycache',
        'WORKSPACE_E2E_WAIT_LOGIN_QUOTA=1',
        'NO_PROXY=core,postgres,localhost,127.0.0.1,host.docker.internal',
        'no_proxy=core,postgres,localhost,127.0.0.1,host.docker.internal'
    )) {
        $arguments += @('-e', $value)
    }
    foreach ($entry in $Environment.GetEnumerator()) {
        $arguments += @('-e', "$($entry.Key)=$($entry.Value)")
    }
    $arguments += @($clientName, 'sh', '-lc', $Command)
    & docker @arguments
    if ($LASTEXITCODE -ne 0) { throw "Specialty Python command failed: $Command" }
}

function Run-Case([string]$Name, [string]$Command, [hashtable]$Environment = @{}) {
    Write-Host "--- specialty: $Name ---"
    Reset-RateLimits
    Invoke-ClientPython $Command $Environment
    Write-Host "$Name`: PASS"
}

function New-CoreContainer([string]$Name, [string]$EnvironmentFile) {
    $image = (& docker inspect --format '{{.Config.Image}}' (Get-ComposeContainer 'core') | Out-String).Trim()
    if (!$image) { throw 'Core image could not be resolved' }
    $arguments = @(
        'run', '-d', '--name', $Name, '--network', $network,
        '--env-file', $EnvironmentFile,
        '--read-only', '--tmpfs', '/tmp',
        '--tmpfs', '/app/uploads:uid=10001,gid=10001,mode=0770',
        $image
    )
    Invoke-Docker $arguments 'Failed to start an isolated Core instance'
    $createdContainers.Add($Name)
    Wait-CoreHealth $Name
}

function Write-CoreEnvironment([string]$Path, [string]$TrustedProxy = $null) {
    $envJson = (& docker inspect --format '{{json .Config.Env}}' (Get-ComposeContainer 'core') | Out-String).Trim()
    if ($LASTEXITCODE -ne 0 -or !$envJson) { throw 'Failed to inspect Core environment' }
    $entries = @($envJson | ConvertFrom-Json)
    if ($PSBoundParameters.ContainsKey('TrustedProxy')) {
        $entries = @($entries | Where-Object { $_ -notmatch '^TRUSTED_LOGIN_PROXIES=' })
        if ($TrustedProxy) { $entries += "TRUSTED_LOGIN_PROXIES=$TrustedProxy" }
    }
    $entries | Set-Content -LiteralPath $Path -Encoding utf8
}

function Show-Diagnostics {
    Write-Host '--- specialty docker diagnostics ---'
    & docker ps -a --filter "label=com.docker.compose.project=$projectName"
    $services = @($clientName, (Get-ComposeContainer 'postgres'), (Get-ComposeContainer 'core')) + $createdContainers
    foreach ($name in $services) {
        if (!$name) { continue }
        Write-Host "--- logs: $name ---"
        & docker logs --timestamps --tail 200 $name 2>&1
    }
}

if (!(Test-Path -LiteralPath $envFile)) {
    Copy-Item -LiteralPath (Join-Path $root '.env.example') -Destination $envFile
}
& (Join-Path $PSScriptRoot 'worker-token.ps1') -EnvFile $envFile -Generate

$script:composeArgs = @(
    'compose', '-p', $projectName,
    '--env-file', $envFile,
    '-f', $composeFile
)
$bootstrapKey = New-RandomHex 32
$network = $null

foreach ($name in @('HTTP_HOST_PORT', 'TRUSTED_LOGIN_PROXIES', 'ACCOUNT_BOOTSTRAP_KEY', 'REVIEW_REMINDER_AGE_SECONDS')) {
    Save-Environment $name
}
$env:HTTP_HOST_PORT = '0'
$env:TRUSTED_LOGIN_PROXIES = ''
$env:ACCOUNT_BOOTSTRAP_KEY = $bootstrapKey
$env:REVIEW_REMINDER_AGE_SECONDS = '0'

Push-Location $root
try {
    New-Item -ItemType Directory -Force -Path ([IO.Path]::GetTempPath()) | Out-Null
    Invoke-Compose @('down', '-v', '--remove-orphans')
    Invoke-Compose @('config', '-q')
    Invoke-Compose @('up', '-d', 'postgres')
    $network = Get-NetworkName

    Invoke-Docker @(
        'run', '-d', '--name', $clientName, '--network', $network,
        '-v', "${root}:/src:ro", '-w', '/src', '-e', 'PYTHONDONTWRITEBYTECODE=1',
        'python:3.12-slim', 'sleep', 'infinity'
    ) 'Failed to start the specialty test client'
    $createdContainers.Add($clientName)

    Invoke-Docker @(
        'run', '-d', '--name', $proxyName, '--network', $network,
        '--read-only', '--tmpfs', '/tmp',
        '-v', "${root}:/src:ro", '-w', '/src', '-e', 'PYTHONDONTWRITEBYTECODE=1',
        '-e', 'BASE_PORT=8080', '-e', 'BASE_TARGET=core:8080',
        '-e', 'ALT_PORT=8081', '-e', "ALT_TARGET=${coreBName}:8080",
        'python:3.12-slim', 'python', 'tests/specialty_proxy.py'
    ) 'Failed to start the specialty Core proxy'
    $createdContainers.Add($proxyName)
    $proxyIp = Get-ContainerIp $proxyName
    $env:TRUSTED_LOGIN_PROXIES = $proxyIp

    Invoke-Docker @(
        'exec', $clientName, 'sh', '-lc',
        'python -m pip install --disable-pip-version-check --no-cache-dir --retries 5 --timeout 30 --quiet grpcio-tools==1.86.0 && python -m grpc_tools.protoc -I proto --python_out=/tmp --grpc_python_out=/tmp proto/workspace.proto'
    ) 'Failed to prepare Python gRPC test stubs'

    Invoke-Compose @('up', '-d', '--build', 'core')
    Wait-CoreHealth (Get-ComposeContainer 'core')
    $clientIp = (& docker inspect --format '{{range .NetworkSettings.Networks}}{{.IPAddress}}{{end}}' $clientName | Out-String).Trim()
    if (!$clientIp) { throw 'Specialty client network address could not be resolved' }

    Write-Host '--- specialty: Python syntax ---'
    Invoke-ClientPython 'python -m py_compile tests/room_chat.py tests/room_roles.py tests/web_account_invitations.py tests/request_limits.py tests/login_proxy.py tests/room_agent_tools.py tests/room_plugins.py tests/document_review.py tests/event_notifications_guard.py tests/specialty_proxy.py'

    Run-Case 'event notification guard' 'python tests/event_notifications_guard.py'
    Run-Case 'web account invitations' 'python tests/web_account_invitations.py' @{ ACCOUNT_BOOTSTRAP_KEY = $bootstrapKey }
    Run-Case 'room roles' 'python tests/room_roles.py'
    Run-Case 'room chat' 'python tests/room_chat.py'
    Run-Case 'document review' 'python tests/document_review.py'
    Run-Case 'room plugins' 'python tests/room_plugins.py'
    Run-Case 'room agent tools' 'python tests/room_agent_tools.py'

    Write-CoreEnvironment $coreBEnvFile
    New-CoreContainer $coreBName $coreBEnvFile
    $coreBUrl = "http://${proxyIp}:8081"
    Run-Case 'request limits' 'python tests/request_limits.py' @{ WORKSPACE_SSE_BASE_URL = $coreBUrl; WORKSPACE_LOGIN_FORWARDED_FOR = '192.0.2.10'; WORKSPACE_E2E_WAIT_LOGIN_QUOTA = '0' }

    $coreContainer = Get-ComposeContainer 'core'
    $directCoreUrl = "http://$(Get-ContainerIp $coreContainer):8080"
    Run-Case 'login proxy direct' 'python tests/login_proxy.py' @{ BASE_URL = $directCoreUrl }

    Write-CoreEnvironment $trustedCoreEnvFile $clientIp
    New-CoreContainer $trustedCoreName $trustedCoreEnvFile
    $trustedCoreUrl = "http://$(Get-ContainerIp $trustedCoreName):8080"
    Write-Host '--- specialty: login proxy trusted ---'
    Reset-RateLimits
    Invoke-ClientPython 'python tests/login_proxy.py --trusted' @{ BASE_URL = $trustedCoreUrl }
    Write-Host 'login proxy trusted: PASS'

    Write-Host 'All specialty Docker checks passed.'
}
catch {
    Write-Warning $_.Exception.Message
    try { Show-Diagnostics } catch { Write-Warning "Diagnostics failed: $($_.Exception.Message)" }
    throw
}
finally {
    foreach ($name in @($trustedCoreName, $coreBName, $proxyName, $clientName)) {
        & docker rm -f $name *> $null
    }
    if (!$KeepUp) {
        & docker @script:composeArgs @('down', '-v', '--remove-orphans')
        if ($LASTEXITCODE -ne 0) { Write-Warning 'Failed to remove the specialty Compose stack' }
    }
    foreach ($path in @($coreBEnvFile, $trustedCoreEnvFile)) {
        if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Force }
    }
    foreach ($name in @('HTTP_HOST_PORT', 'TRUSTED_LOGIN_PROXIES', 'ACCOUNT_BOOTSTRAP_KEY', 'REVIEW_REMINDER_AGE_SECONDS')) {
        Restore-Environment $name
    }
    Pop-Location
}
