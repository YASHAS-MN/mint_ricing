#!/usr/bin/env bash
set -euo pipefail
source "$(dirname -- "$0")/common.sh"
check
printf 'Read-only checks passed. Native rendering and actual boot time still require on-device testing.\n'
