BEGIN;

CREATE TABLE IF NOT EXISTS conversation_doc_stats_grants (
    conversation_id UUID NOT NULL,
    project_id UUID NOT NULL,
    user_id UUID NOT NULL,
    PRIMARY KEY (conversation_id, user_id),
    FOREIGN KEY (conversation_id, project_id) REFERENCES conversations(id, project_id) ON DELETE CASCADE,
    FOREIGN KEY (project_id, user_id) REFERENCES project_members(project_id, user_id) ON DELETE CASCADE
);

DELETE FROM conversation_plugin_grants WHERE plugin_id='doc-stats';

INSERT INTO schema_migrations(version) VALUES ('013_member_doc_stats_grants')
ON CONFLICT (version) DO NOTHING;

COMMIT;
