#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE_TAG="${FW_DOCS_DOCKER_IMAGE:-packetrf-docs:latest}"

if ! command -v docker >/dev/null 2>&1; then
    echo "docker is not installed or not in PATH" >&2
    exit 1
fi

echo "[docs-docker] Building image: ${IMAGE_TAG}"
docker build -t "${IMAGE_TAG}" -f "${ROOT_DIR}/docs/_tooling/docker/Dockerfile" "${ROOT_DIR}/docs/_tooling/docker"

echo "[docs-docker] Generating docs in container"
docker run --rm \
    --user "$(id -u):$(id -g)" \
    --volume "${ROOT_DIR}:${ROOT_DIR}" \
    --workdir "${ROOT_DIR}" \
    "${IMAGE_TAG}" \
    bash -lc "cmake --workflow --preset docs"

echo "[docs-docker] Done: ${ROOT_DIR}/build-host-docs/docs/html/index.html"
