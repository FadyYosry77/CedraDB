# CedarDB Console

CedarDB Console is a static HTML/CSS/JavaScript dashboard for monitoring and operating a local CedarDB cluster. It talks to the coordinator HTTP API and does not require npm, a bundler, or a frontend framework.

## Purpose

The console gives a future web dashboard a simple starting point:

- cluster health and node metrics
- shard metrics and distribution
- ShardFlow rebalance planning and apply
- key-value PUT, GET, and DELETE
- frontend action logs

## API Endpoints Used

- `GET /api/health`
- `GET /api/cluster/status`
- `GET /api/cluster/shards`
- `GET /api/rebalance/plan`
- `POST /api/rebalance/apply`
- `POST /api/kv/put`
- `GET /api/kv/get?key=<key>`
- `POST /api/kv/delete`

## Dashboard Sections

- Overview: node cards and cluster totals.
- Shards: shard table, node filter, sorting, and shard distribution badges.
- Rebalance: generated migration plan and apply action.
- Key Explorer: PUT, GET, and DELETE forms.
- Logs: frontend-only action log with timestamps.

## Run

Start the cluster with coordinator HTTP enabled:

```sh
./cedar-coordinator \
  --port 9000 \
  --http-port 9100 \
  --nodes ./nodes.conf \
  --shards ./shards.conf \
  --shard-count 8 \
  --node-capacity-bytes 1000000000
```

Serve the dashboard:

```sh
python3 -m http.server 8080 -d dashboard
```

Open:

```text
http://127.0.0.1:8080
```

The default API base URL is:

```text
http://127.0.0.1:9100
```

## Troubleshooting

- If the dashboard says the API is unreachable, check that `cedar-coordinator` is running with `--http-port 9100`.
- If a browser reports a CORS error, confirm the coordinator HTTP API is the current build and sends `Access-Control-Allow-Origin: *`.
- If data looks stale, click `Connect / Refresh`.
- If key operations fail, check that storage nodes are running and reachable from the coordinator.
- The current HTTP JSON parser is intentionally simple and expects basic request bodies such as `{"key":"user:1","value":"Linda"}`.
