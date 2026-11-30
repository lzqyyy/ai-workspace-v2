-- H05 P1 + T1: one editable draft and immutable confirmed snapshots.
-- Matching and candidate communication will reference (gap_id, version).
BEGIN;

CREATE TABLE IF NOT EXISTS capability_gaps (
    id UUID PRIMARY KEY,
    project_id UUID NOT NULL REFERENCES projects(id) ON DELETE CASCADE,
    capability VARCHAR(200) NOT NULL,
    related_deliverable VARCHAR(500),
    timeframe VARCHAR(200),
    priority VARCHAR(20) NOT NULL DEFAULT 'medium'
        CHECK (priority IN ('low', 'medium', 'high', 'critical')),
    acceptance_criteria TEXT NOT NULL,
    source VARCHAR(20) NOT NULL DEFAULT 'manual'
        CHECK (source IN ('manual', 'model')),
    draft_revision INTEGER NOT NULL DEFAULT 1 CHECK (draft_revision > 0),
    confirmed_version INTEGER NOT NULL DEFAULT 0 CHECK (confirmed_version >= 0),
    confirmed_draft_revision INTEGER NOT NULL DEFAULT 0
        CHECK (confirmed_draft_revision >= 0 AND confirmed_draft_revision <= draft_revision),
    created_by_user_id UUID NOT NULL REFERENCES users(id),
    updated_by_user_id UUID NOT NULL REFERENCES users(id),
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX IF NOT EXISTS ix_capability_gaps_project
    ON capability_gaps(project_id, created_at, id);

CREATE TABLE IF NOT EXISTS capability_gap_versions (
    gap_id UUID NOT NULL REFERENCES capability_gaps(id) ON DELETE CASCADE,
    version INTEGER NOT NULL CHECK (version > 0),
    draft_revision INTEGER NOT NULL CHECK (draft_revision > 0),
    capability VARCHAR(200) NOT NULL,
    related_deliverable VARCHAR(500),
    timeframe VARCHAR(200),
    priority VARCHAR(20) NOT NULL
        CHECK (priority IN ('low', 'medium', 'high', 'critical')),
    acceptance_criteria TEXT NOT NULL,
    source VARCHAR(20) NOT NULL CHECK (source IN ('manual', 'model')),
    confirmed_by_user_id UUID NOT NULL REFERENCES users(id),
    confirmed_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    PRIMARY KEY (gap_id, version)
);

INSERT INTO schema_migrations(version) VALUES ('011_capability_gap_versions')
ON CONFLICT (version) DO NOTHING;

COMMIT;
