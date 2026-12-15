BEGIN;

CREATE TABLE IF NOT EXISTS candidate_pool_grants (
    project_id UUID REFERENCES projects(id),
    pool VARCHAR(64) NOT NULL,
    PRIMARY KEY (project_id, pool)
);

CREATE TABLE IF NOT EXISTS candidate_profiles (
    id UUID PRIMARY KEY,
    pool VARCHAR(64) NOT NULL,
    user_id UUID NOT NULL REFERENCES users(id),
    kind TEXT NOT NULL CHECK(kind IN ('human','agent','resource')),
    agent_id UUID REFERENCES agents(id),
    label VARCHAR(120) NOT NULL,
    tag VARCHAR(48) NOT NULL,
    evidence VARCHAR(500) NOT NULL,
    hours INTEGER CHECK(hours BETWEEN 1 AND 168),
    mode TEXT NOT NULL CHECK(mode IN ('remote','onsite','either')),
    terms VARCHAR(500) NOT NULL,
    school VARCHAR(80) NOT NULL,
    city VARCHAR(80) NOT NULL,
    contact VARCHAR(300) NOT NULL,
    verification TEXT NOT NULL CHECK(verification IN ('campus','community')),
    verification_source VARCHAR(120) NOT NULL,
    status TEXT NOT NULL DEFAULT 'invited' CHECK(status IN ('invited','published','withdrawn','disabled')),
    share_school BOOLEAN NOT NULL DEFAULT false,
    share_city BOOLEAN NOT NULL DEFAULT false,
    revision INTEGER NOT NULL DEFAULT 1,
    CHECK((kind='agent')=(agent_id IS NOT NULL)),
    CHECK((kind='resource')=(contact<>''))
);
CREATE UNIQUE INDEX IF NOT EXISTS ux_candidate_identity ON candidate_profiles
    (pool,user_id,kind,agent_id,tag,(CASE WHEN kind='resource' THEN label ELSE '' END)) NULLS NOT DISTINCT;
CREATE INDEX IF NOT EXISTS ix_candidate_profile_user ON candidate_profiles(user_id);
CREATE INDEX IF NOT EXISTS ix_candidate_search ON candidate_profiles(pool,tag) WHERE status='published';

CREATE TABLE IF NOT EXISTS candidate_matches (
    id UUID PRIMARY KEY,
    project_id UUID NOT NULL REFERENCES projects(id),
    owner_id UUID NOT NULL REFERENCES users(id),
    client_request_id UUID NOT NULL,
    UNIQUE(project_id,owner_id,client_request_id),
    gap_id UUID NOT NULL,
    version INTEGER NOT NULL,
    pool VARCHAR(64) NOT NULL,
    filters JSONB NOT NULL,
    rule_version INTEGER NOT NULL DEFAULT 1,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    revoked BOOLEAN NOT NULL DEFAULT false,
    FOREIGN KEY (gap_id,version) REFERENCES capability_gap_versions(gap_id,version)
);
CREATE INDEX IF NOT EXISTS ix_candidate_matches_project ON candidate_matches(project_id,owner_id);

CREATE TABLE IF NOT EXISTS candidate_results (
    match_id UUID REFERENCES candidate_matches(id),
    profile_id UUID REFERENCES candidate_profiles(id),
    revision INTEGER NOT NULL,
    position INTEGER NOT NULL,
    reasons JSONB NOT NULL,
    shown BOOLEAN NOT NULL DEFAULT false,
    PRIMARY KEY (match_id,profile_id),
    UNIQUE (match_id,position)
);
CREATE INDEX IF NOT EXISTS ix_candidate_shown ON candidate_results(profile_id) WHERE shown;

CREATE TABLE IF NOT EXISTS candidate_contacts (
    id UUID PRIMARY KEY,
    match_id UUID NOT NULL,
    profile_id UUID NOT NULL,
    brief VARCHAR(500) NOT NULL,
    capability VARCHAR(200) NOT NULL,
    closed BOOLEAN NOT NULL DEFAULT false,
    exited BOOLEAN NOT NULL DEFAULT false,
    FOREIGN KEY (match_id,profile_id) REFERENCES candidate_results(match_id,profile_id),
    UNIQUE (match_id,profile_id)
);
CREATE TABLE IF NOT EXISTS candidate_notes (
    seq BIGSERIAL PRIMARY KEY,
    contact_id UUID NOT NULL REFERENCES candidate_contacts(id),
    sender_id UUID NOT NULL REFERENCES users(id),
    client_request_id UUID NOT NULL,
    body VARCHAR(2000) NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    UNIQUE(contact_id,sender_id,client_request_id)
);
CREATE INDEX IF NOT EXISTS ix_candidate_notes_contact ON candidate_notes(contact_id,seq);

CREATE OR REPLACE VIEW eligible_candidates AS
SELECT c.* FROM candidate_profiles c JOIN users u ON u.id=c.user_id
WHERE c.status='published' AND u.status='active'
AND (c.kind<>'agent' OR EXISTS (
    SELECT 1 FROM agents a WHERE a.id=c.agent_id AND a.owner_id=c.user_id AND a.status='active'
));

CREATE OR REPLACE VIEW candidate_threads AS
SELECT t.*,m.project_id,m.owner_id,c.user_id,
       (t.closed OR p.status<>'active' OR NOT EXISTS
        (SELECT 1 FROM eligible_candidates e WHERE e.id=c.id)) AS read_only
FROM candidate_contacts t JOIN candidate_matches m ON m.id=t.match_id
JOIN projects p ON p.id=m.project_id
JOIN candidate_profiles c ON c.id=t.profile_id
JOIN project_members pm ON pm.project_id=m.project_id AND pm.user_id=m.owner_id AND pm.role='owner'
JOIN users u ON u.id=m.owner_id AND u.status='active'
JOIN candidate_pool_grants g ON g.project_id=m.project_id AND g.pool=m.pool
WHERE NOT t.exited AND NOT m.revoked;

INSERT INTO schema_migrations(version) VALUES ('027_candidate_matching') ON CONFLICT DO NOTHING;
COMMIT;
