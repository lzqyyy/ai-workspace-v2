#!/usr/bin/env bash
# Create .env.production from .env.production.example with freshly generated secrets.
# Usage: bash deploy/init-env.sh your.domain.com
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TEMPLATE="$ROOT/.env.production.example"
TARGET="$ROOT/.env.production"
DOMAIN="${1:-your.domain.com}"

if [ ! -f "$TEMPLATE" ]; then
  echo "missing template: $TEMPLATE" >&2
  exit 1
fi
if [ -e "$TARGET" ]; then
  echo "refusing to overwrite existing $TARGET (remove it first if you really want to regenerate)" >&2
  exit 1
fi
if ! printf '%s' "$DOMAIN" | grep -Eq '^[A-Za-z0-9]([A-Za-z0-9.-]*[A-Za-z0-9])?$'; then
  echo "invalid domain: $DOMAIN" >&2
  exit 1
fi
if ! command -v openssl >/dev/null 2>&1; then
  echo "openssl is required to generate secrets" >&2
  exit 1
fi

hex64() { openssl rand -hex 32; }

sed \
  -e "s|^DOMAIN=.*|DOMAIN=$DOMAIN|" \
  -e "s|^APP_ORIGIN=.*|APP_ORIGIN=https://$DOMAIN|" \
  -e "s|^POSTGRES_PASSWORD=.*|POSTGRES_PASSWORD=$(hex64)|" \
  -e "s|^GRPC_WORKER_TOKEN=.*|GRPC_WORKER_TOKEN=$(hex64)|" \
  -e "s|^ACCOUNT_BOOTSTRAP_KEY=.*|ACCOUNT_BOOTSTRAP_KEY=$(hex64)|" \
  "$TEMPLATE" > "$TARGET"

chmod 600 "$TARGET"
echo "created $TARGET"
echo "next: edit MODEL_PROVIDER_* and MODEL_API_KEY, then start the stack with deploy/prod-up.sh"
