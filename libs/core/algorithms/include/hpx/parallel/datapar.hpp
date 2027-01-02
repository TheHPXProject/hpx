//  Copyright (c) 2016 Hartmut Kaiser
//  Copyright (c) 2021 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)

#include <hpx/modules/executors.hpp>
#include <hpx/parallel/datapar/adjacent_difference.hpp>
#include <hpx/parallel/datapar/adjacent_find.hpp>
#include <hpx/parallel/datapar/copy_if.hpp>
#include <hpx/parallel/datapar/count.hpp>
#include <hpx/parallel/datapar/elements_per_call.hpp>
#include <hpx/parallel/datapar/equal.hpp>
#include <hpx/parallel/datapar/fill.hpp>
#include <hpx/parallel/datapar/find.hpp>
#include <hpx/parallel/datapar/generate.hpp>
#include <hpx/parallel/datapar/handle_local_exceptions.hpp>
#include <hpx/parallel/datapar/iota.hpp>
#include <hpx/parallel/datapar/is_heap.hpp>
#include <hpx/parallel/datapar/is_partitioned.hpp>
#include <hpx/parallel/datapar/is_sorted.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/lexicographical_compare.hpp>
#include <hpx/parallel/datapar/loop.hpp>
#include <hpx/parallel/datapar/merge.hpp>
#include <hpx/parallel/datapar/minmax.hpp>
#include <hpx/parallel/datapar/mismatch.hpp>
#include <hpx/parallel/datapar/partition_copy.hpp>
#include <hpx/parallel/datapar/policy_kind.hpp>
#include <hpx/parallel/datapar/projected.hpp>
#include <hpx/parallel/datapar/reduce.hpp>
#include <hpx/parallel/datapar/reduce_deterministic.hpp>
#include <hpx/parallel/datapar/remove.hpp>
#include <hpx/parallel/datapar/replace.hpp>
#include <hpx/parallel/datapar/reverse.hpp>
#include <hpx/parallel/datapar/scan.hpp>
#include <hpx/parallel/datapar/search.hpp>
#include <hpx/parallel/datapar/set_difference.hpp>
#include <hpx/parallel/datapar/set_intersection.hpp>
#include <hpx/parallel/datapar/sort.hpp>
#include <hpx/parallel/datapar/swap_ranges.hpp>
#include <hpx/parallel/datapar/transfer.hpp>
#include <hpx/parallel/datapar/transform.hpp>
#include <hpx/parallel/datapar/transform_loop.hpp>
#include <hpx/parallel/datapar/unique.hpp>
#include <hpx/parallel/datapar/zip_iterator.hpp>

#endif
