BEGIN;

CREATE OR REPLACE FUNCTION audit_chain_diagnostics()
RETURNS TABLE(reason TEXT, break_seq BIGINT, event_id BIGINT)
LANGUAGE plpgsql STABLE AS $$
DECLARE
    event audit_events%ROWTYPE;
    head audit_chain_head%ROWTYPE;
    previous BYTEA := decode(repeat('00', 32), 'hex');
    expected_seq BIGINT := 0;
BEGIN
    FOR event IN SELECT * FROM audit_events ORDER BY chain_seq LOOP
        expected_seq := expected_seq + 1;
        IF event.chain_seq IS DISTINCT FROM expected_seq THEN
            RETURN QUERY SELECT 'sequence_gap'::TEXT, expected_seq, event.id;
            RETURN;
        END IF;
        IF event.chain_hash IS DISTINCT FROM audit_chain_digest(previous, event) THEN
            RETURN QUERY SELECT 'hash_mismatch'::TEXT, expected_seq, event.id;
            RETURN;
        END IF;
        previous := event.chain_hash;
    END LOOP;

    SELECT * INTO head FROM audit_chain_head WHERE singleton;
    IF NOT FOUND THEN
        RETURN QUERY SELECT 'head_missing'::TEXT, NULL::BIGINT, NULL::BIGINT;
    ELSIF head.seq > expected_seq THEN
        RETURN QUERY SELECT 'tail_missing'::TEXT, expected_seq + 1, NULL::BIGINT;
    ELSIF head.seq IS DISTINCT FROM expected_seq OR head.hash IS DISTINCT FROM previous THEN
        RETURN QUERY SELECT 'head_mismatch'::TEXT, NULL::BIGINT, NULL::BIGINT;
    ELSE
        RETURN QUERY SELECT NULL::TEXT, NULL::BIGINT, NULL::BIGINT;
    END IF;
END;
$$;

CREATE OR REPLACE FUNCTION verify_audit_chain()
RETURNS BOOLEAN LANGUAGE sql STABLE AS $$
    SELECT reason IS NULL FROM audit_chain_diagnostics();
$$;

INSERT INTO schema_migrations(version) VALUES ('019_audit_chain_diagnostics') ON CONFLICT DO NOTHING;

COMMIT;
