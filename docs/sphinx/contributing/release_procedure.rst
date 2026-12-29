..
    Copyright (c)      2021 ETH Zurich
    Copyright (c) 2007-2026 Louisiana State University

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

===========================
Release procedure for |hpx|
===========================

Below is a step by step procedure for making an |hpx| release. We aim to produce two
releases per year: one in March-April, and one in September-October.

This is a living document and may not be totally current or accurate. It is an
attempt to capture current practices in making an |hpx| release. Please update it
as appropriate.

One way to use this procedure is to print a copy and check off the lines as they
are completed to avoid confusion.

#. Decide on the dates of the feature freeze, the release candidates, and the
   release. Allow at least a week between the feature freeze and the first
   release candidate, and between a release candidate and the next step. If a
   patch release of the previous version is planned at the same time, decide
   which of the two is released first.

#. Go through the open issues and pull requests of the milestone. Decide which
   of them block the release, and move those that can wait to the next
   milestone. Look for open issues without a milestone as well.

#. Create a tracking issue for the release with the dates, the blocking issues,
   and a checklist of the steps below. Use the milestone of the release for it,
   and keep it up to date. For patch releases, list the pull requests that are
   candidates for the release, grouped into batches that can be cherry-picked
   and tested together.

#. Notify developers that a release is imminent. Give them the dates and a link
   to the tracking issue.

#. For minor and major releases: create and check out a new branch at an
   appropriate point on ``master`` with the name ``release-major.minor.X``.
   ``major`` and ``minor`` should be the major and minor versions of the
   release. For patch releases: check out the corresponding
   ``release-major.minor.X`` branch.

   * Commit the preparation of the release (release notes, versions, dates) to
     the release branch. All other changes go to ``master`` first, and are moved
     to the release branch from there.
   * Until the feature freeze, use ``git merge`` to bring ``master`` into the
     release branch. Later, merge only as long as everything on ``master`` is
     meant for the release, otherwise use ``git cherry-pick -x``. Keep a list of
     the cherry-picked pull requests, it is needed for the release notes.

#. Create a draft pull request from the release branch, at the latest at the
   feature freeze. Pushing to the branch runs only a part of the CI, the pull
   request runs all of it. The CI tests the result of merging the pull request
   into its base branch. For patch releases, and as soon as ``master`` has
   changes that are not part of the release, use a temporary base branch that
   points to a commit the release branch contains, for instance the previous
   release. Delete the temporary branch after the release.

#. Write release notes in ``docs/sphinx/releases/whats_new_$VERSION.rst``. Start
   with a summary of the main new features. Describe all breaking changes, and
   what users have to do about them. The label ``type: breaking change`` finds
   only a part of them: also look for changed defaults, removed or renamed CMake
   options, and removed or moved headers since the previous release. Keep adding
   merged PRs and closed issues to this until just before the release is made.
   From a checkout with complete history, run
   ``tools/generate_issue_pr_list.sh BASE_REF RELEASE_REF`` to generate the
   lists. Choose and record the previous release or maintenance revision as
   ``BASE_REF`` and pin ``RELEASE_REF`` to the release commit (defaults to
   ``HEAD``). The generator includes merged PRs
   present only in the release history, even outside the milestone. Review
   cherry-picked or rebased PRs separately and record their landed commits: the
   generator doesn't list pull requests that were cherry-picked to the release
   branch. Closed milestone issues are listed independently and are not evidence
   that a feature was implemented. Use ``--limit`` to print the newest 50
   entries after reconciliation. Add the new release notes to the table of
   contents in ``docs/sphinx/releases.rst``.

#. Build the docs, and proof-read them. Update any documentation that may have
   changed, and correct any typos. Pay special attention to:

   * ``$HPX_SOURCE/README.rst``

     * Update grant information

   * ``docs/sphinx/releases/whats_new_$VERSION.rst``
   * ``docs/sphinx/about_hpx/people.rst``

     *   Update collaborators
     *   Update grant information

#. Make sure ``HPX_VERSION_MAJOR/MINOR/SUBMINOR`` in ``CMakeLists.txt`` contain
   the correct values. Change them if needed.

#. Change version references in CITATION.cff. There are two occurrences. Change
   year in the copyright file under ``/libs/core/version/src/version.cpp``.

#. This step does not apply to patch releases. Remove features which have been
   deprecated for at least 2 releases. This involves removing build options
   which enable those features from the main CMakeLists.txt and also deleting
   all related code and tests from the main source tree.

   The general deprecation policy involves a three-step process we have to go
   through in order to introduce a breaking change:

   a. First release cycle: add a build option that allows for explicitly disabling
      any old (now deprecated) code.
   b. Second release cycle: turn this build option OFF by default.
   c. Third release cycle: completely remove the old code.

   The main CMakeLists.txt contains a comment indicating for which version
   the breaking change was introduced first.
   In the case of deprecated features which don't have a replacement yet, we
   keep them around.

   Do this on ``master``, before the feature freeze, and list the removed
   features as breaking changes in the release notes.

#. Update the minimum required versions if necessary (compilers, dependencies,
   etc.) in ``prerequisites.rst``. Update latest tested versions.

#. Pin all external dependencies that |hpx| can fetch to the versions the latest
   tests of the release branch have used. Use tags or commits, not branches. The
   defaults are in the main ``CMakeLists.txt`` and in
   ``cmake/HPX_Setup*.cmake``. The CI workflows and the Jenkins scripts can
   override them, so check there which versions were tested.

#. For minor and major releases: compare the performance with the previous
   release. Fix regressions, or describe them in the release notes.

#. Verify that the Jenkins setups for the release branch on Rostam
   are running and do not display any errors.

#. Repeat the following steps until satisfied with the release.

   #. Change ``HPX_VERSION_TAG`` in ``CMakeLists.txt`` to ``-rcN``, where ``N``
      is the current iteration of this step. Start with ``-rc1``.

   #. Create a pre-release on GitHub using the script ``tools/roll_release.sh``.
      This script automatically tag with the corresponding release number.
      The script requires that you have the |stellar| Group signing key.

   #. This step is not necessary for patch releases. Notify
      ``hpx-users@stellar-group.org`` of the
      availability of the release candidate. Ask users to test the candidate by
      checking out the release candidate tag.

   #. Allow at least a week for testing of the release candidate.

      * Fix only bugs. Move the fixes from ``master`` to the release branch: use
        ``git merge`` when possible, and fall back to ``git cherry-pick`` when
        needed. For patch releases ``git cherry-pick`` is most likely your
        only choice if there have been significant unrelated changes on master
        since the previous release.
      * Go back to the first step when enough patches have been added.
      * If there are no more patches, continue to make the final release.

#. Update any occurrences of the latest stable release to refer to the version
   about to be released. For example, ``quickstart.rst`` contains instructions
   to check out the latest stable tag. Make sure that refers to the new version.

#. Add a new entry to the RPM changelog (``cmake/packaging/rpm/Changelog.txt``)
   with the new version number and a link to the corresponding changelog.

#. Change ``HPX_VERSION_TAG`` in ``CMakeLists.txt`` to an empty string.

#. Add the release date to the caption of the current "What's New" section in
   the docs, and change the value of ``HPX_VERSION_DATE`` in
   ``CMakeLists.txt``.

#. Create a release on GitHub using the script ``tools/roll_release.sh``. This
   script automatically tag the with the corresponding release number. The
   script requires that you have the |stellar| Group signing key.

#. Update the website (`hpx.dev <https://hpx.dev>`_). You can login on
   wordpress through `this page <https://hpx.dev/wp-login.php>`.
   You can update the pages with the following:

   * Update links on the downloads page. Link to the release on GitHub.
   * Documentation links on the docs page (link to generated documentation on
     GitHub Pages). Follow the style of previous releases.
   * A new blog post announcing the release, which links to downloads and the
     "What's New" section in the documentation (see previous releases for
     examples).

#. Merge release branch into master.

#. Post-release cleanup. Create a new pull request against master with the
   following changes:

   #. Modify the release procedure if necessary.

   #. Change ``HPX_VERSION_TAG`` in ``CMakeLists.txt`` back to ``-trunk``.

   #. Increment ``HPX_VERSION_MINOR`` in ``CMakeLists.txt``.

#. Update Vcpkg (``https://github.com/Microsoft/vcpkg``) to pull from latest
   release.

   * Update version number in CONTROL
   * Update tag and SHA512 to that of the new release

#. Update spack (``https://github.com/spack/spack``) with the latest HPX package.

   * Update version number in ``hpx/package.py`` and SHA256 to that of the new
     release

#. Announce the release on hpx-users@stellar-group.org, stellar@cct.lsu.edu,
   allcct@cct.lsu.edu, faculty@csc.lsu.edu, faculty@ece.lsu.edu,
   the |hpx| Slack channel, the STEllAR-GROUP Discord channel,
   our list of external collaborators, isocpp.org, reddit.com, HPC Wire, Inside
   HPC, Heise Online, and a CCT press release.

#. Beer and pizza.
