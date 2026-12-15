#!/usr/bin/env bash
# Start (or rebuild and start) the production stack.
# Usage: bash deploy/prod-up.sh [--build]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ENV_FILE="${ENV_FILE:-$ROOT/.env.production}"
COMPOSE_FILE="$ROOT/deploy/docker-compose.production.yml"
PROJECT="${COMPOSE_PROJECT_NAME:-ai-workspace-v2-prod}"

[ -f "$ENV_FILE" ] || { echo "missing $ENV_FILE; run: bash deploy/init-env.sh your.domain.com" >&2; exit 1; }
exec docker compose --env-file "$ENV_FILE" -f "$COMPOSE_FILE" -p "$PROJECT" up -d --build "$@"
