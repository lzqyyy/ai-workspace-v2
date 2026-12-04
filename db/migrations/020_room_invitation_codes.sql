BEGIN;

CREATE TABLE IF NOT EXISTS conversation_invitation_codes (
    conversation_id UUID NOT NULL,
    project_id UUID NOT NULL,
    user_id UUID NOT NULL,
    code_hash CHAR(64) NOT NULL UNIQUE,
    expires_at TIMESTAMPTZ NOT NULL,
    PRIMARY KEY (conversation_id, user_id),
    FOREIGN KEY (conversation_id, project_id) REFERENCES conversations(id, project_id) ON DELETE CASCADE,
    FOREIGN KEY (project_id, user_id) REFERENCES project_members(project_id, user_id) ON DELETE CASCADE
);

INSERT INTO schema_migrations(version) VALUES ('020_room_invitation_codes') ON CONFLICT (version) DO NOTHING;

COMMIT;
