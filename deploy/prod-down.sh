#!/usr/bin/env bash
# Stop the production stack without deleting data volumes.
# Usage: bash deploy/prod-down.sh [--volumes]
# WARNING: --volumes deletes PostgreSQL and Caddy data volumes (full data loss).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ENV_FILE="${ENV_FILE:-$ROOT/.env.production}"
COMPOSE_FILE="$ROOT/deploy/docker-compose.production.yml"
PROJECT="${COMPOSE_PROJECT_NAME:-ai-workspace-v2-prod}"

[ -f "$ENV_FILE" ] || { echo "missing $ENV_FILE" >&2; exit 1; }
exec docker compose --env-file "$ENV_FILE" -f "$COMPOSE_FILE" -p "$PROJECT" down "$@"
