#!/usr/bin/env bash
set -euo pipefail
project_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
: "${IDF_PATH:?Activate ESP-IDF or set IDF_PATH}"
export ESP_IDF_VERSION="${ESP_IDF_VERSION:-6.0.2}"
export IDF_COMPONENT_MANAGER=0
idf_python="${IDF_PYTHON_ENV_PATH:+${IDF_PYTHON_ENV_PATH}/bin/python}"
idf_python="${idf_python:-python3}"
"$idf_python" "$IDF_PATH/tools/idf.py" -C "$project_root/platforms/esp32_s3" \
  -B "$project_root/build/esp32_16mb" -DIDF_TARGET=esp32s3 \
  -DSDKCONFIG="$project_root/build/esp32_16mb/sdkconfig" \
  -DSDKCONFIG_DEFAULTS="$project_root/platforms/esp32_s3/sdkconfig.16mb.defaults" build
