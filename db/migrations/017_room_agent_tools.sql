BEGIN;

CREATE TABLE IF NOT EXISTS conversation_agent_tool_grants (
    conversation_id UUID NOT NULL,
    project_id UUID NOT NULL,
    agent_id UUID NOT NULL,
    scope TEXT NOT NULL CHECK (scope IN ('doc.read', 'change.propose')),
    expires_at TIMESTAMPTZ,
    PRIMARY KEY (conversation_id, agent_id, scope),
    FOREIGN KEY (conversation_id, project_id) REFERENCES conversations(id, project_id) ON DELETE CASCADE,
    FOREIGN KEY (project_id, agent_id) REFERENCES project_agents(project_id, agent_id) ON DELETE CASCADE
);

ALTER TABLE conversation_proposals
    ADD COLUMN IF NOT EXISTS agent_id UUID REFERENCES agents(id),
    ADD COLUMN IF NOT EXISTS agent_run_id UUID REFERENCES runs(id) ON DELETE SET NULL,
    ADD COLUMN IF NOT EXISTS agent_call_index INTEGER CHECK (agent_call_index BETWEEN 1 AND 8);
CREATE UNIQUE INDEX IF NOT EXISTS ux_conversation_proposals_agent_call
    ON conversation_proposals(agent_run_id, agent_call_index) WHERE agent_run_id IS NOT NULL;

INSERT INTO schema_migrations(version) VALUES ('017_room_agent_tools') ON CONFLICT (version) DO NOTHING;

COMMIT;
