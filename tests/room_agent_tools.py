"""Run against an isolated Core, without a Worker competing for leases.

Generate the Python stubs into a directory on PYTHONPATH using
python -m grpc_tools.protoc -I proto --python_out=DIR --grpc_python_out=DIR proto/workspace.proto
"""

import json
import os
import time
from uuid import uuid4

import grpc
import workspace_pb2 as pb
import workspace_pb2_grpc as rpc

from e2e import Client, login, send
from room_extensions import expect_error


def main():
    owner, editor = Client(), Client()
    login(owner)
    editor_id = login(editor, "other")["id"]
    project = owner.request("POST", "/api/v1/projects", {"name": f"Agent tools {uuid4()}"})
    project_path = f"/api/v1/projects/{project['id']}"
    owner.request("POST", f"{project_path}/members", {"user_id": editor_id, "role": "editor"})
    agent = editor.request("POST", "/api/v1/agents", {"name": "Document Agent"})
    other_agent = owner.request("POST", "/api/v1/agents", {"name": "Other Agent"})
    for item in (agent, other_agent):
        creator = editor if item == agent else owner
        creator.request("POST", f"{project_path}/agents", {"agent_id": item["id"]})
    room = owner.request("POST", f"{project_path}/conversations",
                         {"agent_id": other_agent["id"], "title": "Review", "visibility": "invited"})
    room_id = room["id"]
    workspace = f"/api/v1/conversations/{room_id}/workspace"
    owner.request("POST", workspace, {"action": "invite", "user_id": editor_id})
    editor.request("POST", workspace, {"action": "accept_invitation"})
    owner.request("POST", workspace, {"action": "save_document", "base_version": 0, "content": "Initial"})

    read = "read_room_document"
    propose = "propose_room_document_change"
    read_grant = {"action": "grant_agent_tool", "agent_id": agent["id"], "scope": "doc.read"}
    expect_error(owner, "POST", workspace, 403, "FORBIDDEN", read_grant)
    expect_error(editor, "POST", workspace, 400, "VALIDATION_FAILED", dict(read_grant, ttl_seconds=0))
    editor.request("POST", workspace, read_grant)
    assert editor.request("GET", workspace)["tool_agents"][0]["grants"][0]["active"]

    grpc_target = os.environ.get("GRPC_ADDR", "127.0.0.1:50051")
    metadata = (("x-worker-token", os.environ["GRPC_WORKER_TOKEN"]),) if os.environ.get("GRPC_WORKER_TOKEN") else ()
    with grpc.insecure_channel(grpc_target) as channel:
        jobs, context = rpc.JobServiceStub(channel), rpc.ContextServiceStub(channel)

        def claim_run(run_id, expected_tools, standalone_prompt=""):
            lease = jobs.ClaimNextJob(pb.ClaimNextJobRequest(worker_id="tool-test", available_slots=1),
                                      metadata=metadata, timeout=5).job
            assert lease.run_id == run_id
            key = dict(job_id=lease.job_id, run_id=run_id, lease_token=lease.lease_token)
            run = context.GetExecutionContext(pb.GetExecutionContextRequest(**key), metadata=metadata, timeout=5)
            assert set(run.room_tools) == set(expected_tools), run.room_tools
            assert run.standalone_prompt == standalone_prompt
            return key

        def claim(target_room, agent_id, expected_tools):
            run_id = send(owner, target_room, agent_id, "Review the shared document", str(uuid4()))["run_id"]
            return claim_run(run_id, expected_tools)

        def tool(key, name, index, args=None, error=None):
            try:
                result = context.CallRoomTool(pb.CallRoomToolRequest(
                    **key, name=name, call_index=index, arguments_json=json.dumps({} if args is None else args)),
                    metadata=metadata, timeout=5)
            except grpc.RpcError as exc:
                assert exc.code() == error, (exc.code(), exc.details(), error)
                return None
            assert error is None, f"expected rejection for {name}"
            return json.loads(result.result_json)

        def finish(key):
            assert jobs.UpdateJobStatus(pb.UpdateJobStatusRequest(
                **key, status=pb.JOB_STATUS_SUCCEEDED, final_content="Completed"),
                metadata=metadata, timeout=5).accepted

        private_seed = send(owner, room_id, other_agent["id"], "Private room only marker", str(uuid4()))
        key = claim_run(private_seed["run_id"], [])
        tool(key, read, 1, error=grpc.StatusCode.PERMISSION_DENIED)
        finish(key)
        another = owner.request("POST", f"{project_path}/conversations",
                                {"agent_id": other_agent["id"], "title": "Other room"})
        key = claim(another["id"], agent["id"], [])
        tool(key, read, 1, error=grpc.StatusCode.PERMISSION_DENIED)
        finish(key)

        key = claim(room_id, agent["id"], [read])
        assert tool(key, read, 1) == {"version": 1, "content": "Initial"}
        tool(key, read, 2, {"room_id": another["id"]}, grpc.StatusCode.INVALID_ARGUMENT)
        args = {"base_version": 1, "content": "Agent edit"}
        tool(key, propose, 3, args, grpc.StatusCode.PERMISSION_DENIED)
        finish(key)

        editor.request("POST", workspace, dict(read_grant, scope="change.propose"))
        key = claim(room_id, agent["id"], [read, propose])
        tool(dict(key, lease_token="invalid"), read, 1, error=grpc.StatusCode.FAILED_PRECONDITION)
        card = tool(key, propose, 2, args)
        assert card["status"] == "pending" and card == tool(key, propose, 2, args)
        tool(key, propose, 2, dict(args, content="Different"), grpc.StatusCode.FAILED_PRECONDITION)
        tool(key, propose, 3, dict(args, base_version=0), grpc.StatusCode.FAILED_PRECONDITION)
        snapshot = owner.request("GET", workspace)
        assert snapshot["document"]["content"] == "Initial"
        assert len(snapshot["proposals"]) == 1 and snapshot["proposals"][0]["agent_id"] == agent["id"]
        assert snapshot["proposals"][0]["author_id"] == editor_id
        owner.request("POST", workspace, {"action": "revoke_agent_tool", "agent_id": agent["id"], "scope": "doc.read"})
        tool(key, read, 4, error=grpc.StatusCode.PERMISSION_DENIED)
        editor.request("POST", workspace, dict(read_grant, ttl_seconds=1))
        time.sleep(1.1)
        tool(key, read, 5, error=grpc.StatusCode.PERMISSION_DENIED)
        owner.request("POST", workspace, {"action": "accept_proposal", "proposal_id": card["proposal_id"]})
        assert owner.request("GET", workspace)["document"] == {"version": 2, "content": "Agent edit"}
        owner.request("POST", workspace, {"action": "revoke_invitation", "user_id": editor_id})
        tool(key, propose, 6, args, grpc.StatusCode.PERMISSION_DENIED)
        owner.request("POST", workspace, {"action": "invite", "user_id": editor_id})
        editor.request("POST", workspace, {"action": "accept_invitation"})
        assert editor.request("GET", workspace)["tool_agents"][0]["grants"] == []
        finish(key)

        shared_room = another["id"]
        shared_path = f"/api/v1/conversations/{shared_room}"
        recent, search = "read_recent_room_messages", "search_room_messages"
        seed = send(owner, shared_room, agent["id"], "Literal marker %_ in this room", str(uuid4()))
        finish(claim_run(seed["run_id"], []))
        prompt = "Summarize the discussion"
        request = {"target_agent_id": agent["id"], "client_request_id": str(uuid4()), "prompt": prompt}
        before = owner.request("GET", f"{shared_path}/messages")["items"]
        standalone = owner.request("POST", f"{shared_path}/runs", request)
        assert "message" not in standalone and not standalone["duplicate"]
        duplicate = owner.request("POST", f"{shared_path}/runs", request)
        assert duplicate["run_id"] == standalone["run_id"] and duplicate["duplicate"]
        assert owner.request("GET", f"{shared_path}/messages")["items"] == before
        expect_error(owner, "POST", f"{shared_path}/runs", 409, "CONFLICT", dict(request, client_request_id=str(uuid4())))
        key = claim_run(standalone["run_id"], [], prompt)
        tool(key, recent, 1, error=grpc.StatusCode.PERMISSION_DENIED)
        editor.request("POST", f"{shared_path}/workspace", dict(read_grant, scope="room.read"))
        assert tool(key, recent, 2, {"limit": 1})["messages"][0]["content"] == "Completed"
        matches = tool(key, search, 3, {"query": "%_"})["hits"]
        assert len(matches) == 1 and "Literal marker" in matches[0]["content"]
        assert tool(key, search, 4, {"query": "Private room only marker"})["hits"] == []
        tool(key, search, 5, {"query": "%_", "room_id": room_id}, grpc.StatusCode.INVALID_ARGUMENT)
        tool(dict(key, lease_token="invalid"), recent, 6, error=grpc.StatusCode.FAILED_PRECONDITION)
        owner.request("POST", f"{shared_path}/workspace", {"action": "revoke_agent_tool", "agent_id": agent["id"], "scope": "room.read"})
        tool(key, recent, 7, error=grpc.StatusCode.PERMISSION_DENIED)
        owner.request("POST", f"/api/v1/runs/{standalone['run_id']}/cancel")
        finish(key)
        editor.request("POST", f"{shared_path}/workspace", dict(read_grant, scope="room.read"))
        retry_path = f"/api/v1/runs/{standalone['run_id']}/retry"
        headers = {"Idempotency-Key": str(uuid4())}
        retried = owner.request("POST", retry_path, headers=headers)
        assert "message" not in retried and owner.request("POST", retry_path, headers=headers)["run_id"] == retried["run_id"]
        finish(claim_run(retried["run_id"], [recent, search], prompt))

        plugin = os.environ.get("ROOM_AGENT_PLUGIN_ALIAS", "doc-stats")
        plugin_tool = f"room_plugin_{plugin}"
        plugin_path = f"{project_path}/room-plugins/{plugin}"
        plugin_grant = dict(read_grant, scope=f"plugin.{plugin}")
        catalog = {item["id"]: item for item in owner.request("GET", f"{project_path}/room-plugins")["items"]}
        assert catalog[plugin]["agent_tool"] and not catalog["review-reminder"]["agent_tool"]
        for op in ("install", "enable"):
            owner.request("POST", plugin_path, {"action": op})
        expect_error(editor, "POST", workspace, 403, "FORBIDDEN", plugin_grant)
        owner.request("POST", workspace, {"action": "grant_plugin", "plugin_id": plugin, "user_id": editor_id})
        editor.request("POST", workspace, plugin_grant)
        key = claim(room_id, agent["id"], [])
        tool(key, plugin_tool, 1, error=grpc.StatusCode.PERMISSION_DENIED)
        owner_id = room["owner_id"]
        owner.request("POST", workspace, {"action": "grant_plugin", "plugin_id": plugin, "user_id": owner_id})
        finish(key)
        key = claim(room_id, agent["id"], [plugin_tool])
        assert tool(key, plugin_tool, 1)["document_stats"]["characters"] == len("Agent edit")
        tool(key, plugin_tool, 2, {"room_id": shared_room}, grpc.StatusCode.INVALID_ARGUMENT)
        tool(dict(key, lease_token="invalid"), plugin_tool, 3, error=grpc.StatusCode.FAILED_PRECONDITION)
        owner.request("POST", plugin_path, {"action": "disable"})
        tool(key, plugin_tool, 4, error=grpc.StatusCode.PERMISSION_DENIED)
        owner.request("POST", plugin_path, {"action": "enable"})
        owner.request("POST", workspace, {"action": "revoke_plugin", "plugin_id": plugin, "user_id": editor_id})
        tool(key, plugin_tool, 5, error=grpc.StatusCode.PERMISSION_DENIED)
        owner.request("POST", workspace, {"action": "grant_plugin", "plugin_id": plugin, "user_id": editor_id})
        owner.request("POST", workspace, dict(plugin_grant, action="revoke_agent_tool"))
        tool(key, plugin_tool, 6, error=grpc.StatusCode.PERMISSION_DENIED)
        finish(key)
        key = claim(shared_room, agent["id"], [recent, search])
        tool(key, plugin_tool, 1, error=grpc.StatusCode.PERMISSION_DENIED)
        finish(key)
    print("room Agent tools: PASS")


if __name__ == "__main__":
    main()
