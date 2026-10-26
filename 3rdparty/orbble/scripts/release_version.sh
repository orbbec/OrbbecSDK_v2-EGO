#!/usr/bin/env bash

resolve_release_version() {
  local override="${1:-}"
  local override_trimmed="${override//[[:space:]]/}"
  if [[ -n "${override_trimmed}" ]]; then
    printf '%s\n' "${override}"
    return 0
  fi

  local helper_dir
  local project_root
  local version_file
  local version

  helper_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
  project_root="$(cd "${helper_dir}/.." && pwd)"
  version_file="${project_root}/VERSION"

  if [[ ! -f "${version_file}" ]]; then
    echo "Release version file not found: ${version_file}" >&2
    return 1
  fi

  version="$(tr -d '\r\n' < "${version_file}")"
  if [[ -z "${version}" ]]; then
    echo "Release version file is empty: ${version_file}" >&2
    return 1
  fi

  printf '%s\n' "${version}"
}
