import os
import threading
import time
import uuid
from concurrent.futures import ThreadPoolExecutor

from conversation_realtime import read_conversation_events, read_live_events
from e2e import Client, login, send
from shared_conversation import expect_error


def main():
    owner, editor = Client(), Client()
    login(owner, "demo", "demo1234", origin="http://localhost:8080")
    editor_user = login(editor, "other", "demo1234", origin="http://127.0.0.1:8080")
    project = owner.request("POST", "/api/v1/projects", {"name": f"Room extensions {uuid.uuid4().hex[:8]}"})
    project_url = f"/api/v1/projects/{project['id']}"
    owner.request("POST", f"{project_url}/members", {"user_id": editor_user["id"], "role": "editor"})
    agent = owner.request("POST", "/api/v1/agents", {"name": "Room Test Agent"})
    owner.request("POST", f"{project_url}/agents", {"agent_id": agent["id"]})
    conversations = f"{project_url}/conversations"
    shared = owner.request("POST", conversations, {"agent_id": agent["id"], "title": "Shared"})
    private = owner.request("POST", conversations, {
        "agent_id": agent["id"], "title": "Private", "visibility": "invited",
    })
    room = f"/api/v1/conversations/{private['id']}"
    workspace = f"{room}/workspace"

    def action(client, name, **fields):
        return client.request("POST", workspace, {"action": name, **fields})

    assert [item["id"] for item in editor.request("GET", conversations)["items"]] == [shared["id"]]
    assert editor.request("GET", f"/api/v1/conversations/{shared['id']}/workspace")["document"]["version"] == 0
    expect_error(owner, "POST", conversations, 400, "VALIDATION_FAILED", {
        "agent_id": agent["id"], "title": "Invalid public mode", "visibility": "public",
    })
    code_room = owner.request("POST", conversations, {
        "agent_id": agent["id"], "title": "Code invitation", "visibility": "invited",
    })
    code_workspace = f"/api/v1/conversations/{code_room['id']}/workspace"
    inbox = f"{project_url}/room-invitations"
    target = {"user_id": editor_user["id"]}
    issue = {"action": "issue_invitation_code", **target}
    first = owner.request("POST", code_workspace, issue)
    assert len(first["code"]) == 64 and first["code_expires_at"].endswith("Z")
    assert editor.request("GET", inbox)["items"] == []
    expect_error(editor, "GET", code_workspace, 403, "FORBIDDEN")
    expect_error(editor, "POST", code_workspace, 403, "FORBIDDEN", {"action": "accept_invitation"})
    expect_error(owner, "POST", inbox, 403, "FORBIDDEN", {"code": first["code"]})
    owner.request("POST", code_workspace, {"action": "revoke_invitation", **target})
    expect_error(editor, "POST", inbox, 403, "FORBIDDEN", {"code": first["code"]})
    second = owner.request("POST", code_workspace, issue)
    third = owner.request("POST", code_workspace, issue)
    expect_error(editor, "POST", inbox, 403, "FORBIDDEN", {"code": second["code"]})
    assert editor.request("POST", inbox, {"code": third["code"]})["conversation_id"] == code_room["id"]
    expect_error(editor, "POST", inbox, 403, "FORBIDDEN", {"code": third["code"]})
    assert editor.request("GET", code_workspace)["document"]["version"] == 0
    for path in (workspace, f"{room}/messages", f"{room}/events", f"{room}/audit-events"):
        expect_error(editor, "GET", path, 403, "FORBIDDEN")
    action(owner, "invite", user_id=editor_user["id"])
    invites = editor.request("GET", f"{project_url}/room-invitations")["items"]
    assert [invite["conversation_id"] for invite in invites] == [private["id"]]
    action(editor, "accept_invitation")
    assert editor.request("GET", workspace)["document"]["version"] == 0
    run_id = send(owner, private["id"], agent["id"], "private message", str(uuid.uuid4()))["run_id"]
    room_events = read_conversation_events(editor, private["id"], limit=3)
    assert [event["type"] for event in room_events] == ["room.workspace.changed", "room.workspace.changed", "run.available"]
    assert all(event["payload"] == {} for event in room_events[:2])
    private_event = room_events[-1]
    assert private_event["payload"]["run_id"] == run_id
    for _ in range(40):
        run = editor.request("GET", f"/api/v1/runs/{run_id}")
        if run["status"] not in ("queued", "running"):
            break
        time.sleep(0.5)
    assert run["status"] == "succeeded", run
    expect_error(editor, "GET", f"{room}/audit-events", 403, "FORBIDDEN")
    audit = owner.request("GET", f"{room}/audit-events")
    assert audit["chain"] == {"scope": "global", "ok": True, "reason": None, "break_at_event_id": None}
    assert {row["resource_id"] for row in audit["items"]} == {private["id"], run_id}
    assert "private message" not in str(audit)
    assert len(owner.request("GET", f"{room}/audit-events?limit=1")["items"]) == 1
    expect_error(owner, "GET", f"{room}/audit-events?limit=101", 400, "VALIDATION_FAILED")
    editor_private = editor.request("POST", conversations, {
        "agent_id": agent["id"], "title": "Editor private audit", "visibility": "invited",
    })
    expect_error(owner, "GET", f"/api/v1/conversations/{editor_private['id']}/audit-events", 403, "FORBIDDEN")

    action(owner, "save_document", base_version=0, content="Original")
    expect_error(editor, "POST", workspace, 409, "CONFLICT",
                 {"action": "save_document", "base_version": 0, "content": "Stale change"})
    proposal = action(editor, "propose", base_version=1, content="Updated document")
    expect_error(editor, "POST", workspace, 403, "FORBIDDEN",
                 {"action": "accept_proposal", "proposal_id": proposal["id"]})

    for plugin_id in ("doc-stats", "review-reminder"):
        plugin = f"{project_url}/room-plugins/{plugin_id}"
        owner.request("POST", plugin, {"action": "install"})
        owner.request("POST", plugin, {"action": "enable"})
    action(owner, "grant_plugin", plugin_id="review-reminder")
    action(owner, "grant_plugin", plugin_id="doc-stats", user_id=editor_user["id"])
    snapshot = editor.request("GET", workspace)
    assert "document_stats" not in snapshot
    assert snapshot["can_invoke_doc_stats"]
    assert owner.request("GET", workspace)["document"] == snapshot["document"]
    expect_error(owner, "POST", workspace, 403, "FORBIDDEN", {"action": "invoke_doc_stats"})
    assert action(editor, "invoke_doc_stats")["document_stats"]["characters"] == 8
    if os.environ.get("WORKSPACE_TEST_REMINDERS") == "1":
        for _ in range(20):
            if editor.request("GET", workspace)["reminders"]:
                break
            time.sleep(1)
        else:
            raise AssertionError("pending review did not generate a reminder")
    action(owner, "accept_proposal", proposal_id=proposal["id"])
    snapshot = editor.request("GET", workspace)
    assert snapshot["document"] == {"version": 2, "content": "Updated document"}
    assert not snapshot["reminders"]
    action(owner, "restore_document", base_version=2, version=1)
    assert editor.request("GET", workspace)["document"] == {"version": 3, "content": "Original"}
    stats_plugin = f"{project_url}/room-plugins/doc-stats"
    owner.request("POST", stats_plugin, {"action": "disable"})
    expect_error(editor, "POST", workspace, 403, "FORBIDDEN", {"action": "invoke_doc_stats"})
    owner.request("POST", stats_plugin, {"action": "enable"})
    assert action(editor, "invoke_doc_stats")["document_stats"]["characters"] == 8
    action(owner, "revoke_plugin", plugin_id="doc-stats", user_id=editor_user["id"])
    expect_error(editor, "POST", workspace, 403, "FORBIDDEN", {"action": "invoke_doc_stats"})
    action(owner, "grant_plugin", plugin_id="doc-stats", user_id=editor_user["id"])
    opened = threading.Event()
    with ThreadPoolExecutor(max_workers=1) as executor:
        watching = executor.submit(read_conversation_events, editor, private["id"], 1_000_000, 1, 8, opened)
        assert opened.wait(5), "private room stream did not open"
        action(owner, "revoke_invitation", user_id=editor_user["id"])
        assert watching.result(timeout=8) == [], "revoked room subscription should close"
    expect_error(editor, "GET", workspace, 403, "FORBIDDEN")
    expect_error(editor, "GET", f"{room}/messages", 403, "FORBIDDEN")
    expect_error(editor, "GET", f"/api/v1/runs/{run_id}", 403, "FORBIDDEN")
    expect_error(editor, "GET", f"/api/v1/runs/{run_id}/events", 403, "FORBIDDEN")
    action(owner, "invite", user_id=editor_user["id"])
    action(editor, "accept_invitation")
    expect_error(editor, "POST", workspace, 403, "FORBIDDEN", {"action": "invoke_doc_stats"})
    streams = (f"{room}/events", f"/api/v1/runs/{run_id}/events")
    stream_ready = [threading.Event() for _ in streams]
    with ThreadPoolExecutor(max_workers=len(streams)) as executor:
        watches = [executor.submit(read_live_events, editor, path, 1_000_000, 1, 8, ready)
                   for path, ready in zip(streams, stream_ready)]
        assert all(ready.wait(5) for ready in stream_ready), "session test streams did not open"
        editor.request("POST", "/api/v1/auth/logout")
        assert all(watch.result(timeout=8) == [] for watch in watches), "logged-out session streams should close"
    login(editor, "other", "demo1234", origin="http://127.0.0.1:8080")

    revoked_run = send(editor, private["id"], agent["id"], "Run under revoked access", str(uuid.uuid4()))["run_id"]
    for _ in range(80):
        run = owner.request("GET", f"/api/v1/runs/{revoked_run}")
        if run["status"] != "queued":
            break
        time.sleep(0.05)
    assert run["status"] == "running", run
    action(owner, "revoke_invitation", user_id=editor_user["id"])
    for _ in range(40):
        run = owner.request("GET", f"/api/v1/runs/{revoked_run}")
        if run["status"] not in ("queued", "running"):
            break
        time.sleep(0.25)
    assert run["status"] == "cancelled", run
    history = owner.request("GET", f"{room}/messages")["items"]
    assert not any(m["run_id"] == revoked_run and m["sender_type"] == "agent" for m in history)

    action(owner, "invite", user_id=editor_user["id"])
    action(editor, "accept_invitation")
    owner.request("DELETE", f"{project_url}/members/{editor_user['id']}")
    owner.request("POST", f"{project_url}/members", {"user_id": editor_user["id"], "role": "editor"})
    assert not editor.request("GET", f"{project_url}/room-invitations")["items"]
    expect_error(editor, "GET", workspace, 403, "FORBIDDEN")

    editor_agent = editor.request("POST", "/api/v1/agents", {"name": "Private Editor Agent"})
    editor.request("POST", f"{project_url}/agents", {"agent_id": editor_agent["id"]})
    editor_room = editor.request("POST", conversations, {
        "agent_id": editor_agent["id"], "title": "Editor Private Room", "visibility": "invited",
    })
    assert editor_room["id"] not in {r["id"] for r in owner.request("GET", conversations)["items"]}
    assert editor_room["id"] not in {r["resource_id"] for r in owner.request("GET", f"{project_url}/audit-events")["items"]}
    print("room extensions: PASS")


if __name__ == "__main__":
    main()
