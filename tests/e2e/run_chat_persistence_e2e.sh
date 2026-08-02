#!/usr/bin/env bash
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$PROJECT_DIR"

export APP_HOST_PORT="${APP_HOST_PORT:-8117}"
export MYSQL_HOST_PORT="${MYSQL_HOST_PORT:-13306}"
export REDIS_HOST_PORT="${REDIS_HOST_PORT:-16379}"
export RABBITMQ_HOST_PORT="${RABBITMQ_HOST_PORT:-15673}"
export RABBITMQ_MANAGEMENT_PORT="${RABBITMQ_MANAGEMENT_PORT:-15672}"

RESULTS_DIR="$PROJECT_DIR/tests/e2e/results"
mkdir -p "$RESULTS_DIR"

echo "[E2E] Building and starting the Compose stack"
docker compose up -d --build

wait_for_app() {
    local attempts=0
    until curl --silent --show-error --fail \
        "http://127.0.0.1:${APP_HOST_PORT}/entry" >/dev/null; do
        attempts=$((attempts + 1))
        if (( attempts >= 60 )); then
            echo "[E2E] Application did not become ready" >&2
            return 1
        fi
        sleep 2
    done
}

wait_for_app

IMAGE_ID="$(docker compose images -q app)"
if [[ -z "$IMAGE_ID" ]]; then
    echo "[E2E] Unable to locate the app image" >&2
    exit 1
fi

run_test() {
    docker run --rm --network host \
        --user "$(id -u):$(id -g)" \
        --workdir /app \
        --volume "$RESULTS_DIR:/app/tests/e2e/results" \
        "$IMAGE_ID" \
        ./out/build/x64-Debug/chat_persistence_e2e \
        --base-url "http://127.0.0.1:${APP_HOST_PORT}" \
        --db-host 127.0.0.1 \
        --db-port "$MYSQL_HOST_PORT" \
        --redis-host 127.0.0.1 \
        --redis-port "$REDIS_HOST_PORT" \
        "$@"
}

cleanup_on_failure() {
    local exit_code=$?
    if (( exit_code != 0 )); then
        echo "[E2E] Failure detected; cleaning temporary test data" >&2
        run_test --phase cleanup || true
    fi
    exit "$exit_code"
}
trap cleanup_on_failure EXIT

echo "[E2E] Phase 1: register, login, chat and database verification"
run_test --phase prepare

echo "[E2E] Restarting only chat-app"
docker compose restart app
wait_for_app

echo "[E2E] Phase 2: re-login and history recovery verification"
run_test --phase verify

trap - EXIT
echo "[E2E] PASS"
echo "[E2E] JSON: $RESULTS_DIR/chat_persistence_latest.json"
echo "[E2E] Markdown: $RESULTS_DIR/chat_persistence_latest.md"
