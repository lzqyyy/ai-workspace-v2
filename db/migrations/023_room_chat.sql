BEGIN;

ALTER TABLE messages ADD COLUMN IF NOT EXISTS chat_mentions JSONB;

CREATE TABLE IF NOT EXISTS conversation_chat_targets (
    conversation_id UUID NOT NULL REFERENCES conversations(id) ON DELETE CASCADE,
    message_id UUID NOT NULL REFERENCES messages(id) ON DELETE CASCADE,
    position SMALLINT NOT NULL CHECK (position BETWEEN 1 AND 8),
    agent_id UUID NOT NULL REFERENCES agents(id),
    request_id VARCHAR(100) NOT NULL,
    run_id UUID UNIQUE REFERENCES runs(id),
    skipped BOOLEAN NOT NULL DEFAULT false,
    PRIMARY KEY (message_id, position),
    UNIQUE (message_id, agent_id),
    CHECK (NOT skipped OR run_id IS NULL)
);

CREATE INDEX IF NOT EXISTS ix_pending_room_chat_targets
    ON conversation_chat_targets(conversation_id) WHERE run_id IS NULL AND NOT skipped;

INSERT INTO schema_migrations(version) VALUES ('023_room_chat') ON CONFLICT DO NOTHING;

COMMIT;
