BEGIN;

ALTER TABLE conversation_agent_tool_grants DROP CONSTRAINT IF EXISTS conversation_agent_tool_grants_scope_check;
ALTER TABLE conversation_agent_tool_grants ADD CONSTRAINT conversation_agent_tool_grants_scope_check
    CHECK (scope IN ('doc.read', 'change.propose', 'room.read') OR scope ~ '^plugin\.[a-z][a-z0-9-]{0,51}$');

INSERT INTO schema_migrations(version) VALUES ('022_agent_room_plugins') ON CONFLICT DO NOTHING;

COMMIT;
