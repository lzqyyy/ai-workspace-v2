"""Run against isolated Core instances with REVIEW_REMINDER_AGE_SECONDS=0."""
import os
import time
from uuid import uuid4

from e2e import Client, login
from room_extensions import expect_error


def main():
    owner, editor = Client(), Client()
    login(owner)
    editor_user = login(editor, "other")
    project = owner.request("POST", "/api/v1/projects", {"name": f"Room plugins {uuid4()}"})
    project_url = f"/api/v1/projects/{project['id']}"
    owner.request("POST", f"{project_url}/members", {"user_id": editor_user["id"], "role": "editor"})
    agent = owner.request("POST", "/api/v1/agents", {"name": "Reminder Agent"})
    owner.request("POST", f"{project_url}/agents", {"agent_id": agent["id"]})
    room = owner.request("POST", f"{project_url}/conversations",
                         {"agent_id": agent["id"], "title": "Private review", "visibility": "invited"})
    room_url = f"/api/v1/conversations/{room['id']}"
    workspace = f"{room_url}/workspace"

    def action(client, name, **fields):
        return client.request("POST", workspace, {"action": name, **fields})

    def chat():
        return owner.request("GET", f"{room_url}/messages")["items"]

    def wait_for_count(count):
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            if len(chat()) == count:
                return
            time.sleep(0.25)
        raise AssertionError(f"expected {count} chat reminders")

    catalog = {item["id"]: item for item in owner.request("GET", f"{project_url}/room-plugins")["items"]}
    assert catalog["room-digest"]["permission"] == "room.read"
    for plugin in ("room-digest", "review-reminder"):
        endpoint = f"{project_url}/room-plugins/{plugin}"
        owner.request("POST", endpoint, {"action": "install"})
        owner.request("POST", endpoint, {"action": "enable"})
    expect_error(owner, "POST", workspace, 403, "FORBIDDEN", {"action": "invoke_room_digest"})
    expect_error(owner, "POST", workspace, 400, "VALIDATION_FAILED", {"action": "grant_plugin", "plugin_id": "room-digest"})
    expect_error(owner, "POST", workspace, 403, "FORBIDDEN",
                 {"action": "grant_plugin", "plugin_id": "room-digest", "user_id": editor_user["id"]})
    expect_error(editor, "POST", workspace, 403, "FORBIDDEN", {"action": "invoke_room_digest"})
    action(owner, "invite", user_id=editor_user["id"])
    action(editor, "accept_invitation")
    expect_error(editor, "POST", workspace, 403, "FORBIDDEN", {"action": "invoke_room_digest"})
    action(owner, "grant_plugin", plugin_id="room-digest", user_id=editor_user["id"])
    assert "room-digest" in editor.request("GET", workspace)["callable_plugins"]
    assert editor.request("GET", workspace)["plugin_member_grants"] == {}
    assert owner.request("GET", workspace)["plugin_member_grants"]["room-digest"] == [editor_user["id"]]
    expect_error(owner, "POST", workspace, 403, "FORBIDDEN", {"action": "invoke_room_digest"})
    assert action(editor, "invoke_room_digest")["room_digest"]["messages"] == 0
    alias = os.environ.get("ROOM_PLUGIN_ALIAS")
    if alias:
        assert "bad-plugin" not in catalog
        assert catalog[alias]["handler"] == "room-digest"
        endpoint = f"{project_url}/room-plugins/{alias}"
        for operation in ("install", "enable"):
            owner.request("POST", endpoint, {"action": operation})
        expect_error(editor, "POST", workspace, 403, "FORBIDDEN", {"action": "invoke_plugin", "plugin_id": alias})
        action(owner, "grant_plugin", plugin_id=alias, user_id=editor_user["id"])
        assert action(editor, "invoke_plugin", plugin_id=alias)["room_digest"]["messages"] == 0
        expect_error(editor, "POST", workspace, 400, "VALIDATION_FAILED",
                     {"action": "invoke_plugin", "plugin_id": alias, "handler": "doc-stats"})
    expect_error(editor, "POST", workspace, 403, "FORBIDDEN",
                 {"action": "authorize_review_agent", "enabled": True})
    expect_error(editor, "POST", workspace, 403, "FORBIDDEN",
                 {"action": "set_review_quiet_window", "quiet_seconds": 0})
    action(owner, "set_review_quiet_window", quiet_seconds=1800)
    action(owner, "authorize_review_agent", enabled=True)
    action(owner, "grant_plugin", plugin_id="review-reminder")
    for content in ("First proposal", "Second proposal"):
        action(editor, "propose", base_version=0, content=content)
    wait_for_count(1)
    time.sleep(6)
    assert len(chat()) == 1, "quiet window allowed another reminder"
    action(owner, "set_review_quiet_window", quiet_seconds=0)
    wait_for_count(2)
    assert all(message["sender_id"] == agent["id"] and message["run_id"] is None for message in chat())
    digest = action(editor, "invoke_room_digest")["room_digest"]
    assert digest["messages"] == digest["pending_proposals"] == 2
    assert digest["participants"][0]["name"] == "Reminder Agent"
    time.sleep(6)
    assert len(chat()) == 2, "proposal reminders were duplicated"
    owner.request("POST", f"{project_url}/room-plugins/room-digest", {"action": "disable"})
    expect_error(editor, "POST", workspace, 403, "FORBIDDEN", {"action": "invoke_room_digest"})
    owner.request("POST", f"{project_url}/room-plugins/room-digest", {"action": "enable"})
    assert action(editor, "invoke_room_digest")["room_digest"]["messages"] == 2
    action(owner, "revoke_plugin", plugin_id="room-digest", user_id=editor_user["id"])
    expect_error(editor, "POST", workspace, 403, "FORBIDDEN", {"action": "invoke_room_digest"})
    action(owner, "grant_plugin", plugin_id="room-digest", user_id=editor_user["id"])
    action(owner, "revoke_invitation", user_id=editor_user["id"])
    action(owner, "invite", user_id=editor_user["id"])
    action(editor, "accept_invitation")
    expect_error(editor, "POST", workspace, 403, "FORBIDDEN", {"action": "invoke_room_digest"})
    print("room plugins: PASS")


if __name__ == "__main__":
    main()
