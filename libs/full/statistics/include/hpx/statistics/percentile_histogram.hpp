//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <bit>
#include <limits>
#include <map>
#endif

namespace hpx::util {

    /// Counts integers of any size in buckets, to find their percentiles
    /// without keeping all of them.
    ///
    /// Integers with a magnitude below 128 have a bucket of their own. Beyond
    /// that, the width of a bucket is at most 1/64 of the integers in it, so
    /// that a percentile is off by less than 1 %, for the smallest and the
    /// largest ones as well. There are at most about 7500 buckets, and only
    /// those that are used take memory.
    HPX_CXX_EXPORT class percentile_histogram
    {
    public:
        void add(std::int64_t const value)
        {
            ++buckets_[index_of(value)];
            ++count_;
            min_ = (std::min) (min_, value);
            max_ = (std::max) (max_, value);
        }

        [[nodiscard]] std::uint64_t count() const noexcept
        {
            return count_;
        }

        /// Returns a value that \a percent % of the added integers don't
        /// exceed: 1 gives the end of the smallest percent, 99 the beginning
        /// of the largest one, 100 the largest integer. There has to be at
        /// least one integer.
        ///
        /// \param percent [in] 1 to 100
        [[nodiscard]] std::int64_t percentile(std::size_t const percent) const
        {
            if (percent == 0 || percent > 100 || count_ == 0)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "percentile_histogram::percentile",
                    "the percentile has to be between 1 and 100, and there "
                    "has to be a value");
            }

            // how many integers are at or below the result, rounded up, in
            // two parts, as count_ * percent could overflow
            std::uint64_t const rank =
                count_ / 100 * percent + (count_ % 100 * percent + 99) / 100;
            if (rank == count_)
                return max_;

            std::uint64_t seen = 0;
            for (auto const& [index, n] : buckets_)
            {
                seen += n;
                if (seen >= rank)
                    return std::clamp(middle_of(index), min_, max_);
            }
            return max_;
        }

    private:
        static constexpr int precision = 6;    // 1/64

        // The indices have the order of the integers, those of negative ones
        // are negative
        static constexpr std::int32_t index_of(std::int64_t const value)
        {
            // -1 - value can't overflow
            bool const negative = value < 0;
            auto const u =
                static_cast<std::uint64_t>(negative ? -1 - value : value);

            // the leading bits of u, and how many bits follow them
            int const shift =
                (std::max) (static_cast<int>(std::bit_width(u)) - precision - 1,
                    0);
            auto const index = static_cast<std::int32_t>(
                (static_cast<std::uint64_t>(shift) << precision) +
                (u >> shift));
            return negative ? -1 - index : index;
        }

        static constexpr std::int64_t middle_of(std::int32_t const index)
        {
            bool const negative = index < 0;
            std::int32_t const i = negative ? -1 - index : index;

            int const shift = (std::max) ((i >> precision) - 1, 0);
            auto const leading =
                static_cast<std::uint64_t>(i - (shift << precision));
            auto const u = static_cast<std::int64_t>(
                (leading << shift) + ((std::uint64_t(1) << shift) >> 1));
            return negative ? -1 - u : u;
        }

        std::map<std::int32_t, std::uint64_t> buckets_;
        std::uint64_t count_ = 0;
        std::int64_t min_ = (std::numeric_limits<std::int64_t>::max)();
        std::int64_t max_ = (std::numeric_limits<std::int64_t>::min)();
    };
}    // namespace hpx::util
