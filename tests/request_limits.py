"""Run against two isolated Core instances sharing a fresh rate-limit table."""
from contextlib import ExitStack
import os
import time
from urllib.error import HTTPError
from urllib.request import Request
from uuid import uuid4

import e2e
from e2e import ApiFailure, Client, login, send


def expect_error(operation, status, code=None):
    try:
        operation()
    except ApiFailure as error:
        assert error.status == status and (code is None or error.code == code), error
    else:
        raise AssertionError(f"expected HTTP {status}")


def main():
    bases = [e2e.BASE, os.environ["WORKSPACE_SSE_BASE_URL"]]
    remaining = 60 - time.time() % 60
    if remaining < 15:
        time.sleep(remaining + 0.1)
    client = Client()
    login(client, "demo", "demo1234", origin="http://localhost:8080")
    project = client.request("POST", "/api/v1/projects", {"name": f"Limits {uuid4()}"})
    agent = client.request("POST", "/api/v1/agents", {"name": f"Limiter {uuid4()}"})
    client.request("POST", f"/api/v1/projects/{project['id']}/agents", {"agent_id": agent["id"]})
    room = client.request("POST", f"/api/v1/projects/{project['id']}/conversations",
                          {"agent_id": agent["id"], "title": "Stream quota"})
    run = send(client, room["id"], agent["id"], "Pending run for SSE capacity", str(uuid4()))
    path = f"/api/v1/conversations/{room['id']}/events"
    run_path = f"/api/v1/runs/{run['run_id']}/events"

    def stream(base, route=path):
        return client.opener.open(Request(f"{base}{route}", headers={"X-Request-ID": str(uuid4())}), timeout=5)

    with ExitStack() as sockets:
        sockets.enter_context(stream(bases[0], run_path))
        for _ in range(199):
            sockets.enter_context(stream(bases[0]))
        for route in (path, run_path):
            try:
                stream(bases[0], route).close()
            except HTTPError as error:
                assert error.code == 429, error
                error.close()
            else:
                raise AssertionError(f"Core accepted a 201st stream at {route}")
        sockets.enter_context(stream(bases[1]))

    for index in range(235):
        e2e.BASE = bases[index % 2]
        expect_error(lambda: client.request("POST", "/api/v1/projects", {}), 400)
    expect_error(lambda: client.request("POST", "/api/v1/projects", {}), 429, "RATE_LIMITED")
    assert client.request("GET", "/api/v1/me")

    for index in range(7):
        e2e.BASE = bases[index % 2]
        expect_error(lambda: login(Client(), "demo", "invalid-password", origin="http://localhost:8080"), 401)
    e2e.BASE = bases[1]
    expect_error(lambda: login(Client(), "demo", "invalid-password", origin="http://localhost:8080"), 429, "RATE_LIMITED")
    deadline = time.monotonic() + 20
    while True:
        try:
            stream(bases[0]).close()
            break
        except HTTPError as error:
            assert error.code == 429 and time.monotonic() < deadline, error
            error.close()
            time.sleep(0.5)
    print("PASS: shared login/write limits and independent Core SSE capacity")


if __name__ == "__main__":
    main()
