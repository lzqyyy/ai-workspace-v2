BEGIN;

ALTER TABLE conversations ADD COLUMN IF NOT EXISTS visibility TEXT NOT NULL DEFAULT 'project'
    CHECK (visibility IN ('project', 'invited'));

CREATE UNIQUE INDEX IF NOT EXISTS ux_conversations_id_project ON conversations(id, project_id);

CREATE TABLE IF NOT EXISTS conversation_invitations (
    conversation_id UUID NOT NULL,
    project_id UUID NOT NULL,
    user_id UUID NOT NULL,
    accepted BOOLEAN NOT NULL DEFAULT false,
    PRIMARY KEY (conversation_id, user_id),
    FOREIGN KEY (conversation_id, project_id) REFERENCES conversations(id, project_id) ON DELETE CASCADE,
    FOREIGN KEY (project_id, user_id) REFERENCES project_members(project_id, user_id) ON DELETE CASCADE
);
CREATE INDEX IF NOT EXISTS ix_conversation_invitations_inbox ON conversation_invitations(project_id, user_id);

CREATE TABLE IF NOT EXISTS conversation_document_versions (
    conversation_id UUID NOT NULL REFERENCES conversations(id) ON DELETE CASCADE,
    version BIGINT NOT NULL CHECK (version > 0),
    content TEXT NOT NULL CHECK (char_length(content) <= 32000),
    author_id UUID NOT NULL REFERENCES users(id),
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (conversation_id, version)
);

CREATE TABLE IF NOT EXISTS conversation_proposals (
    id UUID PRIMARY KEY,
    conversation_id UUID NOT NULL REFERENCES conversations(id) ON DELETE CASCADE,
    base_version BIGINT NOT NULL CHECK (base_version >= 0),
    content TEXT NOT NULL CHECK (char_length(content) <= 32000),
    author_id UUID NOT NULL REFERENCES users(id),
    status TEXT NOT NULL DEFAULT 'pending' CHECK (status IN ('pending', 'accepted', 'rejected')),
    reminded_at TIMESTAMPTZ,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now()
);
CREATE INDEX IF NOT EXISTS ix_conversation_proposals_room ON conversation_proposals(conversation_id, created_at DESC);
CREATE INDEX IF NOT EXISTS ix_conversation_proposals_remind ON conversation_proposals(created_at)
    WHERE status='pending' AND reminded_at IS NULL;

CREATE TABLE IF NOT EXISTS project_room_plugins (
    project_id UUID NOT NULL REFERENCES projects(id) ON DELETE CASCADE,
    plugin_id TEXT NOT NULL CHECK (plugin_id IN ('doc-stats', 'review-reminder')),
    enabled BOOLEAN NOT NULL DEFAULT false,
    PRIMARY KEY (project_id, plugin_id)
);

CREATE TABLE IF NOT EXISTS conversation_plugin_grants (
    conversation_id UUID NOT NULL,
    project_id UUID NOT NULL,
    plugin_id TEXT NOT NULL,
    PRIMARY KEY (conversation_id, plugin_id),
    FOREIGN KEY (conversation_id, project_id) REFERENCES conversations(id, project_id) ON DELETE CASCADE,
    FOREIGN KEY (project_id, plugin_id) REFERENCES project_room_plugins(project_id, plugin_id) ON DELETE CASCADE
);

INSERT INTO schema_migrations(version) VALUES ('012_room_workspace')
ON CONFLICT (version) DO NOTHING;

COMMIT;
