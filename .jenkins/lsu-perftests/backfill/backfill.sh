#!/bin/bash -l

# Copyright (c) 2026 Hartmut Kaiser
#
# SPDX-License-Identifier: BSL-1.0
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

# Adds the runs of the master commits in commits.txt (oldest first) to the
# performance history as the HPX-performance-history job would: the steps of
# the lane's batch.sh with HPX_PERFTESTS_HISTORY=1 and HPX_PERFTESTS_REPORT_ALL=1
# on the node of a held allocation (without the CDash submits), then the steps
# of upload_history.sh into the local clone upload/data, without pushing
# (push.sh pushes). No Jenkins build: BUILD_NUMBER is unset (the directories
# of the runs end in -b0), the build line of each run's README says it ran
# outside Jenkins. Commits already in runs.tsv are skipped, so the script can
# be run again with the same list; before it starts the benchmarks of a
# commit, it looks again at the history on GitHub, which another build may
# have added the commit's run to meanwhile. A commit whose reports an earlier start
# kept in runs/ (for example a run committed but not pushed before the clone
# was replaced) is added again from them, without running the benchmarks, if
# that run succeeded.
#
# The benchmarks and the lane scripts are those of each commit. The reports
# and the history are drawn by perftests_plot.py, perftests_timeline.py and
# upload_history.sh of the HPX tree this script is in, so that all runs added
# are drawn the same way.
#
# The commits are checked out in a tree at a path of the same length as the
# Jenkins workspace (/work/jenkins/workspace/HPX-performance-history): the
# length of the source and build paths moves the code (__FILE__ strings), so
# runs built at paths of other lengths aren't comparable with those of
# Jenkins.
#
# Usage: backfill.sh <job id of the held allocation>
#
#   PERFTEST_BACKFILL_DIR  the work directory: commits.txt, the log of every
#                          run (runs/), the clone of the data repository
#                          (upload/data) and the generated scripts (gen/)
#   PERFTEST_BACKFILL_SRC  the tree the commits are checked out in, a worktree
#                          of the HPX tree this script is in (added if missing)
#   PERFTEST_BACKFILL_CPUS the cores of the lane steps (default 40)
#   PERFTEST_HISTORY_REPO  the data repository (default hpx-performance)
#   PERFTEST_BACKFILL_BY   who adds the runs, for their READMEs (default: they
#                          ran outside Jenkins); backfill_history.sh sets it
#
# Runs on the login node (the upload needs the network), the lane steps via
# srun in the allocation. See README.md.
set -u
base="${PERFTEST_BACKFILL_DIR:?the work directory}"
src="${PERFTEST_BACKFILL_SRC:?the tree the commits are checked out in}"
job="${1:?the job id of the held allocation}"
cpus="${PERFTEST_BACKFILL_CPUS:-40}"
history_repo="${PERFTEST_HISTORY_REPO:-https://github.com/TheHPXProject/hpx-performance.git}"
# who adds the runs, for the build line of their READMEs (no slashes)
if [[ -n "${PERFTEST_BACKFILL_BY:-}" ]]; then
    added_by="Added later by ${PERFTEST_BACKFILL_BY//\//-}"
else
    added_by="Ran outside Jenkins"
fi
jenkins_src=/work/jenkins/workspace/HPX-performance-history
hpx="$(cd "$(dirname "$0")/../../.." && pwd)"
lane=${src}/.jenkins/lsu-perftests
gen=${base}/gen
export JOB_URL=https://rostam.cct.lsu.edu/jenkins/job/HPX-performance-history/
export PERFTEST_HISTORY_WORK_DIR=${base}/upload
log() { echo "$(date '+%F %T') $*"; }

if (( ${#src} != ${#jenkins_src} )); then
    log "${src} has ${#src} characters, ${jenkins_src} has ${#jenkins_src}, stopping"
    exit 1
fi
node=$(squeue -h -j "${job}" -o %N 2> /dev/null)
if [[ -z "${node}" ]]; then
    log "job ${job} isn't running, stopping"
    exit 1
fi
mkdir -p "${gen}" "${base}/runs" "${base}/upload"
if [[ ! -d "${src}" ]]; then
    git -C "${hpx}" worktree add --detach "${src}" > /dev/null ||
        { log "could not add the worktree ${src}, stopping"; exit 1; }
fi
if [[ ! -d "${base}/upload/data" ]]; then
    git -C "${base}/upload" clone --quiet --depth 1 --filter=blob:none --sparse \
        "${history_repo}" data || { log "could not clone ${history_repo}, stopping"; exit 1; }
fi

# upload_history.sh with the clone in upload/, without the clone, the cleanup
# and the push
awk '
    /^work_dir="\$\(mktemp -d\)"$/ { print "work_dir=\"${PERFTEST_HISTORY_WORK_DIR:?}\""; next }
    /^trap .rm -rf "\$\{work_dir\}". EXIT$/ { next }
    /^git_history clone / { skip = 1 }
    skip { if (/exit 1; }$/) skip = 0; next }
    /^# Other builds may push at the same time/ { print "exit 0"; exit }
    { print }' "${hpx}/.jenkins/lsu-perftests/upload_history.sh" |
    sed "s|\$(dirname \"\$0\")|${hpx}/.jenkins/lsu-perftests|g" > "${gen}/upload-local.sh"
chmod +x "${gen}/upload-local.sh"
if grep -q 'mktemp\|push\|git_history clone\|dirname "\$0"' "${gen}/upload-local.sh" ||
    ! grep -q '^exit 0$' "${gen}/upload-local.sh"; then
    log "could not make the upload copy, stopping"
    exit 1
fi

# Whether the reports in $1 have every file the upload reads
# (perftests_record.py writes them one after the other)
recorded() {
    local f
    for f in metadata.json summary.json path.txt intro.md run.tsv; do
        [[ -s "$1/history/${f}" ]] || return 1
    done
}

# The CTest status the reports in $1 recorded for their run
run_status() {
    python3 -c 'import json, sys
print(json.load(open(sys.argv[1]))["run"]["status"])' \
        "$1/history/metadata.json" 2> /dev/null
}

# Adds the run of the reports in $1 to upload/data, the log in $2
add_reports() {
    local reports=$1 upload_log=$2
    # added_by literally in the replacement (& and \ are special there)
    local by
    by=$(printf '%s' "${added_by}" | sed 's/[\&]/\\&/g')
    sed -i "s/^Jenkins build unknown, ran on /${by} with the steps of the lane (without the CDash submits) on /" \
        "${reports}/history/intro.md"
    grep -qF "${added_by} " "${reports}/history/intro.md" ||
        log "[${n}/${total}] ${short}: build line of intro.md not reworded"
    log "[${n}/${total}] ${short}: adding $(cat "${reports}/history/path.txt")"
    local before
    before=$(git -C "${base}/upload/data" rev-parse HEAD 2> /dev/null)
    if "${gen}/upload-local.sh" "${reports}" > "${upload_log}" 2>&1; then
        if [[ "$(git -C "${base}/upload/data" rev-parse HEAD 2> /dev/null)" == "${before}" ]]; then
            log "[${n}/${total}] ${short}: the history has a run of it already, not added"
            return
        fi
        log "[${n}/${total}] ${short}: added, $(git -C "${base}/upload/data" log -1 --format='%h %s')"
    else
        log "[${n}/${total}] ${short}: adding failed, see ${upload_log}"
        # upload_history.sh adds the run to runs.tsv before it commits: drop
        # what it left, or the next start would skip this commit
        git -C "${base}/upload/data" reset --quiet --hard HEAD
        git -C "${base}/upload/data" clean --quiet -fd
    fi
}

# Whether the history on GitHub has a run of $1 already: another build may
# have added it since the clone was made (the clone is checked first). If
# the history can't be fetched, the commit counts as missing.
added_meanwhile() {
    git -C "${base}/upload/data" fetch --quiet --depth 1 --filter=blob:none \
        "${history_repo}" main 2> /dev/null &&
        git -C "${base}/upload/data" show FETCH_HEAD:runs.tsv 2> /dev/null |
        grep -q "	$1	"
}

total=$(grep -c . "${base}/commits.txt")
n=0
while read -r commit; do
    n=$((n + 1))
    short=${commit:0:10}
    run_dir=${base}/runs/$(printf %02d "${n}")-${commit}
    if grep -q "	${commit}	" "${base}/upload/data/runs.tsv" 2> /dev/null; then
        log "[${n}/${total}] ${short}: already in runs.tsv, skipped"
        continue
    fi
    # the reports of an earlier run of the commit that weren't pushed, if that
    # run succeeded: a failed one (a build broken by the setup, say) is moved
    # out of the way of the commit's next run, kept for a look, and the commit
    # runs again
    kept=
    for reports in "${base}"/runs/*-"${commit}"/perftests-reports; do
        recorded "${reports}" || continue
        if [[ "$(run_status "${reports}")" == 0 ]]; then
            kept=${reports}
        else
            failed=${reports%/perftests-reports}.failed-$(date +%Y%m%dT%H%M%S)
            mv "${reports%/perftests-reports}" "${failed}"
            log "[${n}/${total}] ${short}: the run in ${failed}" \
                "failed, not added"
        fi
    done
    if [[ -n "${kept}" ]]; then
        log "[${n}/${total}] ${short}: reports kept in ${kept%/perftests-reports}"
        add_reports "${kept}" "${kept%/perftests-reports}/upload.log"
        continue
    fi

    end=$(squeue -h -j "${job}" -o %e 2> /dev/null)
    if [[ -z "${end}" ]] ||
        (( $(date -d "${end}" +%s) - $(date +%s) < 1800 )); then
        log "[${n}/${total}] ${short}: less than 30 min left in job ${job}, stopping"
        exit 1
    fi

    if added_meanwhile "${commit}"; then
        log "[${n}/${total}] ${short}: added to the history meanwhile, skipped"
        continue
    fi

    log "[${n}/${total}] ${short}: checkout"
    if ! git -C "${src}" checkout -q -f --detach "${commit}"; then
        log "[${n}/${total}] ${short}: checkout failed, skipped"
        continue
    fi
    cp "${hpx}/tools/perftests_ci/perftests_plot.py" \
        "${hpx}/tools/perftests_ci/perftests_timeline.py" "${src}/tools/perftests_ci/"

    # the JCC erratum mitigation, as env-perftests.sh turns it on, also for the
    # commits before that: the option if the commit has it, else the compiler
    # flag the option adds (the lane builds with clang), added to CXXFLAGS: a
    # CMAKE_CXX_FLAGS on the command line would replace the -stdlib=libc++ the
    # llvm module puts there; the checkout of the next commit drops the line
    # again
    env_file="${lane}/env-perftests.sh"
    if ! grep -qE "HPX_WITH_JCC_ERRATUM_MITIGATION|branches-within-32B" \
        "${env_file}"; then
        if grep -q HPX_WITH_JCC_ERRATUM_MITIGATION "${src}/CMakeLists.txt"; then
            echo 'configure_extra_options+=" -DHPX_WITH_JCC_ERRATUM_MITIGATION=ON"' \
                >> "${env_file}"
        else
            echo 'export CXXFLAGS="${CXXFLAGS:-} -mbranches-within-32B-boundaries"' \
                >> "${env_file}"
            # CMake reads CXXFLAGS only when it creates the cache: a cache
            # without the flag goes, and the patched stdexec checkout with it
            # (its update fails without the cache)
            build="${src}/build/perftests"
            if [[ -f "${build}/CMakeCache.txt" ]] &&
                ! grep -q '^CMAKE_CXX_FLAGS:.*-mbranches-within-32B-boundaries' \
                    "${build}/CMakeCache.txt"; then
                log "[${n}/${total}] ${short}: CMake cache without the JCC flag, removed"
                rm -rf "${build}/CMakeCache.txt" "${build}"/_deps/stdexec-*
            fi
        fi
    fi

    # ctest.cmake without its ctest_submit(...) calls, and batch.sh running it
    awk '/^ctest_submit\(/ { skip = 1 } !skip { print } skip && /^\)/ { skip = 0 }' \
        "${lane}/ctest.cmake" > "${gen}/ctest-nosubmit.cmake"
    sed "s|\"\${src_dir}/.jenkins/lsu-perftests/ctest.cmake\"|\"${gen}/ctest-nosubmit.cmake\"|" \
        "${lane}/batch.sh" > "${gen}/batch-local.sh"
    chmod +x "${gen}/batch-local.sh"
    if grep -q ctest_submit "${gen}/ctest-nosubmit.cmake" ||
        ! grep -q ctest-nosubmit "${gen}/batch-local.sh"; then
        log "[${n}/${total}] ${short}: could not make the lane copies, stopping"
        exit 1
    fi

    # entry.sh's cleanup, and the reports of the previous run
    (cd "${src}" && rm -rf perftests-reports perftests-Testing \
        jenkins-hpx-perftests.out jenkins-hpx-perftests.err \
        jenkins-hpx-perftests-*.txt)

    log "[${n}/${total}] ${short}: lane steps on job ${job} (${node})"
    srun --jobid="${job}" --overlap -N1 -n1 -c "${cpus}" bash -lc "
        cd '${src}' &&
        export configuration_name=perftests git_local_branch=master \
            GIT_COMMIT='${commit}' HPX_PERFTESTS_HISTORY=1 \
            HPX_PERFTESTS_REPORT_ALL=1 PERFTEST_NODE='${node}' &&
        unset BUILD_NUMBER BUILD_URL ghprbPullId &&
        '${gen}/batch-local.sh' > jenkins-hpx-perftests.out \
            2> jenkins-hpx-perftests.err" < /dev/null
    rc=$?
    log "[${n}/${total}] ${short}: srun ${rc}, status" \
        "$(cat "${src}/jenkins-hpx-perftests-ctest-status.txt" 2> /dev/null || echo none)"

    # an earlier start's output of a run that wasn't recorded
    rm -rf "${run_dir:?}"
    mkdir -p "${run_dir}"
    cp -r "${src}"/jenkins-hpx-perftests.out "${src}"/jenkins-hpx-perftests.err \
        "${src}"/jenkins-hpx-perftests-*.txt "${src}/perftests-reports" \
        "${run_dir}" 2> /dev/null

    if ! recorded "${run_dir}/perftests-reports"; then
        log "[${n}/${total}] ${short}: the run wasn't recorded, not added"
        continue
    fi
    add_reports "${run_dir}/perftests-reports" "${run_dir}/upload.log"
done < "${base}/commits.txt"
log "done"
