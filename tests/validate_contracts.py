from __future__ import annotations

import re
import sys
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[1]
OPENAPI = ROOT / "api" / "openapi.yaml"
PROTO = ROOT / "proto" / "workspace.proto"
SSE = ROOT / "docs" / "contracts" / "sse-events.md"
ERRORS = ROOT / "docs" / "contracts" / "error-codes.md"
CONTRACTS_INDEX = ROOT / "docs" / "contracts" / "README.md"
MIGRATIONS_DIR = ROOT / "db" / "migrations"
MULTIPLAYER_MIGRATION = MIGRATIONS_DIR / "006_multiplayer_foundation.sql"
PROJECT_REQUIRED_MIGRATION = MIGRATIONS_DIR / "007_conversation_project_required.sql"
INITIATED_MIGRATION = MIGRATIONS_DIR / "008_run_initiated_by.sql"
CONVERSATION_EVENTS_MIGRATION = MIGRATIONS_DIR / "009_conversation_events.sql"
SINGLE_ACTIVE_MIGRATION = MIGRATIONS_DIR / "010_single_active_run.sql"
CAPABILITY_GAP_MIGRATION = MIGRATIONS_DIR / "011_capability_gap_versions.sql"

EXPECTED_PATHS = {
    ("/api/v1/projects/{project_id}/room-invitations", "get"),
    ("/api/v1/projects/{project_id}/room-plugins", "get"),
    ("/api/v1/projects/{project_id}/room-plugins/{plugin_id}", "post"),
    ("/api/v1/conversations/{conversation_id}/workspace", "get"),
    ("/api/v1/conversations/{conversation_id}/workspace", "post"),
    ("/api/v1/auth/login", "post"),
    ("/api/v1/me", "get"),
    ("/api/v1/agents", "get"),
    ("/api/v1/agents", "post"),
    ("/api/v1/conversations", "get"),
    ("/api/v1/conversations", "post"),
    ("/api/v1/conversations/{conversation_id}/messages", "get"),
    ("/api/v1/conversations/{conversation_id}/messages", "post"),
    ("/api/v1/conversations/{conversation_id}/events", "get"),
    ("/api/v1/runs/{run_id}/events", "get"),
    ("/api/v1/runs/{run_id}/cancel", "post"),
    ("/api/v1/health", "get"),
    ("/api/v1/projects", "post"),
    ("/api/v1/projects", "get"),
    ("/api/v1/projects/{project_id}", "get"),
    ("/api/v1/projects/{project_id}", "patch"),
    ("/api/v1/projects/{project_id}/archive", "post"),
    ("/api/v1/projects/{project_id}/audit-events", "get"),
    ("/api/v1/projects/{project_id}/room-invitations", "post"),
    ("/api/v1/conversations/{conversation_id}/runs", "post"),
    ("/api/v1/conversations/{conversation_id}/audit-events", "get"),
    ("/api/v1/projects/{project_id}/members", "post"),
    ("/api/v1/projects/{project_id}/members", "get"),
    ("/api/v1/projects/{project_id}/members/{user_id}", "patch"),
    ("/api/v1/projects/{project_id}/members/{user_id}", "delete"),
    ("/api/v1/projects/{project_id}/agents", "post"),
    ("/api/v1/projects/{project_id}/agents", "get"),
    ("/api/v1/projects/{project_id}/agents/{agent_id}", "delete"),
    ("/api/v1/projects/{project_id}/conversations", "post"),
    ("/api/v1/projects/{project_id}/conversations", "get"),
    ("/api/v1/projects/{project_id}/capability-gaps", "get"),
    ("/api/v1/projects/{project_id}/capability-gaps", "post"),
    ("/api/v1/projects/{project_id}/capability-gaps/{gap_id}", "patch"),
    ("/api/v1/projects/{project_id}/capability-gaps/{gap_id}/confirm", "post"),
}
EXPECTED_RPCS = {
    "ClaimNextJob",
    "Heartbeat",
    "UpdateJobStatus",
    "GetExecutionContext",
    "CallRoomTool",
    "AppendEvent",
    "CheckPermission",
}
EXPECTED_EVENTS = {
    "run.started",
    "message.delta",
    "message.completed",
    "run.failed",
    "run.cancelled",
}
EXPECTED_CONVERSATION_EVENTS = {"run.available", "room.workspace.changed", "chat.message.created"}


def main() -> int:
    source = OPENAPI.read_text(encoding="utf-8")
    api = yaml.safe_load(source)
    assert api["openapi"] == "3.1.0"
    api_version = api["info"]["version"]
    assert api_version == "1.19.0"

    proto = PROTO.read_text(encoding="utf-8")
    proto_version_match = re.search(r"Contract version: (\d+\.\d+\.\d+)", proto)
    assert proto_version_match, "proto contract version comment is missing"
    proto_version = proto_version_match.group(1)
    assert proto_version == "1.5.0"

    sse = SSE.read_text(encoding="utf-8")
    sse_version_match = re.search(r"(V\d+\.\d+\.\d+)\s*$", sse.splitlines()[0])
    assert sse_version_match, "SSE contract version heading is missing"
    sse_version = sse_version_match.group(1)
    assert sse_version == "V1.3.0"

    contracts_index = CONTRACTS_INDEX.read_text(encoding="utf-8")
    index_version_match = re.search(
        r"`OpenAPI (\d+\.\d+\.\d+) / Proto (\d+\.\d+\.\d+) / SSE (V\d+\.\d+\.\d+)`",
        contracts_index,
        re.MULTILINE,
    )
    assert index_version_match, "contract index version line is missing"
    assert index_version_match.groups() == (api_version, proto_version, sse_version), (
        f"contract index version mismatch: index={index_version_match.groups()} "
        f"files={(api_version, proto_version, sse_version)}"
    )
    for ref in set(re.findall(r"#/components/[\w/]+", source)):
        target = api
        for key in ref[2:].split("/"):
            assert key in target, f"unresolved OpenAPI reference: {ref}"
            target = target[key]

    operations = {
        (path, method)
        for path, item in api["paths"].items()
        for method in item
        if method.lower() in {"get", "post", "put", "patch", "delete"}
    }
    assert {
        ("/api/v1/candidate-profiles", "get"),
        ("/api/v1/candidate-profiles/{profile_id}", "patch"),
        ("/api/v1/projects/{project_id}/matching-options", "get"),
        ("/api/v1/projects/{project_id}/matches", "post"),
        ("/api/v1/projects/{project_id}/matches/{match_id}", "get"),
        ("/api/v1/projects/{project_id}/matches/{match_id}/contacts", "post"),
        ("/api/v1/candidate-contacts", "get"),
        ("/api/v1/candidate-inbox/events", "get"),
        ("/api/v1/candidate-contacts/{contact_id}", "get"),
        ("/api/v1/candidate-contacts/{contact_id}", "post"),
    } <= operations
    missing = EXPECTED_PATHS - operations
    assert not missing, f"missing OpenAPI operations: {sorted(missing)}"
    assert "503" in api["paths"]["/api/v1/health"]["get"]["responses"], "health must document 503"
    retry_parameters = api["paths"]["/api/v1/runs/{run_id}/retry"]["post"]["parameters"]
    assert any(parameter.get("name") == "Idempotency-Key" for parameter in retry_parameters), "retry idempotency key missing"

    schemas = api["components"]["schemas"]
    for name in (
        "User",
        "Agent",
        "Conversation",
        "Message",
        "Run",
        "Error",
        "Project",
        "ProjectMember",
        "ProjectAgent",
        "AuditEvent",
        "ConversationEvent",
        "ConversationRunAvailablePayload",
    ):
        assert name in schemas, f"missing schema: {name}"
    assert schemas["ProjectRole"]["enum"] == ["owner", "editor", "viewer"], "Project role enum mismatch"
    assert "archiveProject" in {op.get("operationId") for op in api["paths"]["/api/v1/projects/{project_id}/archive"].values() if isinstance(op, dict)}, "archive operation missing"
    assert "/api/v1/projects/{project_id}/unarchive" not in api["paths"], "unarchive must remain out of scope"
    conversation_schema = schemas["Conversation"]
    assert "project_id" in conversation_schema.get("required", []), "Conversation.project_id must be required"
    assert conversation_schema["properties"]["project_id"]["type"] == "string", (
        "Conversation.project_id must be non-null after 007"
    )

    for name in (
        "CreateProjectRequest",
        "UpdateProjectIntakeRequest",
        "ProjectIntake",
        "AddProjectMemberRequest",
        "UpdateProjectMemberRequest",
        "AddProjectAgentRequest",
        "CreateProjectConversationRequest",
    ):
        assert schemas[name].get("additionalProperties") is False, f"{name} must reject unknown fields"

    conditional_bodies = (
        ("/api/v1/auth/login", "post"),
        ("/api/v1/conversations", "post"),
        ("/api/v1/conversations/{conversation_id}/messages", "post"),
    )
    for path, method in conditional_bodies:
        schema = api["paths"][path][method]["requestBody"]["content"]["application/json"]["schema"]
        assert schema.get("additionalProperties") is False, f"unknown fields must be rejected: {method} {path}"
    agent_schema = schemas["CreateAgentRequest"]
    assert agent_schema.get("additionalProperties") is False, "CreateAgentRequest must reject unknown fields"
    assert agent_schema["properties"]["avatar"]["maxLength"] == 500000, "avatar maxLength mismatch"

    message_get = api["paths"]["/api/v1/conversations/{conversation_id}/messages"]["get"]
    message_parameters = {item.get("name"): item for item in message_get.get("parameters", [])}
    assert message_parameters["limit"]["schema"]["default"] == 100, "message limit default must be 100"
    assert message_parameters["limit"]["schema"]["maximum"] == 200, "message limit maximum must be 200"
    message_response = message_get["responses"]["200"]["content"]["application/json"]["schema"]
    assert {"items", "has_more", "next_after_seq"} <= set(message_response.get("required", []))
    send_schema = api["paths"]["/api/v1/conversations/{conversation_id}/messages"]["post"]["requestBody"]["content"]["application/json"]["schema"]
    assert "target_agent_id" in send_schema.get("required", []), "send message must require target_agent_id"
    assert "client_request_id" in send_schema.get("required", []), "send message must require client_request_id"
    assert send_schema["properties"]["target_agent_id"]["format"] == "uuid", "target_agent_id must be a UUID"
    assert send_schema["properties"]["client_request_id"]["minLength"] == 8, "client_request_id minLength mismatch"
    assert send_schema["properties"]["client_request_id"]["maxLength"] == 100, "client_request_id maxLength mismatch"

    run_schema = schemas["Run"]
    assert run_schema["properties"]["agent_id"]["format"] == "uuid", "Run.agent_id must be a UUID"
    assert run_schema["properties"]["agent_owner_id"]["format"] == "uuid", "Run.agent_owner_id must be a UUID"
    assert run_schema["properties"]["initiated_by_user_id"]["format"] == "uuid", "Run.initiated_by_user_id must be a UUID"
    conversation_event = schemas["ConversationEvent"]
    assert conversation_event["properties"]["conversation_id"]["format"] == "uuid"
    assert set(conversation_event["properties"]["type"]["enum"]) == EXPECTED_CONVERSATION_EVENTS
    event_payload_required = set(schemas["ConversationRunAvailablePayload"].get("required", []))
    assert {"run_id", "target_agent_id", "initiated_by_user_id", "status"} <= event_payload_required
    run_statuses = set(schemas["Run"]["properties"]["status"]["enum"])
    send_statuses = set(schemas["SendMessageResponse"]["properties"]["status"]["enum"])
    assert schemas["SendMessageResponse"]["properties"]["target_agent_id"]["format"] == "uuid", "send/retry target_agent_id must be a UUID"
    assert "target_agent_id" in schemas["SendMessageResponse"].get("required", []), "send/retry target_agent_id must be required"
    assert send_statuses == run_statuses, f"send/retry status mismatch: {send_statuses} != {run_statuses}"

    api_error_codes = set(schemas["Error"]["properties"]["code"]["enum"])
    documented_errors = set(re.findall(r"\| `([A-Z][A-Z0-9_]+)` \|", ERRORS.read_text(encoding="utf-8")))
    assert api_error_codes == documented_errors, (
        f"error-code mismatch: api={sorted(api_error_codes)} docs={sorted(documented_errors)}"
    )

    assert 'package aiworkspace.v1;' in proto
    rpcs = set(re.findall(r"\brpc\s+(\w+)\s*\(", proto))
    assert rpcs == EXPECTED_RPCS, f"RPC mismatch: {sorted(rpcs)}"
    for field in ("request_id", "run_id", "job_id", "lease_token", "event_seq", "status", "error_code"):
        assert re.search(rf"\b{field}\b", proto), f"missing proto field: {field}"
    permission_request = proto.split("message CheckPermissionRequest", 1)[1].split("}", 1)[0]
    assert re.search(r"\bproject_id\s*=\s*6\s*;", permission_request), "CheckPermissionRequest.project_id is required"
    execution_response = proto.split("message GetExecutionContextResponse", 1)[1].split("}", 1)[0]
    for field, number in (("project_id", 13), ("agent_owner_id", 14), ("initiated_by_user_id", 15)):
        assert re.search(rf"\b{field}\s*=\s*{number}\s*;", execution_response), (
            f"GetExecutionContextResponse.{field} is required"
        )

    documented_events = set(
        re.findall(r"^### (?:6\.\d+ )?`([^`]+)`\s*$", sse, re.MULTILINE)
    )
    expected_sse_events = EXPECTED_EVENTS | EXPECTED_CONVERSATION_EVENTS
    assert expected_sse_events <= documented_events, (
        f"SSE event missing from contract: {sorted(expected_sse_events - documented_events)}"
    )

    server_sources = "\n".join(p.read_text(encoding="utf-8") for p in (ROOT / "server" / "src").glob("*.cpp"))
    worker_sources = "\n".join(p.read_text(encoding="utf-8") for p in (ROOT / "worker").rglob("*.go"))
    conversation_source_events = set(
        re.findall(r'appendConversationEvent\([^\n]*?,\s*"([^"]+)"\s*,', server_sources)
    )
    assert conversation_source_events == EXPECTED_CONVERSATION_EVENTS, (
        "Conversation SSE source/contract mismatch: "
        f"source={sorted(conversation_source_events)} contract={sorted(EXPECTED_CONVERSATION_EVENTS)}"
    )
    run_source_events = set(
        re.findall(r"INSERT INTO run_events\([^\n]*VALUES\([^;]*?'((?:run|message)\.[a-z.]+)'", server_sources)
    ) | set(re.findall(r'EventType:\s*"([^"]+)"', worker_sources))
    assert run_source_events == EXPECTED_EVENTS, (
        f"Run SSE source/contract mismatch: source={sorted(run_source_events)} contract={sorted(EXPECTED_EVENTS)}"
    )
    assert "queued -> running -> succeeded" in sse.replace("\\", "")
    assert "Last-Event-ID" in sse

    compose = yaml.safe_load((ROOT / "deploy" / "docker-compose.yml").read_text(encoding="utf-8"))
    services = compose["services"]
    assert {"postgres", "core", "worker"} <= set(services)
    assert not services["postgres"].get("ports"), "PostgreSQL must not publish a host port"
    assert not services["worker"].get("ports"), "Worker must not publish a host port"
    assert services["core"].get("ports") == ["${HTTP_HOST_PORT:-8080}:8080"], "Only Core 8080 may be published"

    migrations = sorted(MIGRATIONS_DIR.glob("*.sql"))
    assert migrations, "database migrations are missing"
    assert MULTIPLAYER_MIGRATION in migrations, "multiplayer foundation migration missing"
    assert PROJECT_REQUIRED_MIGRATION in migrations, "conversation project_id NOT NULL migration missing"
    assert INITIATED_MIGRATION in migrations, "Run initiated_by_user_id migration missing"
    assert CONVERSATION_EVENTS_MIGRATION in migrations, "Conversation events migration missing"
    assert SINGLE_ACTIVE_MIGRATION in migrations, "single active Run migration missing"
    assert CAPABILITY_GAP_MIGRATION in migrations, "capability gap migration missing"
    migration_text = MULTIPLAYER_MIGRATION.read_text(encoding="utf-8")
    for table in ("projects", "project_members", "project_agents"):
        assert f"CREATE TABLE IF NOT EXISTS {table}" in migration_text, f"missing migration table: {table}"
    normalized_migration = " ".join(migration_text.split())
    assert "ON messages(conversation_id, sender_id, client_request_id)" in normalized_migration, (
        "client request idempotency scope mismatch"
    )
    assert "DROP INDEX IF EXISTS ux_messages_client_request" in normalized_migration, (
        "legacy client request index must be replaced"
    )
    assert "project_id SET NOT NULL" not in normalized_migration, "project_id NOT NULL must remain deferred in 006"
    required_migration = PROJECT_REQUIRED_MIGRATION.read_text(encoding="utf-8")
    normalized_required = " ".join(required_migration.split())
    assert "ALTER TABLE conversations ALTER COLUMN project_id SET NOT NULL" in normalized_required, (
        "007 must enforce conversations.project_id NOT NULL"
    )
    required_version = re.search(r"schema_migrations\(version\) VALUES \('([^']+)'\)", required_migration)
    assert required_version and len(required_version.group(1)) <= 32, (
        "migration version must fit schema_migrations.version VARCHAR(32)"
    )
    initiated_migration = INITIATED_MIGRATION.read_text(encoding="utf-8")
    normalized_initiated = " ".join(initiated_migration.split())
    assert "ADD COLUMN IF NOT EXISTS initiated_by_user_id UUID REFERENCES users(id)" in normalized_initiated, (
        "008 must add runs.initiated_by_user_id"
    )
    assert "ALTER COLUMN initiated_by_user_id SET NOT NULL" in normalized_initiated, (
        "008 must enforce runs.initiated_by_user_id NOT NULL"
    )
    initiated_version = re.search(r"schema_migrations\(version\) VALUES \('([^']+)'\)", initiated_migration)
    assert initiated_version and len(initiated_version.group(1)) <= 32, (
        "migration version must fit schema_migrations.version VARCHAR(32)"
    )
    conversation_events_migration = CONVERSATION_EVENTS_MIGRATION.read_text(encoding="utf-8")
    normalized_conversation_events = " ".join(conversation_events_migration.split())
    assert "CREATE TABLE IF NOT EXISTS conversation_events" in normalized_conversation_events
    assert "UNIQUE (conversation_id, seq)" in normalized_conversation_events
    conversation_events_version = re.search(r"schema_migrations\(version\) VALUES \('([^']+)'\)", conversation_events_migration)
    assert conversation_events_version and len(conversation_events_version.group(1)) <= 32

    single_active_migration = SINGLE_ACTIVE_MIGRATION.read_text(encoding="utf-8")
    normalized_single_active = " ".join(single_active_migration.split())
    assert "CREATE UNIQUE INDEX IF NOT EXISTS ux_runs_one_active_per_conversation" in normalized_single_active
    assert "WHERE status IN ('queued', 'running')" in normalized_single_active
    capability_gap_migration = CAPABILITY_GAP_MIGRATION.read_text(encoding="utf-8")
    normalized_capability_gap = " ".join(capability_gap_migration.split())
    assert "CREATE TABLE IF NOT EXISTS capability_gaps" in normalized_capability_gap
    assert "CREATE TABLE IF NOT EXISTS capability_gap_versions" in normalized_capability_gap
    assert "PRIMARY KEY (gap_id, version)" in normalized_capability_gap
    text_corpus = "\n".join(p.read_text(encoding="utf-8") for p in [OPENAPI, PROTO, SSE, ERRORS, CONTRACTS_INDEX])
    assert "sk-" not in text_corpus, "possible API key entered the contract tree"
    print("contract validation: PASS")
    print(f"Contract versions: OpenAPI {api_version}; Proto {proto_version}; SSE {sse_version}")
    print(f"OpenAPI operations: {len(operations)}; RPCs: {len(rpcs)}; Run SSE events: {len(EXPECTED_EVENTS)}; Conversation SSE events: {len(EXPECTED_CONVERSATION_EVENTS)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
