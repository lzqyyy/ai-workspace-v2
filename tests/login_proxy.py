"""Run in a fresh minute against an isolated Core. Pass --trusted for an allowlisted peer."""
import sys
import time

from e2e import Client
from request_limits import expect_error


def attempt(forwarded, status):
    expect_error(lambda: Client().request("POST", "/api/v1/auth/login", {
        "username": "demo", "password": "invalid-password",
    }, headers={"X-Forwarded-For": forwarded}), status)


def main():
    remaining = 60 - time.time() % 60
    if remaining < 6:
        time.sleep(remaining + 0.1)
    if "--trusted" in sys.argv:
        for prefix in range(1, 9):
            attempt(f"192.0.2.{prefix}, 2001:db8::1", 401)
        attempt("192.0.2.99, 2001:0DB8:0000::0001", 429)
        attempt("192.0.2.99, 2001:db8::2", 401)
    else:
        for client in range(1, 9):
            attempt(f"192.0.2.{client}", 401)
        attempt("192.0.2.99", 429)
    print("login proxy quota: PASS")


if __name__ == "__main__":
    main()
