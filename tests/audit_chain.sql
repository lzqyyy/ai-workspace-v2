\set ON_ERROR_STOP on
BEGIN;

DO $$
DECLARE
    event_id BIGINT;
    next_event_id BIGINT;
    seq BIGINT;
    diagnostic RECORD;
    saved_head audit_chain_head%ROWTYPE;
BEGIN
    IF NOT verify_audit_chain() THEN
        RAISE EXCEPTION 'existing audit records did not verify';
    END IF;
    INSERT INTO audit_events(actor_type,action,resource_type,result,request_id)
    VALUES ('system','chain.test','system','success','audit-chain-test') RETURNING id,chain_seq INTO event_id,seq;
    INSERT INTO audit_events(actor_type,action,resource_type,result,request_id)
    VALUES ('system','chain.test','system','success','audit-chain-next') RETURNING id INTO next_event_id;
    IF NOT verify_audit_chain() THEN
        RAISE EXCEPTION 'append did not verify';
    END IF;
    UPDATE audit_events SET result = 'failure' WHERE id = event_id;
    SELECT * INTO diagnostic FROM audit_chain_diagnostics();
    IF diagnostic.reason IS DISTINCT FROM 'hash_mismatch' OR diagnostic.event_id IS DISTINCT FROM event_id
        OR diagnostic.break_seq IS DISTINCT FROM seq OR verify_audit_chain() THEN
        RAISE EXCEPTION 'edited event did not produce the expected diagnostic';
    END IF;
    UPDATE audit_events SET result = 'success' WHERE id = event_id;
    SELECT * INTO STRICT saved_head FROM audit_chain_head WHERE singleton;
    UPDATE audit_chain_head SET hash = decode(repeat('ff', 32), 'hex') WHERE singleton;
    IF (SELECT reason FROM audit_chain_diagnostics()) IS DISTINCT FROM 'head_mismatch' OR verify_audit_chain() THEN
        RAISE EXCEPTION 'edited chain head was accepted';
    END IF;
    DELETE FROM audit_chain_head WHERE singleton;
    IF (SELECT reason FROM audit_chain_diagnostics()) IS DISTINCT FROM 'head_missing' OR verify_audit_chain() THEN
        RAISE EXCEPTION 'missing chain head was accepted';
    END IF;
    INSERT INTO audit_chain_head VALUES (saved_head.singleton, saved_head.seq, saved_head.hash);
    DELETE FROM audit_events WHERE id = event_id;
    SELECT * INTO diagnostic FROM audit_chain_diagnostics();
    IF diagnostic.reason IS DISTINCT FROM 'sequence_gap' OR diagnostic.event_id IS DISTINCT FROM next_event_id
        OR diagnostic.break_seq IS DISTINCT FROM seq OR verify_audit_chain() THEN
        RAISE EXCEPTION 'missing middle event did not produce the expected diagnostic';
    END IF;
    DELETE FROM audit_events WHERE id = next_event_id;
    SELECT * INTO diagnostic FROM audit_chain_diagnostics();
    IF diagnostic.reason IS DISTINCT FROM 'tail_missing' OR diagnostic.event_id IS NOT NULL
        OR diagnostic.break_seq IS DISTINCT FROM seq OR verify_audit_chain() THEN
        RAISE EXCEPTION 'deleted tail did not produce the expected diagnostic';
    END IF;
END;
$$;

ROLLBACK;
