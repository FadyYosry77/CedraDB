#!/bin/sh
set -eu

API_BASE_URL="${API_BASE_URL:-http://127.0.0.1:9100}"

put() {
    key="$1"
    value="$2"
    curl -s -X POST "$API_BASE_URL/api/kv/put" \
        -H "Content-Type: application/json" \
        -d "{\"key\":\"$key\",\"value\":\"$value\"}" >/dev/null
    echo "PUT $key"
}

put "user:1" "Linda"
put "user:2" "Ahmed"
put "user:3" "Mona"
put "product:1" "CedarDB hoodie"
put "product:2" "ShardFlow mug"
put "order:1001" "user:1 product:1 total:42"
put "order:1002" "user:2 product:2 total:18"
put "session:alpha" "active node dashboard demo"

echo "Demo data loaded through $API_BASE_URL"
