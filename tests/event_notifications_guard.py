from pathlib import Path

root = Path(__file__).resolve().parents[1]
source = (root / "server/src/app.cpp").read_text(encoding="utf-8")
assert "runEvery(0.5" not in source, "SSE still polls event tables twice a second"
migration = (root / "db/migrations/014_event_notifications.sql").read_text(encoding="utf-8")
for table in ("run_events", "conversation_events"):
    assert f"AFTER INSERT ON {table}" in migration
