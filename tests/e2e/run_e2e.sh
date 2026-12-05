#!/usr/bin/env bash
# AegisFS 2.0 — Automated End-to-End Verification Suite (Scenarios 1–5 in Docker)
#
# Usage:
#   ./tests/e2e/run_e2e.sh              # Full official run (300s real disconnect!)
#   ./tests/e2e/run_e2e.sh --fast       # Quick smoke run (15s real disconnect)
#   OFFLINE_SECONDS=60 ./tests/e2e/run_e2e.sh

set -euo pipefail

# Prevent Git Bash (MSYS2 on Windows) from rewriting Linux container paths like /tmp/...
export MSYS_NO_PATHCONV=1

COMPOSE_FILE="deploy/docker-compose.yml"
NET_NAME="aegisfs_net"
OFFLINE_SECONDS="${OFFLINE_SECONDS:-300}"
DEMO_FILE_MB="${DEMO_FILE_MB:-20}"

if [[ "${1:-}" == "--fast" ]]; then
    OFFLINE_SECONDS=15
    DEMO_FILE_MB=2
fi

dc() {
    docker compose -f "${COMPOSE_FILE}" "$@"
}

log_step() {
    printf '\n\033[1;36m=== %s ===\033[0m\n' "$1"
}

log_pass() {
    printf '\033[1;32m[PASS]\033[0m %s\n' "$1"
}

log_fail() {
    printf '\033[1;31m[FAIL]\033[0m %s\n' "$1" >&2
    exit 1
}

now_ms() {
    date +%s%3N
}

cleanup_safety() {
    # Always restore network & storage-2 if script is interrupted mid-chaos.
    docker network connect "${NET_NAME}" client-a >/dev/null 2>&1 || true
    dc start storage-2 >/dev/null 2>&1 || true
}
trap cleanup_safety EXIT

wait_for_cluster() {
    log_step "Booting 6-container AegisFS Chaos Lab"
    dc down -v --remove-orphans >/dev/null 2>&1 || true
    dc up --build -d

    echo "Waiting for Coordinator (:8080) and 3 Storage Nodes heartbeats..."
    for _ in $(seq 1 30); do
        if curl -sf --max-time 3 http://127.0.0.1:8080/api/status | grep -q '"alive_nodes":3'; then
            log_pass "Coordinator + 3 Storage Nodes ONLINE"
            return 0
        fi
        sleep 1
    done
    dc logs --tail=40
    log_fail "Cluster did not reach 3 alive storage nodes within 30s"
}

scenario_1_two_clients_and_cache() {
    log_step "Scenario 1: Two Clients Sharing (${DEMO_FILE_MB} MiB) + Cold vs. Warm Cache"

    dc exec -T client-a sh -c "mkdir -p /data/e2e_out && dd if=/dev/urandom of=/data/e2e_out/demo.bin bs=1M count=${DEMO_FILE_MB} 2>/dev/null"
    dc exec -T client-b sh -c "mkdir -p /data/e2e_out"
    SRC_SHA="$(dc exec -T client-a sha256sum /data/e2e_out/demo.bin | awk '{print $1}')"

    dc exec -T client-a aegis-client upload /data/e2e_out/demo.bin demo20m.bin

    T0="$(now_ms)"
    dc exec -T client-b aegis-client download demo20m.bin /data/e2e_out/b_cold.bin
    T1="$(now_ms)"
    COLD_MS=$((T1 - T0))

    T2="$(now_ms)"
    dc exec -T client-b aegis-client download demo20m.bin /data/e2e_out/b_warm.bin
    T3="$(now_ms)"
    WARM_MS=$((T3 - T2))

    COLD_SHA="$(dc exec -T client-b sha256sum /data/e2e_out/b_cold.bin | awk '{print $1}')"
    WARM_SHA="$(dc exec -T client-b sha256sum /data/e2e_out/b_warm.bin | awk '{print $1}')"

    [[ "${SRC_SHA}" == "${COLD_SHA}" ]] || log_fail "Cold download SHA-256 mismatch!"
    [[ "${SRC_SHA}" == "${WARM_SHA}" ]] || log_fail "Warm cache SHA-256 mismatch!"

    log_pass "Scenario 1 PASSED | SHA-256=${SRC_SHA:0:16}... | Cold=${COLD_MS}ms vs WarmCache=${WARM_MS}ms"
}

scenario_2_and_3_offline_and_conflict() {
    log_step "Scenario 2 & 3: Real ${OFFLINE_SECONDS}s Disconnect, Restart Persistence & Conflict Sync"

    # Seed report.txt v1 on both Client A and Client B caches.
    dc exec -T client-a sh -c 'printf "report version 1\n" > /data/e2e_out/report_v1.txt'
    dc exec -T client-a aegis-client upload /data/e2e_out/report_v1.txt report.txt
    dc exec -T client-b aegis-client download report.txt /data/e2e_out/b_v1.txt

    # Real network partition (no fake UI toggle!)
    echo "Disconnecting client-a from ${NET_NAME} for ${OFFLINE_SECONDS}s..."
    docker network disconnect "${NET_NAME}" client-a
    DISCONNECT_START="$(date +%s)"

    # Wait for real OP_PING timeout -> OFFLINE
    OFFLINE_OK=0
    for _ in $(seq 1 20); do
        if curl -sf --max-time 3 http://127.0.0.1:8081/local/status | grep -q '"state":"OFFLINE"'; then
            OFFLINE_OK=1
            break
        fi
        sleep 1
    done
    [[ "${OFFLINE_OK}" -eq 1 ]] || log_fail "client-a did not transition to OFFLINE after network cut"
    log_pass "client-a detected real OFFLINE via OP_PING timeout"

    # Offline cached read must still work.
    dc exec -T client-a aegis-client download report.txt /data/e2e_out/a_cached.txt
    dc exec -T client-a grep -q "report version 1" /data/e2e_out/a_cached.txt || log_fail "Offline cached read failed"

    # Queue offline edit to report.txt (base_version=1) + brand new offline_notes.txt.
    dc exec -T client-a sh -c 'printf "offline edit by client A\n" > /data/e2e_out/report_a.txt'
    dc exec -T client-a sh -c 'printf "created while disconnected\n" > /data/e2e_out/offline_notes.txt'
    A_EDIT_SHA="$(dc exec -T client-a sha256sum /data/e2e_out/report_a.txt | awk '{print $1}')"
    A_NEW_SHA="$(dc exec -T client-a sha256sum /data/e2e_out/offline_notes.txt | awk '{print $1}')"

    dc exec -T client-a aegis-client upload /data/e2e_out/report_a.txt report.txt
    dc exec -T client-a aegis-client upload /data/e2e_out/offline_notes.txt offline_notes.txt

    # Restart client-a while STILL offline -> verify PENDING queue survives restart!
    echo "Restarting client-a while disconnected to verify SQLite pending_ops durability..."
    dc restart client-a
    sleep 4
    curl -sf --max-time 3 http://127.0.0.1:8081/local/queue | grep -q '"sync_state":"PENDING"' \
        || log_fail "PENDING queue lost after client-a restart!"
    log_pass "Scenario 2 offline cached read + PENDING queue survival across restart verified"

    # Online Client B commits report.txt v2 while A is disconnected.
    dc exec -T client-b sh -c 'printf "online v2 by client B\n" > /data/e2e_out/report_b_v2.txt'
    B_V2_SHA="$(dc exec -T client-b sha256sum /data/e2e_out/report_b_v2.txt | awk '{print $1}')"
    dc exec -T client-b aegis-client upload /data/e2e_out/report_b_v2.txt report.txt

    # Hold real disconnect until OFFLINE_SECONDS has elapsed.
    NOW_SEC="$(date +%s)"
    ELAPSED=$((NOW_SEC - DISCONNECT_START))
    if (( ELAPSED < OFFLINE_SECONDS )); then
        REMAINING=$((OFFLINE_SECONDS - ELAPSED))
        echo "Holding real disconnect for remaining ${REMAINING}s (total ${OFFLINE_SECONDS}s)..."
        sleep "${REMAINING}"
    fi

    echo "Reconnecting client-a to ${NET_NAME}..."
    docker network connect "${NET_NAME}" client-a

    # Wait for reconnect ONLINE + FIFO sync completion.
    SYNC_DONE=0
    for _ in $(seq 1 25); do
        if curl -sf --max-time 3 http://127.0.0.1:8081/local/status | grep -q '"state":"ONLINE"' && \
           curl -sf --max-time 3 http://127.0.0.1:8080/api/files | grep -q '"name":"offline_notes.txt"' && \
           curl -sf --max-time 3 http://127.0.0.1:8080/api/files | grep -q 'report\.conflict-client-a-'; then
            SYNC_DONE=1
            break
        fi
        sleep 1
    done
    [[ "${SYNC_DONE}" -eq 1 ]] || log_fail "Reconnect sync or conflict copy did not appear in time"

    # Verify B downloads offline_notes.txt cleanly.
    dc exec -T client-b aegis-client download --no-cache offline_notes.txt /data/e2e_out/b_notes.txt
    GOT_NEW_SHA="$(dc exec -T client-b sha256sum /data/e2e_out/b_notes.txt | awk '{print $1}')"
    [[ "${GOT_NEW_SHA}" == "${A_NEW_SHA}" ]] || log_fail "Synced offline_notes.txt SHA-256 mismatch"

    # Verify report.txt stayed at B's v2.
    dc exec -T client-b aegis-client download --no-cache report.txt /data/e2e_out/b_check_v2.txt
    GOT_V2_SHA="$(dc exec -T client-b sha256sum /data/e2e_out/b_check_v2.txt | awk '{print $1}')"
    [[ "${GOT_V2_SHA}" == "${B_V2_SHA}" ]] || log_fail "Primary report.txt v2 was overwritten!"

    # Verify conflict copy holds A's exact bytes.
    CONFLICT_NAME="$(curl -sf http://127.0.0.1:8080/api/files | grep -oE 'report\.conflict-client-a-[0-9]+(-[0-9]+)?\.txt' | head -n 1)"
    [[ -n "${CONFLICT_NAME}" ]] || log_fail "Could not extract conflict filename from /api/files"
    dc exec -T client-b aegis-client download --no-cache "${CONFLICT_NAME}" /data/e2e_out/b_conflict.txt
    GOT_CF_SHA="$(dc exec -T client-b sha256sum /data/e2e_out/b_conflict.txt | awk '{print $1}')"
    [[ "${GOT_CF_SHA}" == "${A_EDIT_SHA}" ]] || log_fail "Conflict copy SHA-256 does not match Client A edit!"

    log_pass "Scenario 2 & 3 PASSED | offline=${OFFLINE_SECONDS}s | v2 preserved | conflict=${CONFLICT_NAME}"
}

scenario_4_storage_kill_and_self_heal() {
    log_step "Scenario 4: Storage Node Kill (storage-2) -> Failover Read & RF=2 Self-Healing"

    EXPECTED_SHA="$(dc exec -T client-a sha256sum /data/e2e_out/demo.bin | awk '{print $1}')"

    KILL_T0="$(now_ms)"
    dc kill storage-2

    # Uncached download MUST fail over transparently to surviving replica.
    dc exec -T client-b aegis-client download --no-cache demo20m.bin /data/e2e_out/b_failover.bin
    FAILOVER_SHA="$(dc exec -T client-b sha256sum /data/e2e_out/b_failover.bin | awk '{print $1}')"
    [[ "${FAILOVER_SHA}" == "${EXPECTED_SHA}" ]] || log_fail "Failover download SHA-256 mismatch!"
    log_pass "Uncached failover download succeeded immediately after killing storage-2"

    # Measure detection (~9-10s) and self-healing completion (degraded_files back to 0).
    DETECT_MS=0
    HEAL_MS=0
    for _ in $(seq 1 35); do
        STATUS_JSON="$(curl -sf http://127.0.0.1:8080/api/status || true)"
        if [[ "${DETECT_MS}" -eq 0 ]] && echo "${STATUS_JSON}" | grep -q '"offline_nodes":1'; then
            DETECT_MS=$(($(now_ms) - KILL_T0))
            echo "Detected storage-2 OFFLINE in ${DETECT_MS} ms"
        fi
        if [[ "${DETECT_MS}" -gt 0 ]] && echo "${STATUS_JSON}" | grep -q '"degraded_files":0'; then
            HEAL_MS=$(($(now_ms) - KILL_T0))
            break
        fi
        sleep 1
    done
    [[ "${HEAL_MS}" -gt 0 ]] || log_fail "RF=2 self-healing did not restore degraded_files=0 within 35s"

    log_pass "Scenario 4 PASSED | Detect=${DETECT_MS}ms | RF=2 Healed=${HEAL_MS}ms"
}

scenario_5_coordinator_restart() {
    log_step "Scenario 5: Coordinator Restart Durability"

    EXPECTED_SHA="$(dc exec -T client-a sha256sum /data/e2e_out/demo.bin | awk '{print $1}')"
    dc restart coordinator

    for _ in $(seq 1 20); do
        if curl -sf http://127.0.0.1:8080/api/status | grep -q '"coordinator":"OK"'; then
            break
        fi
        sleep 1
    done

    dc exec -T client-b aegis-client ls | grep -q "demo20m.bin" \
        || log_fail "Metadata missing after Coordinator restart!"
    dc exec -T client-b aegis-client download --no-cache demo20m.bin /data/e2e_out/b_post_restart.bin
    POST_SHA="$(dc exec -T client-b sha256sum /data/e2e_out/b_post_restart.bin | awk '{print $1}')"
    [[ "${POST_SHA}" == "${EXPECTED_SHA}" ]] || log_fail "Post-restart download SHA-256 mismatch!"

    log_pass "Scenario 5 PASSED | Metadata & replica pointers survived Coordinator restart"
}

main() {
    wait_for_cluster
    scenario_1_two_clients_and_cache
    scenario_2_and_3_offline_and_conflict
    scenario_4_storage_kill_and_self_heal
    scenario_5_coordinator_restart

    echo ""
    echo "============================================================"
    echo " ALL E2E SCENARIOS (1-5) PASSED! (offline=${OFFLINE_SECONDS}s)"
    echo "============================================================"
}

main "$@"
