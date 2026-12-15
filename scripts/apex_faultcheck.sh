#!/usr/bin/env bash
cd "$(dirname "$0")/.."
node tests/record.mjs 25 &
R=$!
sleep 4
python3 tests/fault_test.py
wait $R
