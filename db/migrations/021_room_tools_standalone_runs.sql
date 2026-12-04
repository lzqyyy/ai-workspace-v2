BEGIN;

ALTER TABLE conversation_agent_tool_grants DROP CONSTRAINT IF EXISTS conversation_agent_tool_grants_scope_check;
ALTER TABLE conversation_agent_tool_grants ADD CONSTRAINT conversation_agent_tool_grants_scope_check
    CHECK (scope IN ('doc.read', 'change.propose', 'room.read'));

ALTER TABLE runs
    ALTER COLUMN trigger_message_id DROP NOT NULL,
    ADD COLUMN IF NOT EXISTS standalone_prompt TEXT,
    ADD COLUMN IF NOT EXISTS context_end_seq BIGINT,
    ADD COLUMN IF NOT EXISTS standalone_request_id VARCHAR(100);
ALTER TABLE runs DROP CONSTRAINT IF EXISTS runs_trigger_input_check;
ALTER TABLE runs ADD CONSTRAINT runs_trigger_input_check CHECK (
    (trigger_message_id IS NOT NULL AND standalone_prompt IS NULL
     AND context_end_seq IS NULL AND standalone_request_id IS NULL)
    OR (trigger_message_id IS NULL AND standalone_prompt IS NOT NULL
        AND char_length(standalone_prompt) BETWEEN 1 AND 32000 AND context_end_seq IS NOT NULL AND context_end_seq >= 0)
);
CREATE UNIQUE INDEX IF NOT EXISTS ux_runs_standalone_request
    ON runs(conversation_id, initiated_by_user_id, standalone_request_id) WHERE standalone_request_id IS NOT NULL;

INSERT INTO schema_migrations(version) VALUES ('021_room_tools_standalone_runs') ON CONFLICT DO NOTHING;

COMMIT;
