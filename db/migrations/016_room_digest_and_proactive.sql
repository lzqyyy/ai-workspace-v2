BEGIN;

ALTER TABLE project_room_plugins DROP CONSTRAINT IF EXISTS project_room_plugins_plugin_id_check;

ALTER TABLE conversations ADD COLUMN IF NOT EXISTS review_reminder_agent_owner_id UUID REFERENCES users(id);
ALTER TABLE conversations ADD COLUMN IF NOT EXISTS review_reminder_quiet_seconds INTEGER NOT NULL DEFAULT 1800
    CHECK (review_reminder_quiet_seconds BETWEEN 0 AND 86400);

ALTER TABLE messages ADD COLUMN IF NOT EXISTS review_proposal_id UUID;
CREATE UNIQUE INDEX IF NOT EXISTS ux_messages_review_proposal ON messages(review_proposal_id)
    WHERE review_proposal_id IS NOT NULL;
CREATE INDEX IF NOT EXISTS ix_messages_review_room ON messages(conversation_id, created_at DESC)
    WHERE review_proposal_id IS NOT NULL;
CREATE INDEX IF NOT EXISTS ix_messages_room_reminder_time ON messages(conversation_id, created_at DESC)
    WHERE review_proposal_id IS NOT NULL;

INSERT INTO schema_migrations(version) VALUES ('016_room_digest_and_proactive')
ON CONFLICT (version) DO NOTHING;

COMMIT;
