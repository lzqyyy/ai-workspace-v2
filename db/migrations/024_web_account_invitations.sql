BEGIN;

CREATE TABLE IF NOT EXISTS web_account_bootstrap (
    singleton BOOLEAN PRIMARY KEY CHECK (singleton),
    completed_at TIMESTAMPTZ
);
INSERT INTO web_account_bootstrap(singleton) VALUES (true) ON CONFLICT DO NOTHING;

CREATE TABLE IF NOT EXISTS project_account_invitations (
    id UUID PRIMARY KEY,
    project_id UUID NOT NULL REFERENCES projects(id) ON DELETE CASCADE,
    username TEXT NOT NULL CHECK (username ~ '^[a-z0-9][a-z0-9_.-]{2,79}$'),
    role TEXT NOT NULL CHECK (role IN ('editor', 'viewer')),
    issuer_id UUID NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    code_hash TEXT NOT NULL UNIQUE CHECK (code_hash ~ '^[a-f0-9]{64}$'),
    expires_at TIMESTAMPTZ NOT NULL,
    UNIQUE (project_id, username)
);

INSERT INTO schema_migrations(version) VALUES ('024_web_account_invitations') ON CONFLICT DO NOTHING;
COMMIT;
