#!/bin/bash
set -euo pipefail
FLAVOR=${FLAVOR:-alpine}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
DIR=$ROOT/tools/ci-image/$FLAVOR
[ -f "$DIR/Dockerfile" ] || { echo "no CI image flavor '$FLAVOR' (tools/ci-image/$FLAVOR/Dockerfile)" >&2; exit 2; }
CONTENT=$(cd "$DIR" && find . -type f -print0 | sort -z | xargs -0 sha256sum | sha256sum | cut -c1-16)
ARCH=$(uname -m | sed 's/x86_64/amd64/; s/aarch64/arm64/')
OWNER=$(echo "${GITHUB_REPOSITORY_OWNER:-anentrypoint}" | tr '[:upper:]' '[:lower:]')
IMAGE=ghcr.io/$OWNER/mc-420-ci-$FLAVOR:$CONTENT-$ARCH
if [ -n "${REGISTRY_TOKEN:-}" ]; then
  echo "$REGISTRY_TOKEN" | docker login ghcr.io -u "${REGISTRY_USER:-ci}" --password-stdin > /dev/null
fi
pull() {
  for attempt in 1 2 3; do
    docker pull -q "$IMAGE" > /dev/null 2>&1 && return 0
    docker manifest inspect "$IMAGE" > /dev/null 2>&1 || return 1
    sleep $((attempt * 10))
  done
  return 1
}
if pull; then
  echo "pulled $IMAGE"
else
  echo "::notice::building $IMAGE (not in the registry yet)"
  docker build -t "$IMAGE" "$DIR"
  docker push -q "$IMAGE" > /dev/null || echo "::warning::could not push $IMAGE; this job uses its own build"
fi
[ -z "${GITHUB_ENV:-}" ] || echo "CI_IMAGE=$IMAGE" >> "$GITHUB_ENV"
docker run --rm "$IMAGE" sh -c 'echo "toolchain: $(gcc --version | head -n1) | $( (faust --version 2> /dev/null || echo no faust) | head -n1) | $(cmake --version | head -n1)"'
echo "$IMAGE"
