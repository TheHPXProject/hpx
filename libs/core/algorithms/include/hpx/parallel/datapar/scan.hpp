//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>

#include <cstddef>
#include <iterator>

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // The datapar kernel of the scans: scans count elements from first into
    // dest, starting with init, and returns init combined with all of them
    // (what the scalar sequential_*_scan_n functions return, the carry for
    // the next part of a parallel scan). Inclusive stores at each position
    // the combination up to and including its element, exclusive the one
    // before it.
    //
    // Whole packs of N lanes, then the remaining elements one by one as packs
    // of one lane (as the datapar loops call the functions). conv is applied
    // to each pack (or element) before it is combined. op is called with
    // packs: it must be associative and commutative (the lanes are combined
    // in another order than the scalar loop's), identity its neutral value.
    // The elements, the packs conv returns and init have the same type T.
    //
    // Per pack, the prefix of its lanes p and their combination total don't
    // depend on the carry; the carry goes into the stored values with one op
    // and into the next carry with another, so the chain from one pack to
    // the next is a single op. A pack is loaded before it is stored, so dest
    // may be first (in place).
    HPX_CXX_CORE_EXPORT template <bool Inclusive, typename T, std::size_t N>
    struct datapar_scan_n
    {
        using V = traits::vector_pack_type_t<T, N>;
        using V1 = traits::vector_pack_type_t<T, 1>;

        template <typename InIter, typename OutIter, typename Op, typename Conv>
        HPX_HOST_DEVICE HPX_FORCEINLINE static T call(InIter first,
            std::size_t count, OutIter dest, T init, Op& op, Conv& conv,
            T const& identity)
        {
            constexpr std::size_t size = traits::vector_pack_size_v<V>;
            if constexpr (size != 1)
            {
                if (count >= size)
                {
                    V carry(init);
                    for (/* */; count >= size; count -= size)
                    {
                        V const v(HPX_INVOKE(conv,
                            V(traits::vector_pack_load<V, T>::unaligned(
                                first))));

                        // the prefix of the lanes and their combination
                        // (exclusive: the prefix of the last lane combined
                        // with the last lane)
                        V const p = [&] {
                            if constexpr (Inclusive)
                            {
                                return traits::vector_pack_inclusive_scan(
                                    v, op, identity);
                            }
                            else
                            {
                                return traits::vector_pack_exclusive_scan(
                                    v, op, identity);
                            }
                        }();
                        V const total = [&] {
                            if constexpr (Inclusive)
                            {
                                return traits::vector_pack_broadcast_last(p);
                            }
                            else
                            {
                                return traits::vector_pack_broadcast_last(
                                    V(HPX_INVOKE(op, p, v)));
                            }
                        }();

                        traits::vector_pack_store<V, T>::unaligned(
                            V(HPX_INVOKE(op, carry, p)), dest);
                        carry = V(HPX_INVOKE(op, carry, total));

                        std::advance(first, size);
                        std::advance(dest, size);
                    }
                    init = static_cast<T>(traits::get(carry, 0));
                }
            }

            V1 acc(init);
            for (/* */; count != 0; --count)
            {
                V1 const x(HPX_INVOKE(conv,
                    V1(traits::vector_pack_load<V1, T>::unaligned(first))));
                if constexpr (Inclusive)
                {
                    acc = V1(HPX_INVOKE(op, acc, x));
                    traits::vector_pack_store<V1, T>::unaligned(acc, dest);
                }
                else
                {
                    traits::vector_pack_store<V1, T>::unaligned(acc, dest);
                    acc = V1(HPX_INVOKE(op, acc, x));
                }
                ++first;
                ++dest;
            }
            return static_cast<T>(traits::get(acc, 0));
        }
    };
}    // namespace hpx::parallel::detail

#endif
