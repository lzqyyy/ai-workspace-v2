def handle(snapshot):
    headings = [line.strip()[:200] for line in snapshot["content"].splitlines() if line.lstrip().startswith("# ")]
    return {"version": snapshot["version"], "headings": headings[:20], "truncated": snapshot["truncated"]}
