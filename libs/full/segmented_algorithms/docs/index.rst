..
    Copyright (c) 2019 The STE||AR-Group

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

.. _modules_segmented_algorithms:

====================
segmented_algorithms
====================

Segmented algorithms extend the usual parallel :ref:`modules_algorithms` by
providing overloads that work with distributed containers, such as partitioned vectors.

``hpx::set_union`` and ``hpx::ranges::set_union`` accept sorted segmented
input ranges and a segmented destination with sufficient space for the result.
As with the ordinary set algorithms, the destination must not overlap either
input range.
The implementation transfers bounded blocks of input and output between
localities. It merges those blocks on one locality, including with a parallel
execution policy, so the final comparison stage does not scale across
localities. The returned destination iterator points past the written result.
The segmented overload supports ordinary sequenced, parallel, and task
policies; scheduler-backed policies retain their existing generic overload.
If an exception occurs after a block has been written, earlier writes remain
in the destination.

See the :ref:`API reference <modules_segmented_algorithms_api>` of the module for
more details.
