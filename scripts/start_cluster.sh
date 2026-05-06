#!/bin/sh
set -eu

mkdir -p logs data/node1 data/node2 data/node3

if [ ! -f nodes.conf ]; then
    {
        echo "node1 127.0.0.1 7001"
        echo "node2 127.0.0.1 7002"
        echo "node3 127.0.0.1 7003"
    } > nodes.conf
fi

if [ ! -f shards.conf ]; then
    {
        echo "0 node1"
        echo "1 node1"
        echo "2 node1"
        echo "3 node2"
        echo "4 node2"
        echo "5 node2"
        echo "6 node3"
        echo "7 node3"
    } > shards.conf
fi

make

PID_FILE="logs/cedardb.pids"
: > "$PID_FILE"

./cedar-node --id node1 --port 7001 --data ./data/node1 --shards 8 > logs/node1.log 2>&1 &
echo "$!" >> "$PID_FILE"

./cedar-node --id node2 --port 7002 --data ./data/node2 --shards 8 > logs/node2.log 2>&1 &
echo "$!" >> "$PID_FILE"

./cedar-node --id node3 --port 7003 --data ./data/node3 --shards 8 > logs/node3.log 2>&1 &
echo "$!" >> "$PID_FILE"

./cedar-coordinator --port 9000 --http-port 9100 --nodes ./nodes.conf --shards ./shards.conf --shard-count 8 > logs/coordinator.log 2>&1 &
echo "$!" >> "$PID_FILE"

echo "CedarDB cluster started"
echo "PIDs: $PID_FILE"
echo "Logs: logs/"
echo "TCP coordinator: 127.0.0.1:9000"
echo "HTTP API: http://127.0.0.1:9100/api/health"
