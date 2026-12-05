"""Run against an isolated Core without a Worker, using the same stubs as room_agent_tools.py."""
import os
from uuid import uuid4

import grpc
import workspace_pb2 as pb
import workspace_pb2_grpc as rpc

from conversation_realtime import read_conversation_events
from e2e import Client, login, send
from room_extensions import expect_error


def main():
    owner, writer = Client(), Client()
    login(owner)
    writer_id = login(writer, "other")["id"]
    project = owner.request("POST", "/api/v1/projects", {"name": f"Room chat {uuid4()}"})
    project_path = f"/api/v1/projects/{project['id']}"
    owner.request("POST", f"{project_path}/members", {"user_id": writer_id, "role": "editor"})
    agents = [owner.request("POST", "/api/v1/agents", {"name": name})["id"] for name in ("First", "Second")]
    for agent in agents:
        owner.request("POST", f"{project_path}/agents", {"agent_id": agent})
    room = owner.request("POST", f"{project_path}/conversations", {"agent_id": agents[0], "title": "Chat"})["id"]
    path = f"/api/v1/conversations/{room}/chat"
    message = {"client_request_id": str(uuid4()), "content": "Hello team"}
    chat = writer.request("POST", path, message)
    assert chat["message"]["run_id"] is None and chat["targets"] == []
    assert writer.request("POST", path, message)["duplicate"]
    expect_error(writer, "POST", path, 409, "CONFLICT", dict(message, content="Changed"))
    expect_error(writer, "POST", f"/api/v1/conversations/{room}/messages", 409, "CONFLICT",
                 dict(message, target_agent_id=agents[0]))
    plain_event, = read_conversation_events(owner, room)
    assert plain_event["type"] == "chat.message.created" and plain_event["payload"] == {}
    expect_error(writer, "POST", path, 400, "VALIDATION_FAILED",
                 {"client_request_id": str(uuid4()), "content": "Duplicate IDs", "mentioned_agent_ids": [agents[0]] * 2})

    payload = {"client_request_id": str(uuid4()), "content": "@First @Second", "mentioned_agent_ids": agents}
    started = writer.request("POST", path, payload)
    assert [item["status"] for item in started["targets"]] == ["queued", "pending"]
    token = os.environ.get("GRPC_WORKER_TOKEN")
    credentials = (("x-worker-token", token),) if token else ()
    with grpc.insecure_channel(os.environ.get("GRPC_ADDR", "127.0.0.1:50051")) as channel:
        jobs = rpc.JobServiceStub(channel)
        execution = rpc.ContextServiceStub(channel)

        def claim():
            return jobs.ClaimNextJob(pb.ClaimNextJobRequest(worker_id="chat-test", available_slots=1),
                                     timeout=5, metadata=credentials)

        def finish(job, expected_agent):
            key = {"job_id": job.job_id, "run_id": job.run_id, "lease_token": job.lease_token}
            context = execution.GetExecutionContext(pb.GetExecutionContextRequest(**key), timeout=5, metadata=credentials)
            assert context.agent_id == expected_agent
            assert context.messages[-1].message_id == started["message"]["id"]
            assert jobs.UpdateJobStatus(pb.UpdateJobStatusRequest(
                **key, status=pb.JOB_STATUS_SUCCEEDED, final_content="Agent reply"), timeout=5, metadata=credentials).accepted

        first = claim().job
        assert first.run_id == started["targets"][0]["run_id"]
        assert not claim().job_available
        chat = writer.request("POST", path, {"client_request_id": str(uuid4()), "content": "Still chatting"})
        assert not chat["targets"] and chat["message"]["run_id"] is None
        expect_error(writer, "POST", f"/api/v1/conversations/{room}/messages", 409, "CONFLICT",
                     {"client_request_id": str(uuid4()), "content": "Legacy locked", "target_agent_id": agents[0]})
        finish(first, agents[0])
        second = claim().job
        assert second.run_id != first.run_id
        finish(second, agents[1])
        assert not claim().job_available
        assert [item["run_id"] for item in writer.request("POST", path, payload)["targets"]] == [first.run_id, second.run_id]

        legacy = send(owner, room, agents[0], "Owner Run", str(uuid4()))
        active = claim().job
        assert active.run_id == legacy["run_id"]
        later = {"client_request_id": str(uuid4()), "content": "Pending Agent", "mentioned_agent_ids": [agents[1]]}
        assert writer.request("POST", path, later)["targets"][0]["status"] == "pending"
        owner.request("PATCH", f"{project_path}/members/{writer_id}", {"role": "viewer"})
        key = {"job_id": active.job_id, "run_id": active.run_id, "lease_token": active.lease_token}
        jobs.UpdateJobStatus(pb.UpdateJobStatusRequest(**key, status=pb.JOB_STATUS_SUCCEEDED, final_content="Owner reply"),
                             timeout=5, metadata=credentials)
        assert not claim().job_available
        owner.request("PATCH", f"{project_path}/members/{writer_id}", {"role": "editor"})
        assert writer.request("POST", path, later)["targets"][0]["status"] == "skipped"
    print("room chat and ordered mentions: PASS")


if __name__ == "__main__":
    main()
