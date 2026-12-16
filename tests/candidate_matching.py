"""Run against an isolated Compose project with BASE_URL and COMPOSE_PROJECT_NAME set."""
import json
import os
import subprocess
import uuid
import urllib.request
from datetime import datetime, timezone
from e2e import BASE

from project_api import Client, login, expect_error


def key():
    return str(uuid.uuid4())


def command(data, option="--candidate-admin"):
    args = ["docker", "compose", "-p", os.environ["COMPOSE_PROJECT_NAME"], "--env-file", ".env",
            "-f", "deploy/docker-compose.yml", "exec", "-T", "core", "/app/workspace_server", option]
    result = subprocess.run(args, input=json.dumps(data).encode(), capture_output=True, timeout=25)
    assert not result.returncode, (result.stdout[-500:], result.stderr[-500:])
    return json.loads(next(line for line in result.stdout.splitlines() if line.startswith(b"{")))["id"]


def notifications(client, cursor):
    req = urllib.request.Request(BASE + "/api/v1/candidate-inbox/events?request_id=" + key() + "&after=0",
                                 headers={"Last-Event-ID": str(cursor)})
    return client.opener.open(req, timeout=8)


def read_revision(stream):
    for line in stream:
        if line.startswith(b"data:"):
            event = json.loads(line[5:])
            assert event == {"type": "candidate.inbox.changed", "seq": event["seq"]}
            return event["seq"]
    raise AssertionError("inbox SSE closed unexpectedly")


def main():
    assert os.environ["BASE_URL"] and os.environ["COMPOSE_PROJECT_NAME"]
    owner, person, second = Client(), Client(), Client()
    login(owner)
    user = login(person, "other")
    name = "test" + uuid.uuid4().hex[:10]
    password = key()
    co = command(dict(username=name, display_name=name, password=password), "--provision-user")
    login(second, name, password)
    project = owner.request("POST", "/api/v1/projects", {"name": name, "intake": {"goal": "private"}})["id"]
    base = "/api/v1/projects/" + project
    owner.request("POST", base + "/members", dict(user_id=co, role="owner"))
    draft = dict(capability="React", priority="high", acceptance_criteria="private requirements")
    gap = owner.request("POST", base + "/capability-gaps", draft)["id"]
    path = base + "/capability-gaps/" + gap
    matches = base + "/matches"
    query = dict(gap_id=gap, version=1, tag="React", pool=name, min_hours=5, client_request_id=key())
    expect_error(owner, "POST", matches, 403, "FORBIDDEN", query)
    command(dict(action="grant", pool=name, project_id=project))
    expect_error(owner, "POST", matches, 403, "FORBIDDEN", dict(query, pool="other"))
    expect_error(owner, "POST", matches, 400, "VALIDATION_FAILED", dict(query, latitude=1))
    assert owner.request("GET", base + "/matching-options")["pools"] == [name]
    expect_error(owner, "POST", matches, 409, "CONFLICT", query)
    owner.request("POST", path + "/confirm", {"expected_draft_revision": 1})
    expect_error(person, "GET", base + "/matching-options", 403, "FORBIDDEN")
    data = dict(action="invite", pool=name, user_id=user["id"], kind="human", label="Alice",
                tag="React", verification="campus", verification_source="private roster", school="School A",
                city="City B", evidence="Portfolio", hours=8, mode="remote", terms="weekends")
    profile = command(data)
    profiles = "/api/v1/candidate-profiles"
    consent_path = profiles + "/" + profile
    consent = dict(publish=True, share_city=False, share_school=True, revision=1)
    expect_error(owner, "PATCH", consent_path, 409, "CONFLICT", consent)
    assert not owner.request("POST", matches, dict(query, client_request_id=key()))["items"]
    person.request("PATCH", consent_path, consent)
    expect_error(person, "PATCH", consent_path, 409, "CONFLICT", consent)

    def search(**kwargs):
        return owner.request("POST", matches, dict(query, client_request_id=key(), **kwargs))

    for filters in (dict(city="City B"), dict(mode="onsite"), dict(min_hours=9)):
        assert not search(**filters)["items"]
    result = owner.request("POST", matches, query)
    assert owner.request("POST", matches, query) == result
    expect_error(owner, "POST", matches, 409, "CONFLICT", dict(query, min_hours=2))
    assert search(school="School A")["items"][0]["id"] == profile
    assert "private" not in str(result) and "City B" not in str(result) and user["id"] not in str(result)
    page = matches + "/" + result["id"]
    expect_error(second, "GET", page, 403, "FORBIDDEN")
    expect_error(owner, "POST", base + "/members", 409, "CONFLICT", dict(user_id=user["id"], role="viewer"))
    body = dict(profile_id=profile, brief="Public introduction", message="Hello", client_request_id=key())
    expect_error(second, "POST", page + "/contacts", 403, "FORBIDDEN", body)
    expect_error(owner, "POST", page + "/contacts", 400, "VALIDATION_FAILED", dict(body, share_fields=["goal"]))
    expect_error(Client(), "GET", "/api/v1/candidate-inbox/events", 401, "AUTH_REQUIRED")
    expect_error(second, "GET", "/api/v1/candidate-inbox/events?after=-1", 400, "VALIDATION_FAILED")
    with notifications(person, 2**63-1) as snapshot:
        initial = read_revision(snapshot)
    with notifications(person, initial) as stream:
        contact = owner.request("POST", page + "/contacts", body)
        cursor = read_revision(stream)
    assert owner.request("GET", page)["items"][0]["contact_id"] == contact["id"]
    expect_error(owner, "POST", page + "/contacts", 409, "CONFLICT", dict(body, share_fields=["priority"]))
    assert owner.request("POST", page + "/contacts", body) == contact
    inbox = "/api/v1/candidate-contacts"
    thread = inbox + "/" + contact["id"]
    reply = dict(action="reply", client_request_id=key(), message="Available")
    expect_error(second, "POST", thread, 403, "FORBIDDEN", reply)
    expect_error(person, "GET", base, 403, "FORBIDDEN")
    expect_error(second, "GET", thread, 403, "FORBIDDEN")
    expect_error(owner, "GET", thread + "?before=-1", 400, "VALIDATION_FAILED")
    assert person.request("GET", thread)["gap_snapshot"] == {}
    expect_error(person, "GET", base + "/conversations", 403, "FORBIDDEN")
    expect_error(person, "GET", base + "/agents", 403, "FORBIDDEN")
    with notifications(person, cursor) as stream:
        person.request("POST", thread, reply)
        live = read_revision(stream)
    person.request("POST", thread, reply)
    with notifications(person, cursor) as replay:
        assert read_revision(replay) == live
    record = owner.request("GET", inbox)["items"][0]
    assert len(record["notes"]) == 2 and "private" not in str(record)
    assert not second.request("GET", inbox)["items"]
    for i in range(50):
        owner.request("POST", thread, dict(reply, message=str(i), client_request_id=key()))
    recent = person.request("GET", thread)
    assert recent["has_more"] and len(recent["notes"]) == 50
    older = person.request("GET", thread + "?before=" + str(recent["next_before"]))
    assert not older["has_more"]
    assert [n["message"] for n in older["notes"]] == ["Hello", "Available"]
    assert [n["message"] for n in recent["notes"]] == [str(i) for i in range(50)]
    assert len(person.request("GET", inbox + "?summary=1")["items"][0]["notes"]) == 1

    def start(match_id):
        created = owner.request("POST", matches + "/" + match_id + "/contacts",
                                dict(body, client_request_id=key(), share_fields=["priority"]))
        return inbox + "/" + created["id"]

    ended = start(search()["id"])
    for _ in range(2):
        person.request("POST", ended, {"action": "end"})
    for client in [person, owner]:
        detail = client.request("GET", ended)
        assert detail["ended"] and detail["read_only"] and detail["gap_snapshot"] == {"priority": "high"}
        assert "private" not in str(detail)
        expect_error(client, "POST", ended, 409, "CONFLICT", reply)
    contacts = {thread, ended}
    for _ in range(49):
        contacts.add(start(search()["id"]))
    assert len(contacts) == 51
    first_page = person.request("GET", inbox + "?summary=1")
    assert len(first_page["items"]) == 50 and first_page["has_more"]
    next_page = person.request("GET", inbox + "?summary=1&before=" + str(first_page["next_before"]))
    recovered = [inbox + "/" + item["id"] for item in first_page["items"] + next_page["items"]]
    assert len(set(recovered)) == len(recovered) and set(recovered[:51]) == contacts

    owner.request("PATCH", path, dict(draft, capability="React UI", priority="low", expected_draft_revision=1))
    assert owner.request("GET", page)["items"]
    owner.request("POST", path + "/confirm", {"expected_draft_revision": 2})
    assert owner.request("GET", page)["expired"] and not owner.request("GET", page)["items"]
    assert person.request("GET", inbox)["items"][0]["capability"] == "React"
    assert person.request("GET", ended)["gap_snapshot"] == {"priority": "high"}
    query["version"] = 2
    old = matches + "/" + search()["id"]
    person.request("PATCH", consent_path, dict(consent, revision=2, publish=False))
    assert owner.request("GET", old)["expired"] and not search()["items"]
    expect_error(owner, "POST", old + "/contacts", 409, "CONFLICT", body)
    expect_error(person, "POST", thread, 409, "CONFLICT", reply)
    assert owner.request("GET", inbox)["items"][0]["read_only"]
    for url in (thread, ended):
        deadline = datetime.fromisoformat(person.request("GET", url)["read_until"])
        assert abs((deadline - datetime.now(timezone.utc)).total_seconds() - 30 * 86400) < 90
    person.request("POST", thread, {"action":"exit"})
    for client in (owner, person):
        expect_error(client, "GET", thread, 403, "FORBIDDEN")
    # Only the test instance clock boundary is simulated, never wait 30 days in CI.
    sql = "UPDATE candidate_contacts SET read_until=now() WHERE id='" + str(uuid.UUID(ended.split("/")[-1])) + "';"
    subprocess.run(["docker", "compose", "-p", os.environ["COMPOSE_PROJECT_NAME"], "--env-file", ".env",
                    "-f", "deploy/docker-compose.yml", "exec", "-T", "postgres", "sh", "-c",
                    'psql -U "$POSTGRES_USER" -d "$POSTGRES_DB" -v ON_ERROR_STOP=1'], input=sql.encode(), check=True)
    for client in (owner, person):
        expect_error(client, "GET", ended, 403, "FORBIDDEN")
    assert not any(t["id"] == contact["id"] for t in owner.request("GET", inbox)["items"])
    expect_error(second, "POST", base + "/members", 409, "CONFLICT", dict(user_id=user["id"], role="viewer"))
    for revision, school, city in [(3, False, False), (4, False, True), (5, True, True)]:
        person.request("PATCH", consent_path, dict(consent, revision=revision, share_city=city, share_school=school))
        card = search()["items"][0]
        assert ("school" in card, "city" in card) == (school, city)
        assert not owner.request("GET", old)["items"]
        assert bool(search(school="School A")["items"]) == school
        assert bool(search(city="City B")["items"]) == city
    command(dict(action="disable", profile_id=profile))
    assert not search()["items"]
    agent = person.request("POST", "/api/v1/agents", {"name": name, "system_prompt": "private agent prompt"})
    data.pop("hours")
    data.pop("evidence")
    aid = command(dict(data, kind="agent", agent_id=agent["id"]))
    person.request("PATCH", profiles + "/" + aid, consent)
    agent_page = search()
    agent_card = agent_page["items"][0]
    assert agent_card["kind"] == "agent" and "private" not in str(agent_card)
    assert "time_unknown" in agent_card["reasons"] and "no_evidence" in agent_card["reasons"]
    agent_thread = owner.request("POST", matches + "/" + agent_page["id"] + "/contacts",
                                 dict(body, profile_id=aid, client_request_id=key()))
    assert person.request("GET", inbox)["items"][0]["id"] == agent_thread["id"]
    for i in range(10):
        resource = command(dict(data, kind="resource", label=f"Room {i}", contact="Ask the club"))
        person.request("PATCH", profiles + "/" + resource, consent)
    first = search()
    route = matches + "/" + first["id"]
    assert first["has_more"] and len(first["items"]) == first["next_after"] == 10
    last = owner.request("GET", route + "?after=10")
    assert not last["has_more"] and len(last["items"]) == 1
    ids = [v["id"] for v in first["items"] + last["items"]]
    assert sorted(set(ids)) == ids and first["items"] == search()["items"]
    resource = next(v for v in first["items"] if v["kind"] == "resource")
    assert resource["contact"] == "Ask the club"
    expect_error(owner, "POST", route + "/contacts", 409, "CONFLICT", dict(body, profile_id=resource["id"]))
    second_page = second.request("POST", matches, dict(query, client_request_id=key()))
    other_contact = second.request("POST", matches + "/" + second_page["id"] + "/contacts",
                                   dict(body, profile_id=aid, client_request_id=key()))
    other_thread = inbox + "/" + other_contact["id"]
    expect_error(owner, "GET", other_thread, 403, "FORBIDDEN")
    owner.request("PATCH", base + "/members/" + co, {"role":"editor"})
    for client in (second, person):
        expect_error(client, "GET", other_thread, 403, "FORBIDDEN")
    expect_error(second, "GET", matches + "/" + second_page["id"], 403, "FORBIDDEN")
    owner.request("PATCH", base + "/members/" + co, {"role":"owner"})
    expect_error(second, "GET", matches + "/" + second_page["id"], 403, "FORBIDDEN")
    expect_error(person, "GET", other_thread, 403, "FORBIDDEN")
    command(dict(action="revoke", project_id=project, pool=name))
    expect_error(owner, "GET", page, 403, "FORBIDDEN")
    command(dict(action="grant", project_id=project, pool=name))
    expect_error(owner, "GET", route, 403, "FORBIDDEN")
    assert not any(t["id"] == agent_thread["id"] for t in person.request("GET", inbox)["items"])
    owner.request("POST", base + "/archive", {})
    expect_error(owner, "POST", matches, 409, "CONFLICT", dict(query, client_request_id=key()))
    print("PASS candidate matching, consent, participant isolation, expiry, withdrawal, P6, H10 snapshots, end, expiry, pagination and SSE")


if __name__ == "__main__":
    main()
