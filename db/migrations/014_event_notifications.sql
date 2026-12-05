BEGIN;

CREATE OR REPLACE FUNCTION notify_workspace_event() RETURNS trigger
LANGUAGE plpgsql AS $$
BEGIN
    IF TG_TABLE_NAME = 'run_events' THEN
        PERFORM pg_notify('workspace_events', 'run:' || NEW.run_id::text);
    ELSE
        PERFORM pg_notify('workspace_events', 'conversation:' || NEW.conversation_id::text);
    END IF;
    RETURN NULL;
END;
$$;

DROP TRIGGER IF EXISTS notify_workspace_event ON run_events;
CREATE TRIGGER notify_workspace_event AFTER INSERT ON run_events
FOR EACH ROW EXECUTE FUNCTION notify_workspace_event();

DROP TRIGGER IF EXISTS notify_workspace_event ON conversation_events;
CREATE TRIGGER notify_workspace_event AFTER INSERT ON conversation_events
FOR EACH ROW EXECUTE FUNCTION notify_workspace_event();

INSERT INTO schema_migrations(version) VALUES ('014_event_notifications')
ON CONFLICT (version) DO NOTHING;

COMMIT;
