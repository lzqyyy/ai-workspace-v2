\set ON_ERROR_STOP on
BEGIN;

DO $$
DECLARE
    event_id BIGINT;
BEGIN
    IF NOT verify_audit_chain() THEN
        RAISE EXCEPTION 'existing audit records did not verify';
    END IF;
    INSERT INTO audit_events(actor_type,action,resource_type,result,request_id)
    VALUES ('system','chain.test','system','success','audit-chain-test') RETURNING id INTO event_id;
    IF NOT verify_audit_chain() THEN
        RAISE EXCEPTION 'append did not verify';
    END IF;
    UPDATE audit_events SET result = 'failure' WHERE id = event_id;
    IF verify_audit_chain() THEN
        RAISE EXCEPTION 'edited event was accepted';
    END IF;
    DELETE FROM audit_events WHERE id = event_id;
    IF verify_audit_chain() THEN
        RAISE EXCEPTION 'deleted tail was accepted';
    END IF;
END;
$$;

ROLLBACK;
