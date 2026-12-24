#!/usr/bin/env bash
# docs/examples/step40/tests.sh — 67 支官方測試、6 支 C 程式。在 repo 根目錄執行（要先建置過 build/dev、跑過官方測試；約 15 秒）。
bash tests/test_tlm_run.sh build/dev/bitexact build/dev/bitexact-tlm build/dev/fw
