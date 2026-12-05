"""Run once against a fresh isolated database with ACCOUNT_BOOTSTRAP_KEY configured."""
import os
from uuid import uuid4

from e2e import Client, login
from room_extensions import expect_error


def main():
    owner, newcomer = Client(), Client()
    bootstrap = "/api/v1/auth/bootstrap"
    redeem = "/api/v1/auth/account-invitations/redeem"
    password = str(uuid4())
    setup = {"username": "initial-operator", "password": password, "project_name": "Initial Project",
             "code": os.environ["ACCOUNT_BOOTSTRAP_KEY"]}
    assert owner.request("GET", bootstrap)["available"]
    expect_error(owner, "POST", bootstrap, 403, "FORBIDDEN", dict(setup, code="0" * 64))
    result = owner.request("POST", bootstrap, setup)
    assert "token" not in result and not owner.request("GET", bootstrap)["available"]
    expect_error(Client(), "POST", bootstrap, 409, "CONFLICT", setup)
    project = f"/api/v1/projects/{result['project_id']}"
    assert owner.request("GET", project)["id"] == result["project_id"]
    invites = f"{project}/account-invitations"
    participant = {"username": "invited-participant", "role": "viewer"}
    original = owner.request("POST", invites, participant)
    current = owner.request("POST", invites, participant)
    assert original["code"] != current["code"]
    assert "code" not in owner.request("GET", invites)["items"][0]
    signup = {"username": participant["username"], "password": password, "code": current["code"]}
    expect_error(newcomer, "POST", redeem, 403, "FORBIDDEN", dict(signup, code=original["code"]))
    expect_error(newcomer, "POST", redeem, 403, "FORBIDDEN", dict(signup, username="different-user"))
    joined = newcomer.request("POST", redeem, signup)
    assert joined["project_id"] == result["project_id"] and "token" not in joined
    expect_error(Client(), "POST", redeem, 403, "FORBIDDEN", signup)
    assert len(newcomer.request("GET", "/api/v1/projects")["items"]) == 1
    expect_error(newcomer, "POST", invites, 403, "FORBIDDEN", {"username": "another-user", "role": "editor"})
    login(Client(), participant["username"], password)
    print("one-time setup and Project-scoped account signup: PASS")


if __name__ == "__main__":
    main()
