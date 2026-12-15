#!/usr/bin/env bash
# Restore the production PostgreSQL database from a gzipped SQL dump created by backup-db.sh.
# Usage: bash deploy/restore-db.sh backups/workspace-YYYYMMDD-HHMMSS.sql.gz [--yes]
# Stops core/worker first, restores with psql, then starts core/worker again.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ENV_FILE="${ENV_FILE:-$ROOT/.env.production}"
COMPOSE_FILE="$ROOT/deploy/docker-compose.production.yml"
PROJECT="${COMPOSE_PROJECT_NAME:-ai-workspace-v2-prod}"
FILE="${1:-}"
CONFIRM="${2:-}"

if [ -z "$FILE" ] || [ ! -f "$FILE" ]; then
  echo "usage: bash deploy/restore-db.sh <backup.sql.gz> [--yes]" >&2
  exit 1
fi
[ -f "$ENV_FILE" ] || { echo "missing $ENV_FILE" >&2; exit 1; }

read_env() {
  sed -n "s/^$1=//p" "$ENV_FILE" | tail -n 1 | tr -d '\r' | sed 's/^"//; s/"$//'
}
DB_USER="$(read_env POSTGRES_USER)"; DB_USER="${DB_USER:-workspace}"
DB_NAME="$(read_env POSTGRES_DB)"; DB_NAME="${DB_NAME:-workspace}"

if [ "$CONFIRM" != "--yes" ]; then
  printf 'This will REPLACE database "%s" with %s. Type yes to continue: ' "$DB_NAME" "$FILE"
  read -r ANSWER
  [ "$ANSWER" = "yes" ] || { echo "aborted"; exit 1; }
fi

COMPOSE=(docker compose --env-file "$ENV_FILE" -f "$COMPOSE_FILE" -p "$PROJECT")
echo "stopping core and worker..."
"${COMPOSE[@]}" stop core worker

echo "restoring $FILE ..."
if ! gunzip -c "$FILE" | "${COMPOSE[@]}" exec -T postgres psql -v ON_ERROR_STOP=1 -U "$DB_USER" -d "$DB_NAME"; then
  echo "restore FAILED; core/worker remain stopped. Fix the error or restore another dump, then: ${COMPOSE[*]} start core worker" >&2
  exit 1
fi

echo "starting core and worker..."
"${COMPOSE[@]}" start core worker
echo "restore completed"
