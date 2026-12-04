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
# A file moved into docs/ counts as changed at both paths.
#
# Usage: without_docs_only.sh <git repository> < commits > commits

set -uo pipefail
repo="${1:?the git repository}"

docs_only() {
    local file found=0
    # the paths as they are (-z doesn't quote them), both of a rename
    while IFS= read -r -d '' file; do
        [[ "${file}" == docs/* || "${file}" =~ \.(rst|md)$ ]] || return 1
        found=1
    done < <(git -C "${repo}" diff --no-renames --name-only -z "$1^1" "$1" \
        2> /dev/null)
    [[ "${found}" == 1 ]]
}

while read -r commit; do
    [[ -n "${commit}" ]] || continue
    docs_only "${commit}" || echo "${commit}"
done
