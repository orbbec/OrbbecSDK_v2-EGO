#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

CXX_STANDARD="${ORBBLE_CXX_STANDARD:-11}"
STANDARD_FROM_FLAG=0

usage() {
  cat <<'EOF'
Usage: ./scripts/build_linux.sh [options] [build-dir] [build-type]

Options:
  --cxx17                    Build the self-developed targets at C++17
                             (shorthand for ORBBLE_CXX_STANDARD=17).
  --cxx-standard=<11|14|17>  Explicit language standard; --cxx17 is shorthand.
  -h, --help                 Show this help.

Environment: ORBBLE_LINUX_BACKEND, ORBBLE_CXX_STANDARD.

Examples:
  ./scripts/build_linux.sh --cxx17
  ./scripts/build_linux.sh --cxx17 build/linux-cpp17 Release
  ./scripts/build_linux.sh build/linux Debug
EOF
}

POSITIONAL=()
while [[ $# -gt 0 ]]; do
  case "$1" in
    --cxx17|--cpp17)
      CXX_STANDARD="17"
      STANDARD_FROM_FLAG=1
      shift
      ;;
    --cxx-standard=*)
      CXX_STANDARD="${1#*=}"
      STANDARD_FROM_FLAG=1
      shift
      ;;
    --cxx-standard)
      if [[ $# -lt 2 ]]; then
        echo "Missing value for --cxx-standard (expected 11, 14 or 17)." >&2
        usage >&2
        exit 1
      fi
      CXX_STANDARD="$2"
      STANDARD_FROM_FLAG=1
      shift 2
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    --)
      shift
      while [[ $# -gt 0 ]]; do POSITIONAL+=("$1"); shift; done
      break
      ;;
    -*)
      echo "Unknown option: $1" >&2
      usage >&2
      exit 1
      ;;
    *)
      POSITIONAL+=("$1")
      shift
      ;;
  esac
done

if [[ "${CXX_STANDARD}" != "11" && "${CXX_STANDARD}" != "14" && "${CXX_STANDARD}" != "17" ]]; then
  echo "Unsupported C++ standard: '${CXX_STANDARD}' (expected 11, 14 or 17)." >&2
  exit 1
fi

BUILD_DIR=""
BUILD_TYPE="Release"
if [[ ${#POSITIONAL[@]} -gt 0 ]]; then BUILD_DIR="${POSITIONAL[0]}"; fi
if [[ ${#POSITIONAL[@]} -gt 1 ]]; then BUILD_TYPE="${POSITIONAL[1]}"; fi
BACKEND="${ORBBLE_LINUX_BACKEND:-native}"

if [[ -z "${BUILD_DIR}" ]]; then
  # A C++17 build gets its own directory so it never reuses a cache that was
  # configured for the product's default standard.
  if [[ "${CXX_STANDARD}" == "17" && "${STANDARD_FROM_FLAG}" == "1" ]]; then
    BUILD_DIR="build/linux-${BACKEND}-cpp17"
  else
    BUILD_DIR="build/linux-${BACKEND}"
  fi
fi

if [[ "${BUILD_DIR}" != /* ]]; then
  BUILD_DIR="${PROJECT_ROOT}/${BUILD_DIR}"
fi

cmake -S "${PROJECT_ROOT}" -B "${BUILD_DIR}" \
  -DCMAKE_BUILD_TYPE="${BUILD_TYPE}" \
  -DORBBLE_BACKEND="${BACKEND}" \
  -DORBBLE_CXX_STANDARD="${CXX_STANDARD}" \
  -DORBBLE_BUILD_DEMO=ON
cmake --build "${BUILD_DIR}" --config "${BUILD_TYPE}"

echo "Linux build completed: ${BUILD_DIR} (${BUILD_TYPE}, backend=${BACKEND}, cxx=${CXX_STANDARD})"
