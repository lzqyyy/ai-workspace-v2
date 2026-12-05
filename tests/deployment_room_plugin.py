"""Exercise the deployment example with Core and gRPC, without a competing Worker."""

import json
import os
from uuid import uuid4

import grpc
import workspace_pb2 as pb
import workspace_pb2_grpc as rpc

from e2e import Client, login, send
from room_extensions import expect_error


def main():
    owner, editor = Client(), Client()
    owner_id = login(owner)["id"]
    editor_id = login(editor, "other")["id"]
    project = owner.request("POST", "/api/v1/projects", {"name": f"Python plugin {uuid4()}"})
    project_url = f"/api/v1/projects/{project['id']}"
    owner.request("POST", f"{project_url}/members", {"user_id": editor_id, "role": "editor"})
    agent_id = editor.request("POST", "/api/v1/agents", {"name": "Outline Agent"})["id"]
    editor.request("POST", f"{project_url}/agents", {"agent_id": agent_id})
    room_id = owner.request("POST", f"{project_url}/conversations", {
        "agent_id": agent_id, "title": "Deployment plugin room", "visibility": "invited",
    })["id"]
    workspace = f"/api/v1/conversations/{room_id}/workspace"
    plugin = "document-outline"
    endpoint = f"{project_url}/room-plugins/{plugin}"
    tool = "room_plugin_document-outline"

    def act(client, action, **fields):
        return client.request("POST", workspace, {"action": action, **fields})

    catalog = {entry["id"]: entry for entry in owner.request("GET", f"{project_url}/room-plugins")["items"]}
    assert catalog[plugin]["handler"] == "python" and catalog[plugin]["input"] == "document"
    assert "source_sha256" not in catalog[plugin] and "binding" not in catalog[plugin]
    for action in ("install", "enable"):
        owner.request("POST", endpoint, {"action": action})
    act(owner, "save_document", base_version=0, content="# 房间标题\nRoom text")
    invoke = {"action": "invoke_plugin", "plugin_id": plugin}
    expected = {"version": 1, "headings": ["# 房间标题"], "truncated": False}
    expect_error(editor, "POST", workspace, 403, "FORBIDDEN", invoke)
    act(owner, "invite", user_id=editor_id)
    act(editor, "accept_invitation")
    expect_error(editor, "POST", workspace, 403, "FORBIDDEN", invoke)
    for user_id in (owner_id, editor_id):
        act(owner, "grant_plugin", plugin_id=plugin, user_id=user_id)
    assert act(editor, "invoke_plugin", plugin_id=plugin)["plugin_output"] == expected

    act(editor, "grant_agent_tool", agent_id=agent_id, scope=f"plugin.{plugin}")
    run_id = send(owner, room_id, agent_id, "Read the document outline", str(uuid4()))["run_id"]
    metadata = (("x-worker-token", os.environ["GRPC_WORKER_TOKEN"]),)
    with grpc.insecure_channel(os.environ["GRPC_ADDR"]) as channel:
        jobs, context = rpc.JobServiceStub(channel), rpc.ContextServiceStub(channel)
        lease = jobs.ClaimNextJob(pb.ClaimNextJobRequest(worker_id="deployment-plugin-test", available_slots=1),
                                  metadata=metadata, timeout=5).job
        assert lease.run_id == run_id
        key = dict(job_id=lease.job_id, run_id=run_id, lease_token=lease.lease_token)
        execution = context.GetExecutionContext(pb.GetExecutionContextRequest(**key), metadata=metadata, timeout=5)
        assert tool in execution.room_tools
        call = pb.CallRoomToolRequest(**key, name=tool, call_index=1, arguments_json="{}")
        result = context.CallRoomTool(call, metadata=metadata, timeout=5)
        assert json.loads(result.result_json)["plugin_output"] == expected
        owner.request("POST", endpoint, {"action": "disable"})
        expect_error(editor, "POST", workspace, 403, "FORBIDDEN", invoke)
        try:
            context.CallRoomTool(call, metadata=metadata, timeout=5)
        except grpc.RpcError as error:
            assert error.code() == grpc.StatusCode.PERMISSION_DENIED
        else:
            raise AssertionError("a disabled plugin was still callable by the Agent")
        assert jobs.UpdateJobStatus(pb.UpdateJobStatusRequest(**key, status=pb.JOB_STATUS_SUCCEEDED,
                                     final_content="Completed"), metadata=metadata, timeout=5).accepted
    print("deployment room plugin: PASS")


if __name__ == "__main__":
    main()
