#!/usr/bin/env bash
# Runaria: kompiluje i uruchamia testy rdzenia autoaktualizacji w kontenerze (g++, OpenSSL, ssh-keygen).
# Użycie: tests/runaria/uruchom.sh   (wymaga Dockera; na VPS: sudo)
set -euo pipefail
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
docker build -q -t runaria-test-aktualizacji:1 - >/dev/null <<'DOCKERFILE'
FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends g++ libssl-dev nlohmann-json3-dev openssh-client \
 && rm -rf /var/lib/apt/lists/*
DOCKERFILE
docker run --rm --network none -v "$REPO:/src:ro" -w /tmp runaria-test-aktualizacji:1 bash -c '
  g++ -std=c++20 -O1 -Wall -Wextra -fsanitize=address,undefined -I/src/src \
      /src/src/framework/core/runaria_aktualizacja_rdzen.cpp /src/tests/runaria/test_aktualizacji.cpp \
      -lcrypto -o test && ./test'
