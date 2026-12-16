BEGIN;

ALTER TABLE candidate_contacts
    ADD COLUMN IF NOT EXISTS gap_snapshot JSONB NOT NULL DEFAULT '{}',
    ADD COLUMN IF NOT EXISTS ended BOOLEAN NOT NULL DEFAULT false,
    ADD COLUMN IF NOT EXISTS read_until TIMESTAMPTZ;

-- Recover the first withdrawal after each legacy contact, not the migration date.
UPDATE candidate_contacts t SET read_until = (
    SELECT min(a.created_at) + interval '720 hours'
    FROM audit_events a
    WHERE a.action='candidate.withdraw' AND a.result='success' AND a.resource_id=t.profile_id::text
      AND a.created_at >= (SELECT min(n.created_at) FROM candidate_notes n WHERE n.contact_id=t.id)
) WHERE t.closed AND t.read_until IS NULL;

CREATE OR REPLACE VIEW candidate_threads AS
SELECT t.id,t.match_id,t.profile_id,t.brief,t.capability,t.closed,t.exited,m.project_id,m.owner_id,c.user_id,
       (t.closed OR p.status<>'active' OR NOT EXISTS
        (SELECT 1 FROM eligible_candidates e WHERE e.id=c.id)) AS read_only,
       t.gap_snapshot,t.ended,t.read_until,m.pool
FROM candidate_contacts t JOIN candidate_matches m ON m.id=t.match_id
JOIN projects p ON p.id=m.project_id
JOIN candidate_profiles c ON c.id=t.profile_id
JOIN project_members pm ON pm.project_id=m.project_id AND pm.user_id=m.owner_id AND pm.role='owner'
JOIN users u ON u.id=m.owner_id AND u.status='active'
JOIN candidate_pool_grants g ON g.project_id=m.project_id AND g.pool=m.pool
WHERE NOT t.exited AND NOT m.revoked AND (t.read_until IS NULL OR t.read_until>statement_timestamp());

-- A revision invalidates an account snapshot. No private data is replayed.
CREATE TABLE IF NOT EXISTS candidate_inbox_revisions (
    user_id UUID PRIMARY KEY REFERENCES users(id),
    revision BIGINT NOT NULL
);

CREATE OR REPLACE FUNCTION notify_candidate_inbox(contacts uuid[]) RETURNS void LANGUAGE sql AS $$
    WITH changed AS (
        INSERT INTO candidate_inbox_revisions(user_id,revision)
        SELECT DISTINCT unnest(ARRAY[owner_id,user_id]),1 FROM candidate_threads
        WHERE id=ANY(contacts) ORDER BY 1
        ON CONFLICT(user_id) DO UPDATE SET revision=candidate_inbox_revisions.revision+1
        RETURNING user_id
    )
    SELECT pg_notify('workspace_events','candidate:' || user_id::text) FROM changed
$$;

INSERT INTO schema_migrations(version) VALUES ('028_candidate_contacts') ON CONFLICT DO NOTHING;
COMMIT;
