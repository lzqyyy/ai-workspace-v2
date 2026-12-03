BEGIN;

CREATE TABLE IF NOT EXISTS request_rate_limits (
    scope_key TEXT NOT NULL,
    minute BIGINT NOT NULL,
    hits INTEGER NOT NULL,
    PRIMARY KEY (scope_key, minute)
);
CREATE INDEX IF NOT EXISTS ix_request_rate_minute ON request_rate_limits(minute);

ALTER TABLE audit_events
    ADD COLUMN IF NOT EXISTS chain_seq BIGINT UNIQUE,
    ADD COLUMN IF NOT EXISTS chain_hash BYTEA;

CREATE TABLE IF NOT EXISTS audit_chain_head (
    singleton BOOLEAN PRIMARY KEY CHECK (singleton),
    seq BIGINT NOT NULL,
    hash BYTEA NOT NULL
);
INSERT INTO audit_chain_head VALUES (true, 0, decode(repeat('00', 32), 'hex'))
ON CONFLICT DO NOTHING;

CREATE OR REPLACE FUNCTION audit_chain_digest(previous BYTEA, event audit_events)
RETURNS BYTEA LANGUAGE sql STABLE SET timezone = 'UTC' AS $$
    SELECT sha256(previous || convert_to(jsonb_build_object(
        'id', event.id, 'actor_type', event.actor_type, 'actor_id', event.actor_id,
        'action', event.action, 'resource_type', event.resource_type, 'resource_id', event.resource_id,
        'result', event.result, 'request_id', event.request_id, 'metadata_jsonb', event.metadata_jsonb,
        'created_at', event.created_at, 'chain_seq', event.chain_seq
    )::text, 'UTF8'));
$$;

CREATE OR REPLACE FUNCTION append_audit_chain(event audit_events)
RETURNS audit_events LANGUAGE plpgsql AS $$
DECLARE
    head audit_chain_head%ROWTYPE;
BEGIN
    SELECT * INTO STRICT head FROM audit_chain_head WHERE singleton FOR UPDATE;
    event.chain_seq := head.seq + 1;
    event.chain_hash := audit_chain_digest(head.hash, event);
    UPDATE audit_chain_head SET seq = event.chain_seq, hash = event.chain_hash WHERE singleton;
    RETURN event;
END;
$$;

DO $$
DECLARE
    event audit_events%ROWTYPE;
BEGIN
    FOR event IN SELECT * FROM audit_events WHERE chain_seq IS NULL ORDER BY id LOOP
        event := append_audit_chain(event);
        UPDATE audit_events SET chain_seq = event.chain_seq, chain_hash = event.chain_hash
        WHERE id = event.id;
    END LOOP;
END;
$$;

ALTER TABLE audit_events ALTER COLUMN chain_seq SET NOT NULL, ALTER COLUMN chain_hash SET NOT NULL;

CREATE OR REPLACE FUNCTION seal_audit_event()
RETURNS trigger LANGUAGE plpgsql AS $$
BEGIN
    RETURN append_audit_chain(NEW);
END;
$$;
CREATE OR REPLACE TRIGGER seal_audit_event BEFORE INSERT ON audit_events
FOR EACH ROW EXECUTE FUNCTION seal_audit_event();

CREATE OR REPLACE FUNCTION verify_audit_chain()
RETURNS BOOLEAN LANGUAGE plpgsql STABLE AS $$
DECLARE
    event audit_events%ROWTYPE;
    previous BYTEA := decode(repeat('00', 32), 'hex');
    expected_seq BIGINT := 0;
BEGIN
    FOR event IN SELECT * FROM audit_events ORDER BY chain_seq LOOP
        expected_seq := expected_seq + 1;
        IF event.chain_seq <> expected_seq OR event.chain_hash <> audit_chain_digest(previous, event) THEN
            RETURN false;
        END IF;
        previous := event.chain_hash;
    END LOOP;
    RETURN EXISTS (SELECT 1 FROM audit_chain_head
                   WHERE singleton AND seq = expected_seq AND hash = previous);
END;
$$;

INSERT INTO schema_migrations(version) VALUES ('015_request_limits_audit_chain')
ON CONFLICT DO NOTHING;

COMMIT;
