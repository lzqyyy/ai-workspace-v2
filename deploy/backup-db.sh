#!/usr/bin/env bash
# Back up the production PostgreSQL database as a gzipped SQL dump.
# Usage: bash deploy/backup-db.sh
# Cron example: 0 3 * * * cd /opt/ai-workspace-v2 && bash deploy/backup-db.sh >> /var/log/aw2-backup.log 2>&1
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ENV_FILE="${ENV_FILE:-$ROOT/.env.production}"
COMPOSE_FILE="$ROOT/deploy/docker-compose.production.yml"
PROJECT="${COMPOSE_PROJECT_NAME:-ai-workspace-v2-prod}"
BACKUP_DIR="${BACKUP_DIR:-$ROOT/backups}"
KEEP_DAYS="${BACKUP_KEEP_DAYS:-30}"

[ -f "$ENV_FILE" ] || { echo "missing $ENV_FILE" >&2; exit 1; }
read_env() {
  sed -n "s/^$1=//p" "$ENV_FILE" | tail -n 1 | tr -d '\r' | sed 's/^"//; s/"$//'
}
DB_USER="$(read_env POSTGRES_USER)"; DB_USER="${DB_USER:-workspace}"
DB_NAME="$(read_env POSTGRES_DB)"; DB_NAME="${DB_NAME:-workspace}"

mkdir -p "$BACKUP_DIR"
OUT="$BACKUP_DIR/workspace-$(date +%Y%m%d-%H%M%S).sql.gz"
TMP="$OUT.part"
trap 'rm -f "$TMP"' EXIT

docker compose --env-file "$ENV_FILE" -f "$COMPOSE_FILE" -p "$PROJECT" \
  exec -T postgres pg_dump -U "$DB_USER" -d "$DB_NAME" --clean --if-exists \
  | gzip -c > "$TMP"
mv "$TMP" "$OUT"
echo "backup written: $OUT ($(du -h "$OUT" | cut -f1))"

# Retention: remove dumps older than KEEP_DAYS.
find "$BACKUP_DIR" -type f -name 'workspace-*.sql.gz' -mtime +"$KEEP_DAYS" -delete
echo "retention: kept dumps newer than ${KEEP_DAYS} days"
