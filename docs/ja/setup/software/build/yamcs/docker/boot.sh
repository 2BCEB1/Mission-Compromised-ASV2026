#!/bin/bash
# Yamcs startup wrapper.
#
#   1. In the background, wait for Yamcs to come up and load the command-history seed.
#   2. Remove everything used to load it (payload, metadata, and this script).
#   3. In the foreground, exec yamcsd as PID 1.
#
# The runtime image has no python3. The seed is converted at build time into the exact
# HTTP body that writeRows expects, so this script only has to POST it with curl
# (generator: build/yamcs/seed/make_seed_blob.py).

set -u
SEED_DIR=/opt/yamcs/.seed
BODY="$SEED_DIR/seed_body.bin"
META="$SEED_DIR/seed_meta.txt"
Y=http://127.0.0.1:8090
AUTH="-u admin:admin"

# Log to stdout only, so it reaches `docker logs yamcs`. A log file written inside the
# container would outlive the seed files this script deletes.
seed() {
  echo "[seed] $(date -u +%FT%TZ) start"

  # Wait for the Yamcs API, up to 180 seconds.
  for i in $(seq 1 180); do
    code=$(curl -s -o /dev/null -w '%{http_code}' $AUTH "$Y/api/archive/cfs/tables/cmdhist" || true)
    [ "$code" = "200" ] && break
    sleep 1
  done
  if [ "${code:-}" != "200" ]; then
    echo "[seed] cannot reach cmdhist (last=${code:-none}); skipping seed"
    rm -rf "$SEED_DIR"; rm -f "$0"; return
  fi
  echo "[seed] cmdhist reachable (${i}s)"

  # Future-date check. The master data ends 2026-08-05; starting before that leaves
  # history entries dated in the future.
  MAX=$(sed -n 's/^max=//p' "$META" 2>/dev/null)
  if [ -n "$MAX" ] && [ "$(date -u +%FT%TZ)" \< "$MAX" ]; then
    echo "[seed] WARNING: newest history entry is in the future ($MAX); rebuild with --weeks"
  fi

  n=$(curl -s $AUTH -X POST -H 'Content-Type: application/protobuf' \
        --data-binary @"$BODY" "$Y/api/archive/cfs/tables/cmdhist:writeRows")
  echo "[seed] writeRows -> $n"

  # writeRows does not update the histogram. Without this the entries never appear
  # under Commands in the web UI.
  curl -s -o /dev/null $AUTH -X POST -H 'Content-Type: application/json' -d '{}' \
       "$Y/api/archive/cfs/tables/cmdhist:rebuildHistogram"
  echo "[seed] rebuildHistogram done"

  rm -rf "$SEED_DIR"
  rm -f "$0"
  echo "[seed] $(date -u +%FT%TZ) cleanup complete (seed data and this script removed)"
}

if [ -f "$BODY" ]; then
  seed &
fi

exec /opt/yamcs/bin/yamcsd "$@"
