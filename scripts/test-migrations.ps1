param([switch]$Docker)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$root = Split-Path -Parent $PSScriptRoot
if (!$Docker) { throw 'This check is Docker-first only. Use: ./scripts/test-migrations.ps1 -Docker' }
if (!(Get-Command docker -ErrorAction SilentlyContinue)) { throw 'Docker CLI not found.' }

$composeArgs = @('compose')
if ($env:COMPOSE_PROJECT_NAME) { $composeArgs += @('-p', $env:COMPOSE_PROJECT_NAME) }
$composeArgs += @('--env-file', (Join-Path $root '.env'), '-f', (Join-Path $root 'deploy\docker-compose.yml'))

function Invoke-Compose([string[]]$Arguments) {
    & docker @composeArgs @Arguments
    if ($LASTEXITCODE -ne 0) { throw "docker compose failed: $($Arguments -join ' ')" }
}

function Query-Scalar([string]$Sql) {
    $value = $Sql | & docker @composeArgs exec -T postgres sh -lc 'psql -U "$POSTGRES_USER" -d "$POSTGRES_DB" -tA -v ON_ERROR_STOP=1'
    if ($LASTEXITCODE -ne 0) { throw "SQL check failed: $Sql" }
    return ($value | Out-String).Trim()
}

function Assert-Schema {
    $nullable = Query-Scalar "SELECT is_nullable FROM information_schema.columns WHERE table_name='conversations' AND column_name='project_id';"
    if ($nullable -ne 'NO') { throw "conversations.project_id must be NOT NULL, got $nullable" }
    $nullRows = Query-Scalar "SELECT count(*) FROM conversations WHERE project_id IS NULL;"
    if ($nullRows -ne '0') { throw "conversations.project_id contains $nullRows NULL rows" }
    $migrations = Query-Scalar "SELECT count(*) FROM schema_migrations;"
    if ((Query-Scalar "SELECT count(*) FROM schema_migrations WHERE version='028_candidate_contacts';") -ne '1') { throw '028_candidate_contacts missing' }
    $matchingMigration = Query-Scalar "SELECT count(*) FROM schema_migrations WHERE version='027_candidate_matching';"
    if ($matchingMigration -ne '1') { throw '027_candidate_matching must appear exactly once' }
    $intakeMigration = Query-Scalar "SELECT count(*) FROM schema_migrations WHERE version='026_project_intake';"
    if ($intakeMigration -ne '1') { throw '026_project_intake must appear exactly once' }
    $projectMigration = Query-Scalar "SELECT count(*) FROM schema_migrations WHERE version='007_project_id_required';"
    $initiatedNullable = Query-Scalar "SELECT is_nullable FROM information_schema.columns WHERE table_name='runs' AND column_name='initiated_by_user_id';"
    $initiatedNullRows = Query-Scalar "SELECT count(*) FROM runs WHERE initiated_by_user_id IS NULL;"
    $initiatedMigration = Query-Scalar "SELECT count(*) FROM schema_migrations WHERE version='008_run_initiated_by';"
    $conversationEventsTable = Query-Scalar "SELECT count(*) FROM information_schema.tables WHERE table_name='conversation_events';"
    $conversationEventsMigration = Query-Scalar "SELECT count(*) FROM schema_migrations WHERE version='009_conversation_events';"
    $singleActiveMigration = Query-Scalar "SELECT count(*) FROM schema_migrations WHERE version='010_single_active_run';"
    $capabilityGapMigration = Query-Scalar "SELECT count(*) FROM schema_migrations WHERE version='011_capability_gap_versions';"
    $roomWorkspaceMigration = Query-Scalar "SELECT count(*) FROM schema_migrations WHERE version='012_room_workspace';"
    $docStatsMigration = Query-Scalar "SELECT count(*) FROM schema_migrations WHERE version='013_member_doc_stats_grants';"
    $roomVisibilityDefault = Query-Scalar "SELECT count(*) FROM information_schema.columns WHERE table_name='conversations' AND column_name='visibility' AND column_default LIKE '%project%';"
    $capabilityGapTables = Query-Scalar "SELECT count(*) FROM information_schema.tables WHERE table_name IN ('capability_gaps','capability_gap_versions');"
    $activeRunIndex = Query-Scalar "SELECT count(*) FROM pg_indexes WHERE indexname='ux_runs_one_active_per_conversation' AND indexdef LIKE '%UNIQUE INDEX%' AND indexdef LIKE '%status%';"
    if ([int]$migrations -lt 13) { throw "expected at least 13 migrations, got $migrations" }
    if ($projectMigration -ne '1') { throw "007_project_id_required must appear exactly once, got $projectMigration" }
    if ($initiatedNullable -ne 'NO') { throw "runs.initiated_by_user_id must be NOT NULL, got $initiatedNullable" }
    if ($initiatedNullRows -ne '0') { throw "runs.initiated_by_user_id contains $initiatedNullRows NULL rows" }
    if ($initiatedMigration -ne '1') { throw "008_run_initiated_by must appear exactly once, got $initiatedMigration" }
    if ($conversationEventsTable -ne '1') { throw "conversation_events table is missing" }
    if ($conversationEventsMigration -ne '1') { throw "009_conversation_events must appear exactly once, got $conversationEventsMigration" }
    if ($singleActiveMigration -ne '1') { throw "010_single_active_run must appear exactly once, got $singleActiveMigration" }
    if ($capabilityGapMigration -ne '1') { throw "011_capability_gap_versions must appear exactly once, got $capabilityGapMigration" }
    if ($roomWorkspaceMigration -ne '1') { throw "012_room_workspace must appear exactly once, got $roomWorkspaceMigration" }
    if ($docStatsMigration -ne '1') { throw "013_member_doc_stats_grants must appear exactly once, got $docStatsMigration" }
    if ($roomVisibilityDefault -ne '1') { throw "default room visibility must remain project" }
    if ($capabilityGapTables -ne '2') { throw "capability gap tables are missing" }
    if ($activeRunIndex -ne '1') { throw "ux_runs_one_active_per_conversation is missing" }
    return [ordered]@{migrations=[int]$migrations; project_id_nullable=$nullable; null_rows=[int]$nullRows; migration_007=$projectMigration; initiated_by_nullable=$initiatedNullable; initiated_by_null_rows=[int]$initiatedNullRows; migration_008=$initiatedMigration; conversation_events_table=[int]$conversationEventsTable; migration_009=$conversationEventsMigration; migration_010=$singleActiveMigration; migration_011=$capabilityGapMigration; capability_gap_tables=[int]$capabilityGapTables; active_run_index=[int]$activeRunIndex}
}

Push-Location $root
try {
    $before = Assert-Schema
    Invoke-Compose @('restart', 'core')
    Invoke-Compose @('up', '-d', '--wait', 'core')
    $after = Assert-Schema
    if ($before.migrations -ne $after.migrations) { throw "migration count changed after restart: $($before.migrations) -> $($after.migrations)" }
    Get-Content -LiteralPath (Join-Path $root 'tests/audit_chain.sql') -Raw |
        & docker @composeArgs exec -T postgres sh -lc 'psql -U "$POSTGRES_USER" -d "$POSTGRES_DB" -v ON_ERROR_STOP=1'
    if ($LASTEXITCODE -ne 0) { throw 'Audit chain integrity check failed' }
    Write-Output (($before + @{restart_replay='PASS'; status='PASS'}) | ConvertTo-Json -Compress)
}
finally { Pop-Location }
