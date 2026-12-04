#!/bin/bash

# Copyright (c) 2026 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Filters the master commits on stdin (one hash per line), leaving out those
# that change only the documentation: the files a commit changes against its
# first parent are all under docs/ or Markdown or reStructuredText files. Such
# a commit can't change the performance, so it gets no run in the history.
# Commits that change anything else, or whose changes can't be read, are kept.
#
# Usage: without_docs_only.sh <git repository> < commits > commits

set -uo pipefail
repo="${1:?the git repository}"

docs_only() {
    local files
    files=$(git -C "${repo}" diff --name-only "$1^1" "$1" 2> /dev/null) ||
        return 1
    [[ -n "${files}" ]] || return 1
    ! grep -qvE '^docs/|\.(rst|md)$' <<< "${files}"
}

while read -r commit; do
    [[ -n "${commit}" ]] || continue
    docs_only "${commit}" || echo "${commit}"
done
