"""Verify room-scoped statistics and review of proposals older than the version list."""
from uuid import uuid4

from e2e import Client, login
from room_extensions import expect_error


def main():
    owner, editor = Client(), Client()
    login(owner)
    editor_user = login(editor, "other")
    project = owner.request("POST", "/api/v1/projects", {"name": f"Document review {uuid4()}"})
    project_url = f"/api/v1/projects/{project['id']}"
    owner.request("POST", f"{project_url}/members", {"user_id": editor_user["id"], "role": "editor"})
    agent = owner.request("POST", "/api/v1/agents", {"name": "Document review agent"})
    owner.request("POST", f"{project_url}/agents", {"agent_id": agent["id"]})
    room = owner.request("POST", f"{project_url}/conversations", {"agent_id": agent["id"], "title": "Review"})
    workspace = f"/api/v1/conversations/{room['id']}/workspace"

    def action(client, name, **fields):
        return client.request("POST", workspace, {"action": name, **fields})

    content = "# 标题\r\n正文😀\r\n- [ ] 检查\r\nTODO 待办"
    action(owner, "save_document", base_version=0, content=content)
    proposal = action(editor, "propose", base_version=1, content="# 新标题\n更新正文")
    plugin = f"{project_url}/room-plugins/doc-stats"
    owner.request("POST", plugin, {"action": "install"})
    owner.request("POST", plugin, {"action": "enable"})
    action(owner, "grant_plugin", plugin_id="doc-stats", user_id=editor_user["id"])
    expect_error(owner, "POST", workspace, 403, "FORBIDDEN", {"action": "invoke_doc_stats"})
    assert action(editor, "invoke_doc_stats")["document_stats"] == {
        "characters": len(content), "lines": 4,
        "body_characters": len("正文😀- [ ] 检查TODO 待办"),
        "heading_count": 1, "headings": ["# 标题"],
        "todo_count": 2, "open_markers": ["- [ ] 检查", "TODO 待办"],
    }
    for version in range(1, 51):
        action(owner, "save_document", base_version=version, content=f"Revision {version + 1}")
    snapshot = editor.request("GET", workspace)
    assert "document_stats" not in snapshot
    assert len(snapshot["versions"]) == 50
    assert all(version["version"] != 1 for version in snapshot["versions"])
    card = next(card for card in snapshot["proposals"] if card["id"] == proposal["id"])
    assert card["base_content"] == content and card["base_version"] == 1
    expect_error(owner, "POST", workspace, 409, "CONFLICT",
                 {"action": "accept_proposal", "proposal_id": proposal["id"]})
    action(owner, "revoke_plugin", plugin_id="doc-stats", user_id=editor_user["id"])
    expect_error(editor, "POST", workspace, 403, "FORBIDDEN", {"action": "invoke_doc_stats"})
    print("document review: PASS")


if __name__ == "__main__":
    main()
