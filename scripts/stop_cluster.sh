#!/bin/sh
set -eu

PID_FILE="logs/cedardb.pids"

if [ ! -f "$PID_FILE" ]; then
    echo "No PID file found at $PID_FILE"
    exit 0
fi

while IFS= read -r pid; do
    if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
        kill "$pid" 2>/dev/null || true
    fi
done < "$PID_FILE"

rm -f "$PID_FILE"
echo "CedarDB cluster stopped"
