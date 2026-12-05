from uuid import uuid4

from e2e import Client, login
from room_extensions import expect_error


def main():
    owner, editor = Client(), Client()
    login(owner)
    editor_id = login(editor, "other")["id"]
    project = owner.request("POST", "/api/v1/projects", {"name": f"Room roles {uuid4()}"})
    project_path = f"/api/v1/projects/{project['id']}"
    owner.request("POST", f"{project_path}/members", {"user_id": editor_id, "role": "editor"})
    agent = owner.request("POST", "/api/v1/agents", {"name": "Review Agent"})
    owner.request("POST", f"{project_path}/agents", {"agent_id": agent['id']})
    rooms = [owner.request("POST", f"{project_path}/conversations", {"agent_id": agent['id'], "title": title})
             for title in ("Roles", "Other room")]
    path, other = [f"/api/v1/conversations/{room['id']}/workspace" for room in rooms]

    def action(client, name, **fields):
        return client.request("POST", path, {"action": name, **fields})

    own = action(editor, "propose", base_version=0, content="Editor draft")
    expect_error(editor, "POST", path, 403, "FORBIDDEN", {"action": "accept_proposal", "proposal_id": own['id']})
    manager = action(owner, "propose", base_version=0, content="Owner draft")
    assert action(editor, "accept_proposal", proposal_id=manager['id'])["version"] == 1

    action(owner, "set_room_role", user_id=editor_id, room_role="viewer")
    assert editor.request("GET", path)["room_role"] == "viewer"
    assert editor.request("GET", other)["room_role"] == "editor"
    expect_error(editor, "POST", path, 403, "FORBIDDEN", {"action": "save_document", "base_version": 1, "content": "Denied"})
    chat = f"/api/v1/conversations/{rooms[0]['id']}/chat"
    expect_error(editor, "POST", chat, 403, "FORBIDDEN", {"client_request_id": str(uuid4()), "content": "Denied"})
    action(owner, "grant_resource", user_id=editor_id, resource_scope="doc.write")
    assert action(editor, "save_document", base_version=1, content="Resource grant")["version"] == 2
    assert not editor.request("GET", path)["can_review"]
    action(owner, "revoke_resource", user_id=editor_id, resource_scope="doc.write")
    assert not editor.request("GET", path)["can_write_document"]

    invited = owner.request("POST", f"{project_path}/conversations",
                            {"agent_id": agent['id'], "title": "Invited", "visibility": "invited"})
    private = f"/api/v1/conversations/{invited['id']}/workspace"
    grant = {"action": "grant_resource", "user_id": editor_id, "resource_scope": "room.read"}
    expect_error(editor, "GET", private, 403, "FORBIDDEN")
    owner.request("POST", private, grant)
    assert editor.request("GET", private)["room_role"] == "viewer"
    owner.request("POST", private, dict(grant, action="revoke_resource"))
    expect_error(editor, "GET", private, 403, "FORBIDDEN")
    print("room roles, scoped grants and independent review: PASS")


if __name__ == "__main__":
    main()
