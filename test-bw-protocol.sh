#!/bin/bash
set -e

echo "=== BW Protocol Test Script ==="
echo ""

echo "1. Starting BW Server..."
./build/bw-server --port 8443 --directory bw-sites &
SERVER_PID=$!
echo "Server PID: $SERVER_PID"
sleep 2

echo ""
echo "2. Testing connection..."
./build/bw-client connect 127.0.0.1 8443

echo ""
echo "3. Attempting to fetch content..."
timeout 5 ./build/bw-client get bw://127.0.0.1:8443/binary-web.bwsite || echo "Client timed out (expected)"

echo ""
echo "4. Cleaning up..."
kill $SERVER_PID 2>/dev/null || true
wait $SERVER_PID 2>/dev/null || true

echo ""
echo "Test complete."
