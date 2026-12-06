[CmdletBinding()]
param(
    [switch]$KeepUp
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$root = Split-Path -Parent $PSScriptRoot
$envFile = Join-Path $root '.env'
$baseCompose = Join-Path $root 'deploy\docker-compose.yml'
$overlayCompose = Join-Path $root 'deploy\docker-compose.room-plugins.yml'
$projectName = if ($env:ROOM_PLUGIN_TEST_PROJECT) { $env:ROOM_PLUGIN_TEST_PROJECT } else { 'ai-workspace-v2-room-plugin-test' }
$previousHostPort = $env:HTTP_HOST_PORT

function Invoke-Compose([string[]]$Arguments) {
    & docker @script:composeArgs @Arguments
    if ($LASTEXITCODE -ne 0) { throw "docker compose failed: $($Arguments -join ' ')" }
}

function Find-ComposeContainer([string]$Service) {
    $id = (& docker ps -a --filter "label=com.docker.compose.project=$projectName" --filter "label=com.docker.compose.service=$Service" --format '{{.ID}}' 2>$null | Out-String).Trim()
    if ($LASTEXITCODE -ne 0) { throw "docker ps failed for service: $Service" }
    return $id
}

function Get-ComposeContainer([string]$Service) {
    $id = Find-ComposeContainer $Service
    if (!$id) { throw "Compose service has no container: $Service" }
    return $id
}

function Show-FailureDiagnostics {
    Write-Host '--- docker version ---'
    & docker version
    Write-Host '--- compose services ---'
    & docker ps -a --filter "label=com.docker.compose.project=$projectName"

    foreach ($service in @('room-plugin-ipc-init', 'room-plugin-runner', 'core')) {
        $id = (& docker ps -a --filter "label=com.docker.compose.project=$projectName" --filter "label=com.docker.compose.service=$service" --format '{{.ID}}' 2>$null | Out-String).Trim()
        Write-Host "--- $service logs ---"
        if (!$id) {
            Write-Host 'container not found'
            continue
        }
        & docker logs --timestamps --tail 200 $id
        Write-Host "--- $service inspect ---"
        & docker inspect --format 'state={{json .State}} user={{json .Config.User}} read_only={{.HostConfig.ReadonlyRootfs}} cap_add={{json .HostConfig.CapAdd}} cap_drop={{json .HostConfig.CapDrop}} security_opt={{json .HostConfig.SecurityOpt}} network={{json .HostConfig.NetworkMode}} mounts={{json .Mounts}}' $id
    }
}

if (!(Get-Command docker -ErrorAction SilentlyContinue)) { throw 'Docker CLI not found.' }
if (!(Test-Path -LiteralPath $envFile)) {
    Copy-Item -LiteralPath (Join-Path $root '.env.example') -Destination $envFile
}
& (Join-Path $PSScriptRoot 'worker-token.ps1') -EnvFile $envFile -Generate

$script:composeArgs = @(
    'compose', '-p', $projectName,
    '--env-file', $envFile,
    '-f', $baseCompose,
    '-f', $overlayCompose
)

Push-Location $root
try {
    $env:HTTP_HOST_PORT = '0'
    Invoke-Compose @('config', '-q')
    Invoke-Compose @('down', '-v', '--remove-orphans')
    try {
        Invoke-Compose @('up', '-d', '--build', 'core', 'room-plugin-runner')

        $initId = Get-ComposeContainer 'room-plugin-ipc-init'
        $initState = 'missing'
        for ($i = 0; $i -lt 30; $i++) {
            $initState = (& docker inspect --format '{{.State.Status}} {{.State.ExitCode}}' $initId | Out-String).Trim()
            if ($initState -eq 'exited 0') { break }
            if ($initState -match '^exited [1-9]' -or $initState -eq 'dead') { break }
            Start-Sleep -Milliseconds 500
        }
        if ($initState -ne 'exited 0') {
            throw "room-plugin-ipc-init did not complete successfully: $initState"
        }

        $coreId = Get-ComposeContainer 'core'
        $healthy = $false
        $state = 'missing'
        for ($i = 0; $i -lt 120; $i++) {
            $state = (& docker inspect --format '{{if .State.Health}}{{.State.Health.Status}}{{else}}{{.State.Status}}{{end}}' $coreId | Out-String).Trim()
            if ($state -eq 'healthy') { $healthy = $true; break }
            if ($state -in @('unhealthy', 'exited', 'dead')) { break }
            Start-Sleep -Seconds 1
        }
        if (!$healthy) {
            throw "Core did not become healthy: $state"
        }

        $runnerId = Get-ComposeContainer 'room-plugin-runner'
        $runnerState = (& docker inspect --format '{{.State.Status}} {{.RestartCount}}' $runnerId | Out-String).Trim()
        if ($runnerState -ne 'running 0') {
            throw "Room plugin runner is not stable: $runnerState"
        }

        Invoke-Compose @('exec', '-T', 'room-plugin-runner', 'sh', '-c', 'test -S /run/room-plugin-ipc/runner.sock')
    }
    catch {
        Show-FailureDiagnostics
        throw
    }

    $network = (& docker network ls --filter "label=com.docker.compose.project=$projectName" --filter 'label=com.docker.compose.network=internal' --format '{{.Name}}' | Out-String).Trim()
    if (!$network) { throw 'Compose internal network was not found' }

    $tokenLine = Select-String -LiteralPath $envFile -Pattern '^GRPC_WORKER_TOKEN=(.+)$' | Select-Object -Last 1
    if (!$tokenLine) { throw 'GRPC_WORKER_TOKEN is missing from .env' }
    $workerToken = $tokenLine.Matches[0].Groups[1].Value.Trim()

    $clientScript = @"
set -eu
python -m pip install --disable-pip-version-check --quiet grpcio-tools==1.86.0
python -m grpc_tools.protoc -I proto --python_out=/tmp --grpc_python_out=/tmp proto/workspace.proto
PYTHONPATH=/tmp:/src/tests WORKSPACE_E2E_WAIT_LOGIN_QUOTA=1 python tests/deployment_room_plugin.py
"@

    $clientArgs = @(
        'run', '--rm', '--network', $network,
        '-v', "${root}:/src:ro", '-w', '/src',
        '-e', 'BASE_URL=http://core:8080',
        '-e', 'GRPC_ADDR=core:50051',
        '-e', "GRPC_WORKER_TOKEN=$workerToken",
        '-e', 'PYTHONDONTWRITEBYTECODE=1',
        '-e', 'NO_PROXY=core,postgres,localhost,127.0.0.1',
        '-e', 'no_proxy=core,postgres,localhost,127.0.0.1'
    )
    if ($env:ROOM_PLUGIN_TEST_HTTPS_PROXY) {
        $clientArgs += @(
            '-e', "HTTP_PROXY=$($env:ROOM_PLUGIN_TEST_HTTPS_PROXY)",
            '-e', "HTTPS_PROXY=$($env:ROOM_PLUGIN_TEST_HTTPS_PROXY)"
        )
    }

    & docker @clientArgs python:3.12-slim sh -lc $clientScript
    if ($LASTEXITCODE -ne 0) {
        Show-FailureDiagnostics
        throw 'Deployment room plugin regression failed'
    }
    Write-Host 'room plugin compose overlay: PASS'
}
finally {
    if ($null -eq $previousHostPort) {
        Remove-Item Env:HTTP_HOST_PORT -ErrorAction SilentlyContinue
    } else {
        $env:HTTP_HOST_PORT = $previousHostPort
    }
    if (!$KeepUp) {
        & docker @script:composeArgs @('down', '-v', '--remove-orphans')
        if ($LASTEXITCODE -ne 0) { Write-Warning 'Failed to remove the room plugin regression stack' }
    }
    Pop-Location
}
