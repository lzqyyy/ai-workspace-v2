BEGIN;

CREATE TABLE IF NOT EXISTS conversation_member_roles (
    conversation_id UUID NOT NULL,
    project_id UUID NOT NULL,
    user_id UUID NOT NULL,
    role TEXT NOT NULL CHECK (role IN ('manager', 'editor', 'viewer')),
    PRIMARY KEY (conversation_id, user_id),
    FOREIGN KEY (conversation_id, project_id) REFERENCES conversations(id, project_id) ON DELETE CASCADE,
    FOREIGN KEY (project_id, user_id) REFERENCES project_members(project_id, user_id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS conversation_resource_grants (
    conversation_id UUID NOT NULL,
    project_id UUID NOT NULL,
    user_id UUID NOT NULL,
    scope TEXT NOT NULL CHECK (scope IN ('room.read', 'doc.write', 'doc.review')),
    PRIMARY KEY (conversation_id, user_id, scope),
    FOREIGN KEY (conversation_id, project_id) REFERENCES conversations(id, project_id) ON DELETE CASCADE,
    FOREIGN KEY (project_id, user_id) REFERENCES project_members(project_id, user_id) ON DELETE CASCADE
);

CREATE OR REPLACE FUNCTION workspace_room_role(p_conversation UUID, p_user UUID)
RETURNS TEXT LANGUAGE SQL STABLE AS $$
    SELECT CASE
        WHEN c.visibility='project' OR c.owner_id=p_user OR i.accepted THEN
            CASE WHEN pm.role='owner' THEN 'owner'
                 WHEN pm.role='viewer' THEN 'viewer'
                 WHEN c.owner_id=p_user THEN 'manager'
                 ELSE COALESCE(r.role, pm.role) END
        WHEN g.scope='room.read' THEN 'viewer'
        ELSE NULL
    END
    FROM conversations c
    JOIN project_members pm ON pm.project_id=c.project_id AND pm.user_id=p_user
    JOIN users u ON u.id=pm.user_id AND u.status='active'
    LEFT JOIN conversation_invitations i ON i.conversation_id=c.id AND i.user_id=p_user
    LEFT JOIN conversation_member_roles r ON r.conversation_id=c.id AND r.user_id=p_user
    LEFT JOIN conversation_resource_grants g ON g.conversation_id=c.id AND g.user_id=p_user AND g.scope='room.read'
    WHERE c.id=p_conversation
$$;

INSERT INTO schema_migrations(version) VALUES ('025_room_member_permissions') ON CONFLICT DO NOTHING;

COMMIT;
