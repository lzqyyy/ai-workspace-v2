BEGIN;

ALTER TABLE project_room_plugins ADD COLUMN IF NOT EXISTS handler TEXT;
UPDATE project_room_plugins SET handler=plugin_id WHERE handler IS NULL;

CREATE TABLE IF NOT EXISTS conversation_member_plugin_grants (
    conversation_id UUID NOT NULL,
    project_id UUID NOT NULL,
    plugin_id TEXT NOT NULL,
    user_id UUID NOT NULL,
    PRIMARY KEY (conversation_id, plugin_id, user_id),
    FOREIGN KEY (conversation_id, project_id) REFERENCES conversations(id, project_id) ON DELETE CASCADE,
    FOREIGN KEY (project_id, user_id) REFERENCES project_members(project_id, user_id) ON DELETE CASCADE,
    FOREIGN KEY (project_id, plugin_id) REFERENCES project_room_plugins(project_id, plugin_id) ON DELETE CASCADE
);

INSERT INTO conversation_member_plugin_grants(conversation_id,project_id,plugin_id,user_id)
SELECT g.conversation_id,g.project_id,'doc-stats',g.user_id
FROM conversation_doc_stats_grants g JOIN project_room_plugins p USING(project_id)
WHERE p.plugin_id='doc-stats' AND NOT EXISTS (
    SELECT 1 FROM schema_migrations WHERE version='018_member_room_plugin_grants'
)
ON CONFLICT DO NOTHING;

DELETE FROM conversation_plugin_grants WHERE plugin_id='room-digest';

INSERT INTO schema_migrations(version) VALUES ('018_member_room_plugin_grants') ON CONFLICT DO NOTHING;

COMMIT;
