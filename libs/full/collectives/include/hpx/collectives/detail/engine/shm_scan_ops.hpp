//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/collectives/config/defines.hpp>

#if defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)

#include <hpx/collectives/detail/engine/shm_reduce_ops.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::collectives::detail::engine::shm {

    namespace reduction_detail {

        template <typename F, typename T>
        T invoke_scan_op(F& fn, T& lhs, T& rhs)
        {
            if constexpr (std::is_invocable_v<F&, T&, T&>)
            {
                return HPX_INVOKE(fn, lhs, rhs);
            }
            else if constexpr (std::is_invocable_v<F&, T&&, T&&>)
            {
                return HPX_INVOKE(fn, HPX_MOVE(lhs), HPX_MOVE(rhs));
            }
            else if constexpr (std::is_invocable_v<F&, T&, T&&>)
            {
                return HPX_INVOKE(fn, lhs, HPX_MOVE(rhs));
            }
            else
            {
                return HPX_INVOKE(fn, HPX_MOVE(lhs), rhs);
            }
        }

        template <op_kind Kind, typename T, typename F>
        struct scan_algorithm
        {
            std::shared_ptr<F> op;
            std::optional<T> init;

            // Replace each input with its output, retaining the running total
            // for the next rank. An absent prefix is distinct from T{}.
            T prefixes(std::vector<T>& inputs, std::optional<T> prefix,
                bool need_total)
            {
                for (std::size_t r = 0; r < inputs.size(); ++r)
                {
                    auto& value = inputs[r];
                    T input = HPX_MOVE(value);
                    if constexpr (Kind == op_kind::exclusive_scan)
                    {
                        // The final exclusive output needs no further
                        // invocation unless we must send a node total.
                        if (!need_total && r + 1 == inputs.size())
                        {
                            value = HPX_MOVE(prefix).value_or(T{});
                            return T{};
                        }
                        value = prefix ? *prefix : T{};
                    }
                    if (prefix)
                    {
                        *prefix = invoke_scan_op(*op, *prefix, input);
                    }
                    else
                    {
                        prefix.emplace(HPX_MOVE(input));
                    }
                    if constexpr (Kind == op_kind::inclusive_scan)
                    {
                        value = *prefix;
                    }
                }
                return HPX_MOVE(*prefix);
            }

            void begin(auto& s)
            {
                // Node zero can finalize its outputs immediately. Its total
                // includes the initial value exactly once. Other nodes retain
                // their inputs for a left fold after the exclusive exchange.
                T total;
                if (s.topo.this_node == 0)
                {
                    total = prefixes(
                        s.inputs, HPX_MOVE(init), s.topo.num_nodes > 1);
                }
                else
                {
                    total = s.inputs[0];
                    for (std::size_t r = 1; r < s.inputs.size(); ++r)
                    {
                        // Preserve s.inputs[r] for finish() even if the
                        // operator mutates or consumes its right operand.
                        T input = s.inputs[r];
                        total = invoke_scan_op(*op, total, input);
                    }
                }
                if (s.topo.num_nodes > 1)
                {
                    auto reducer =
                        make_reducer<T>([fn = op](T lhs, T rhs) -> T {
                            return invoke_scan_op(*fn, lhs, rhs);
                        });
                    execute_leader_value<T>(s.eng,
                        s.eng->leader_program_for(op_kind::exclusive_scan),
                        s.gen, Kind, HPX_MOVE(total), HPX_MOVE(reducer),
                        s.callback());
                }
            }

            void finish(auto& s)
            {
                if (s.topo.this_node != 0)
                {
                    prefixes(s.inputs, HPX_MOVE(s.inter_result.value()), false);
                }
                for (std::uint32_t r = 1; r < s.topo.local_size; ++r)
                {
                    s.send_down(r, HPX_MOVE(s.inputs[r]));
                }
                s.complete(HPX_MOVE(s.inputs[0]));
            }
        };
    }    // namespace reduction_detail

    /// Return the prefix through this site on a contiguous node layout.
    HPX_CXX_EXPORT template <typename T, typename F>
        requires is_shm_eligible_v<T>
    hpx::future<T> inclusive_scan(
        std::shared_ptr<collective_engine> eng, T val, F op, std::uint64_t gen)
    {
        constexpr auto kind = op_kind::inclusive_scan;
        return reduction_detail::launch<kind, T>(HPX_MOVE(eng), HPX_MOVE(val),
            gen,
            reduction_detail::scan_algorithm<kind, T, F>{
                std::make_shared<F>(HPX_MOVE(op)), std::nullopt});
    }

    /// Return the preceding prefix, with T{} only as site zero's output.
    HPX_CXX_EXPORT template <typename T, typename F>
        requires is_shm_eligible_v<T>
    hpx::future<T> exclusive_scan(
        std::shared_ptr<collective_engine> eng, T val, F op, std::uint64_t gen)
    {
        constexpr auto kind = op_kind::exclusive_scan;
        return reduction_detail::launch<kind, T>(HPX_MOVE(eng), HPX_MOVE(val),
            gen,
            reduction_detail::scan_algorithm<kind, T, F>{
                std::make_shared<F>(HPX_MOVE(op)), std::nullopt});
    }

    /// Seed the exclusive prefix once at global site zero.
    HPX_CXX_EXPORT template <typename T, typename F>
        requires is_shm_eligible_v<T>
    hpx::future<T> exclusive_scan_init(std::shared_ptr<collective_engine> eng,
        T val, T init, F op, std::uint64_t gen)
    {
        constexpr auto kind = op_kind::exclusive_scan;
        return reduction_detail::launch<kind, T>(HPX_MOVE(eng), HPX_MOVE(val),
            gen,
            reduction_detail::scan_algorithm<kind, T, F>{
                std::make_shared<F>(HPX_MOVE(op)), HPX_MOVE(init)});
    }
}    // namespace hpx::collectives::detail::engine::shm

#endif    // HPX_COLLECTIVES_HAVE_SHARED_MEMORY
