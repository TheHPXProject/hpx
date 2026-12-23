//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The driver of benchmark_datapar_algorithms, for the executors of HPX and for
// those of other libraries (an executor of accelerator cores needs its own
// containers and function objects, see target_base). Times
//
//   search     the algorithms whose ordinary policies take the datapar kernels:
//              equal, mismatch, find, find_end, adjacent_find, find_first_of,
//              search, search_n, min_element, max_element, minmax_element,
//              lexicographical_compare, is_heap, is_heap_until
//   group4     fill, fill_n, fill_zero, replace, replace_copy
//   elements   the element-wise algorithms: transform (one and two inputs),
//              for_each, copy, reduce, transform_reduce (one and two inputs),
//              count, count_if
//
// for the policies
//
//   seq_scalar, par_scalar  seq and par with an opaque lambda instead of the
//                           known operation, which keeps the scalar loops
//                           (fill and copy have no operation: as seq, par)
//   seq, par                the known operation: the datapar kernels where
//                           the ordinary policies take them
//   simd, par_simd          the vectorpack policies
//   std                     the standard library's algorithm
//   libc                    memchr (find), memcmp (equal; and
//                           lexicographical_compare for uint8), memset (fill
//                           of 1-byte types); other points are skipped
//
// over a range of sizes and value types. Every call scans the whole range
// (the match, if any, is at its end). One line of CSV per algorithm, type,
// size and policy.

#pragma once

#include <hpx/algorithm.hpp>
#include <hpx/chrono.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/program_options.hpp>
#if defined(HPX_HAVE_DATAPAR)
#include <hpx/datapar.hpp>
#endif

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <numeric>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace datapar_benchmark {

    ///////////////////////////////////////////////////////////////////////////
    // The opaque operations: lambdas the dispatch doesn't know, so seq and par
    // keep the scalar loops. Under simd and par_simd they would be called with
    // packs (they aren't used there).
    inline constexpr auto opaque_equal = [](auto const& a, auto const& b) {
        return a == b;
    };
    inline constexpr auto opaque_less = [](auto const& a, auto const& b) {
        return a < b;
    };

    // f behind a lambda the dispatch doesn't know
    template <typename F>
    auto opaque(F const& f)
    {
        return [f](auto&&... args) -> decltype(auto) {
            return f(std::forward<decltype(args)>(args)...);
        };
    }

    ///////////////////////////////////////////////////////////////////////////
    inline std::vector<std::string> split(std::string const& s)
    {
        std::vector<std::string> result;
        std::stringstream in(s);
        for (std::string item; std::getline(in, item, ',');)
        {
            if (!item.empty())
                result.push_back(item);
        }
        return result;
    }

    template <typename T>
    char const* type_name()
    {
        if constexpr (std::is_same_v<T, std::int8_t>)
            return "int8";
        else if constexpr (std::is_same_v<T, std::uint8_t>)
            return "uint8";
        else if constexpr (std::is_same_v<T, std::int16_t>)
            return "int16";
        else if constexpr (std::is_same_v<T, std::int32_t>)
            return "int32";
        else if constexpr (std::is_same_v<T, std::int64_t>)
            return "int64";
        else if constexpr (std::is_same_v<T, float>)
            return "float";
        else
            return "double";
    }

    inline std::vector<std::string> const search_algorithms = {"equal",
        "mismatch", "find", "find_end", "adjacent_find", "find_first_of",
        "search", "search_n", "min_element", "max_element", "minmax_element",
        "lexicographical_compare", "is_heap", "is_heap_until"};
    inline std::vector<std::string> const fill_algorithms = {
        "fill", "fill_n", "fill_zero"};
    inline std::vector<std::string> const replace_algorithms = {
        "replace", "replace_copy"};
    inline std::vector<std::string> const element_algorithms = {"transform",
        "transform2", "for_each", "copy", "reduce", "transform_reduce",
        "transform_reduce2", "count", "count_if"};

    inline bool is_one_of(
        std::string const& algorithm, std::vector<std::string> const& group)
    {
        return std::find(group.begin(), group.end(), algorithm) != group.end();
    }

    ///////////////////////////////////////////////////////////////////////////
    // values the compiler can't see: the algorithms are timed with values
    // known at run time only
    inline int volatile runtime_zero = 0;
    inline int volatile runtime_one = 1;
    inline int volatile runtime_two = 2;
    inline int volatile runtime_three = 3;

    // The function objects of the element-wise algorithms. With the inputs,
    // which are 0 and 1, every result is the same whatever the order of the
    // operations and however often they run: transform writes 2 * x, the
    // binary transform x * y over y, for_each x * 1 + 0 in place.
    template <typename T>
    struct scale_shift
    {
        T scale, shift;

        template <typename V>
        V operator()(V const& v) const
        {
            return v * scale + shift;
        }
    };

    template <typename T>
    struct multiply_add
    {
        T shift;

        template <typename V>
        V operator()(V const& x, V const& y) const
        {
            return x * y + shift;
        }
    };

    template <typename T>
    struct scale_in_place
    {
        T scale, shift;

        template <typename V>
        void operator()(V& v) const
        {
            v = v * scale + shift;
        }
    };

    template <typename T>
    struct larger_than
    {
        T bound;

        template <typename V>
        auto operator()(V const& v) const
        {
            return v > bound;
        }
    };

    template <typename T>
    struct default_functions
    {
        scale_shift<T> transform{
            static_cast<T>(runtime_two), static_cast<T>(runtime_zero)};
        multiply_add<T> transform2{static_cast<T>(runtime_zero)};
        scale_in_place<T> for_each{
            static_cast<T>(runtime_one), static_cast<T>(runtime_zero)};
        larger_than<T> count_if{static_cast<T>(runtime_zero)};
    };

    ///////////////////////////////////////////////////////////////////////////
    // The data of one algorithm and size, in the containers of the target;
    // the values searched for (needle) stay in host memory.
    template <typename Container, typename T>
    struct inputs
    {
        Container a;
        Container b;
        std::vector<T> needle;
    };

    constexpr std::size_t needle_size = 8;

    // The values of one algorithm and size: they alternate between 0 and 1
    // (no two neighbors are equal), the values searched for are 2 and 3.
    template <typename T>
    inputs<std::vector<T>, T> make_values(
        std::string const& algorithm, std::size_t const size)
    {
        inputs<std::vector<T>, T> in;
        in.a.resize(size);
        if (algorithm == "min_element" || algorithm == "max_element" ||
            algorithm == "minmax_element")
        {
            std::mt19937 gen(42);
            std::uniform_int_distribution<int> dist(-100, 100);
            std::generate(in.a.begin(), in.a.end(),
                [&] { return static_cast<T>(dist(gen)); });
            return in;
        }

        std::size_t i = 0;
        std::generate(
            in.a.begin(), in.a.end(), [&] { return static_cast<T>(i++ % 2); });

        if (algorithm == "equal" || algorithm == "lexicographical_compare" ||
            algorithm == "transform2")
        {
            // equal ranges: the whole range is compared
            in.b = in.a;
        }
        else if (algorithm == "mismatch")
        {
            in.b = in.a;
            in.b.back() = T(2);
        }
        else if (algorithm == "find")
        {
            in.a.back() = T(2);
        }
        else if (algorithm == "adjacent_find")
        {
            in.a.back() = in.a[size - 2];
        }
        else if (algorithm == "find_first_of")
        {
            // values that don't occur, but the last one at the end
            in.needle.assign(needle_size, T(3));
            in.needle.back() = T(2);
            in.a.back() = T(2);
        }
        else if (algorithm == "find_end")
        {
            // the last match is the first one, at the beginning
            in.needle.assign(needle_size, T(2));
            in.needle.back() = T(3);
            std::copy(in.needle.begin(), in.needle.end(), in.a.begin());
        }
        else if (algorithm == "search")
        {
            // the first match is at the end
            in.needle.assign(needle_size, T(2));
            in.needle.back() = T(3);
            std::copy(
                in.needle.begin(), in.needle.end(), in.a.end() - needle_size);
        }
        else if (algorithm == "search_n")
        {
            std::fill(in.a.end() - needle_size, in.a.end(), T(2));
        }
        else if (algorithm == "replace_copy" || algorithm == "transform" ||
            algorithm == "copy")
        {
            in.b.resize(size);
        }
        else if (algorithm == "is_heap" || algorithm == "is_heap_until")
        {
            // equal values are a heap: every child is compared with its parent
            std::fill(in.a.begin(), in.a.end(), T(1));
        }
        return in;
    }

    ///////////////////////////////////////////////////////////////////////////
    /// \brief Where the algorithms run, see host_target: the containers, the
    ///        policies, the algorithms that can run there, and the function
    ///        objects of the element-wise algorithms.
    ///
    /// A target derives from this and gives
    ///
    /// - template <typename T> using container = ...;
    /// - template <typename T> container<T> make(std::vector<T> const&);
    /// - template <typename T> T read(container<T> const&, std::size_t);
    /// - template <typename F> bool with_policy(std::string const& name,
    ///   F&& f): calls f(policy, opaque, mark) for the policies it has, where
    ///   opaque is std::true_type for the policies with the opaque
    ///   operations (seq_scalar, par_scalar) and std::false_type otherwise,
    ///   and mark(f) is the function object as the algorithm gets it (marked
    ///   with hpx::simd_safe, for instance); returns whether it has the
    ///   policy;
    /// - std::size_t threads(): the number of cores, for the CSV.
    ///
    /// and may replace the defaults here. Function objects of its own
    /// (functions()) are used by std as well. The calls of a point run on the
    /// same containers again and again, so a function that for_each applies
    /// in place has to leave the generated values as they are when applied
    /// once more (as the default does), or the result depends on the number
    /// of calls.
    struct target_base
    {
        // the groups of algorithms that can run on the target
        static constexpr bool runs_search = true;
        static constexpr bool runs_fill = true;
        static constexpr bool runs_replace = true;
        static constexpr bool runs_elements = true;

        // whether std and libc can run on the target's containers
        static constexpr bool host_memory = true;

        template <typename T>
        static constexpr bool has_type = true;

        template <typename T>
        default_functions<T> functions() const
        {
            return {};
        }

        // whether a point fits
        template <typename T>
        bool fits(std::size_t) const
        {
            return true;
        }

        // more about a point after its times: once more, with call()
        template <typename F>
        void measure(std::string const&, std::string const&, std::size_t,
            std::string const&, F&&) const
        {
        }
    };

    inline auto const unmarked = [](auto const& f) { return f; };

    /// \brief The cores of this program, with HPX's executors
    template <typename Executor>
    struct host_target : target_base
    {
        Executor exec;

        template <typename T>
        using container = std::vector<T>;

        template <typename T>
        std::vector<T> make(std::vector<T> const& values) const
        {
            return values;
        }

        template <typename T>
        T read(std::vector<T> const& c, std::size_t const i) const
        {
            return c[i];
        }

        template <typename F>
        bool with_policy(std::string const& name, F&& f) const
        {
            if (name == "seq_scalar")
                f(hpx::execution::seq, std::true_type(), unmarked);
            else if (name == "seq")
                f(hpx::execution::seq, std::false_type(), unmarked);
            else if (name == "simd")
                f(hpx::execution::simd, std::false_type(), unmarked);
            else if (name == "par_scalar")
                f(hpx::execution::par.on(exec), std::true_type(), unmarked);
            else if (name == "par")
                f(hpx::execution::par.on(exec), std::false_type(), unmarked);
            else if (name == "par_simd")
                f(hpx::execution::par_simd.on(exec), std::false_type(),
                    unmarked);
            else
                return false;
            return true;
        }

        std::size_t threads() const
        {
            return hpx::get_os_thread_count();
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // What one call gives: a value (a position, a count, a sum), or one of
    // two states that are no value, so that every value is a result
    struct outcome
    {
        enum class state : std::uint8_t
        {
            value,
            read_later,     // read from the containers later (read_result)
            unsupported,    // the target has no such function
        };

        state what = state::value;
        std::ptrdiff_t value = 0;

        constexpr outcome() noexcept = default;

        // NOLINTNEXTLINE(google-explicit-constructor)
        constexpr outcome(std::ptrdiff_t const v) noexcept
          : value(v)
        {
        }

        explicit constexpr outcome(state const s) noexcept
          : what(s)
        {
        }

        friend constexpr bool operator==(
            outcome const&, outcome const&) noexcept = default;
    };

    // The result of a call that has to be read from the containers, after
    // the times (see read_result)
    inline constexpr outcome read_later{outcome::state::read_later};

    // The result where the target can't run the algorithm
    inline constexpr outcome unsupported{outcome::state::unsupported};

    // The fewest elements every algorithm here works with: the values searched
    // for (needle_size) and the checks of the results fit
    constexpr std::size_t min_size = needle_size;

    // The most elements for which minmax_element's two positions fit into
    // one result (min * size + max stays below the largest std::ptrdiff_t)
    constexpr std::size_t max_minmax_size = std::size_t(1)
        << (std::numeric_limits<std::ptrdiff_t>::digits / 2);

    // One call; returns a position or a value that tells whether the result
    // is right, read_later, or unsupported where the target can't run the
    // algorithm.
    template <bool Opaque, typename Target, typename ExPolicy, typename Mark,
        typename Container, typename T>
    outcome call(Target const& target, std::string const& algorithm,
        ExPolicy const& policy, std::bool_constant<Opaque>, Mark const& mark,
        inputs<Container, T>& in)
    {
        constexpr bool opaque_ops = Opaque;
        auto const first = in.a.begin();
        auto const last = in.a.end();
        auto const pos = [&](auto it) { return std::distance(first, it); };
        T const two = T(2);

        if constexpr (Target::runs_search)
        {
            // (the opaque calls only where the policy has them)
            if (algorithm == "equal")
            {
                bool result = false;
                if constexpr (opaque_ops)
                {
                    result = hpx::equal(policy, first, last, in.b.begin(),
                        in.b.end(), opaque_equal);
                }
                else
                {
                    result = hpx::equal(
                        policy, first, last, in.b.begin(), in.b.end());
                }
                return result ? 1 : 0;
            }
            if (algorithm == "mismatch")
            {
                if constexpr (opaque_ops)
                {
                    return pos(hpx::mismatch(policy, first, last, in.b.begin(),
                        in.b.end(), opaque_equal)
                            .first);
                }
                else
                {
                    return pos(hpx::mismatch(
                        policy, first, last, in.b.begin(), in.b.end())
                            .first);
                }
            }
            if (algorithm == "find")
            {
                if constexpr (opaque_ops)
                {
                    return pos(hpx::find_if(policy, first, last,
                        [two](auto const& x) { return x == two; }));
                }
                else
                {
                    return pos(hpx::find(policy, first, last, two));
                }
            }
            if (algorithm == "find_end")
            {
                if constexpr (opaque_ops)
                {
                    return pos(hpx::find_end(policy, first, last,
                        in.needle.begin(), in.needle.end(), opaque_equal));
                }
                else
                {
                    return pos(hpx::find_end(policy, first, last,
                        in.needle.begin(), in.needle.end()));
                }
            }
            if (algorithm == "adjacent_find")
            {
                if constexpr (opaque_ops)
                {
                    return pos(
                        hpx::adjacent_find(policy, first, last, opaque_equal));
                }
                else
                {
                    return pos(hpx::adjacent_find(policy, first, last));
                }
            }
            if (algorithm == "find_first_of")
            {
                if constexpr (opaque_ops)
                {
                    return pos(hpx::find_first_of(policy, first, last,
                        in.needle.begin(), in.needle.end(), opaque_equal));
                }
                else
                {
                    return pos(hpx::find_first_of(policy, first, last,
                        in.needle.begin(), in.needle.end()));
                }
            }
            if (algorithm == "search")
            {
                if constexpr (opaque_ops)
                {
                    return pos(hpx::search(policy, first, last,
                        in.needle.begin(), in.needle.end(), opaque_equal));
                }
                else
                {
                    return pos(hpx::search(policy, first, last,
                        in.needle.begin(), in.needle.end()));
                }
            }
            if (algorithm == "search_n")
            {
                if constexpr (opaque_ops)
                {
                    return pos(hpx::search_n(
                        policy, first, last, needle_size, two, opaque_equal));
                }
                else
                {
                    return pos(
                        hpx::search_n(policy, first, last, needle_size, two));
                }
            }
            if (algorithm == "min_element")
            {
                if constexpr (opaque_ops)
                {
                    return pos(
                        hpx::min_element(policy, first, last, opaque_less));
                }
                else
                {
                    return pos(hpx::min_element(policy, first, last));
                }
            }
            if (algorithm == "max_element")
            {
                if constexpr (opaque_ops)
                {
                    return pos(
                        hpx::max_element(policy, first, last, opaque_less));
                }
                else
                {
                    return pos(hpx::max_element(policy, first, last));
                }
            }
            if (algorithm == "minmax_element")
            {
                auto const combine = [&](auto const& result) {
                    return pos(result.min) *
                        static_cast<std::ptrdiff_t>(in.a.size()) +
                        pos(result.max);
                };
                if constexpr (opaque_ops)
                {
                    return combine(
                        hpx::minmax_element(policy, first, last, opaque_less));
                }
                else
                {
                    return combine(hpx::minmax_element(policy, first, last));
                }
            }
            if (algorithm == "lexicographical_compare")
            {
                bool result = false;
                if constexpr (opaque_ops)
                {
                    result = hpx::lexicographical_compare(policy, first, last,
                        in.b.begin(), in.b.end(), opaque_less);
                }
                else
                {
                    result = hpx::lexicographical_compare(
                        policy, first, last, in.b.begin(), in.b.end());
                }
                return result ? 1 : 0;
            }
            if (algorithm == "is_heap")
            {
                bool result = false;
                if constexpr (opaque_ops)
                    result = hpx::is_heap(policy, first, last, opaque_less);
                else
                    result = hpx::is_heap(policy, first, last);
                return result ? 1 : 0;
            }
            if (algorithm == "is_heap_until")
            {
                if constexpr (opaque_ops)
                {
                    return pos(
                        hpx::is_heap_until(policy, first, last, opaque_less));
                }
                else
                {
                    return pos(hpx::is_heap_until(policy, first, last));
                }
            }
        }
        if constexpr (Target::runs_fill)
        {
            if (algorithm == "fill" || algorithm == "fill_zero")
            {
                T const value = static_cast<T>(
                    algorithm == "fill" ? runtime_three : runtime_zero);
                hpx::fill(policy, first, last, value);
                return read_later;
            }
            if (algorithm == "fill_n")
            {
                T const value = static_cast<T>(runtime_three);
                hpx::fill_n(policy, first, in.a.size(), value);
                return read_later;
            }
        }
        if constexpr (Target::runs_replace)
        {
            if (algorithm == "replace")
            {
                // replaces the zeros with zeros: every call does the same work
                T const old_value = static_cast<T>(runtime_zero);
                T const new_value = static_cast<T>(runtime_zero);
                if constexpr (opaque_ops)
                {
                    hpx::replace_if(
                        policy, first, last,
                        [old_value](auto const& x) { return x == old_value; },
                        new_value);
                }
                else
                {
                    hpx::replace(policy, first, last, old_value, new_value);
                }
                return read_later;
            }
            if (algorithm == "replace_copy")
            {
                T const old_value = static_cast<T>(runtime_zero);
                T const new_value = static_cast<T>(runtime_two);
                if constexpr (opaque_ops)
                {
                    hpx::replace_copy_if(
                        policy, first, last, in.b.begin(),
                        [old_value](auto const& x) { return x == old_value; },
                        new_value);
                }
                else
                {
                    hpx::replace_copy(policy, first, last, in.b.begin(),
                        old_value, new_value);
                }
                return read_later;
            }
        }
        if constexpr (Target::runs_elements)
        {
            auto const f = target.template functions<T>();
            // the function objects as the call gets them
            auto const as_given = [&](auto const& g) {
                if constexpr (opaque_ops)
                    return opaque(g);
                else
                    return mark(g);
            };
            auto const plus = [&] {
                if constexpr (opaque_ops)
                    return opaque(std::plus<T>());
                else
                    return std::plus<T>();
            };

            if (algorithm == "transform")
            {
                hpx::transform(
                    policy, first, last, in.b.begin(), as_given(f.transform));
                return read_later;
            }
            if (algorithm == "transform2")
            {
                hpx::transform(policy, first, last, in.b.begin(), in.b.begin(),
                    as_given(f.transform2));
                return read_later;
            }
            if (algorithm == "for_each")
            {
                hpx::for_each(policy, first, last, as_given(f.for_each));
                return read_later;
            }
            if (algorithm == "copy")
            {
                hpx::copy(policy, first, last, in.b.begin());
                return read_later;
            }
            if (algorithm == "reduce")
            {
                return static_cast<std::ptrdiff_t>(
                    hpx::reduce(policy, first, last, T(0), plus()));
            }
            if (algorithm == "transform_reduce")
            {
                return static_cast<std::ptrdiff_t>(hpx::transform_reduce(
                    policy, first, last, T(0), plus(), as_given(f.transform)));
            }
            if (algorithm == "transform_reduce2")
            {
                // the dot product of the input with itself
                if constexpr (opaque_ops)
                {
                    return static_cast<std::ptrdiff_t>(hpx::transform_reduce(
                        policy, first, last, first, T(0),
                        opaque(std::plus<T>()), opaque(std::multiplies<T>())));
                }
                else
                {
                    return static_cast<std::ptrdiff_t>(hpx::transform_reduce(
                        policy, first, last, first, T(0)));
                }
            }
            if (algorithm == "count")
            {
                if constexpr (opaque_ops)
                {
                    return hpx::count_if(policy, first, last,
                        [](auto const& x) { return x == T(1); });
                }
                else
                {
                    return hpx::count(policy, first, last, T(1));
                }
            }
            if (algorithm == "count_if")
            {
                return hpx::count_if(policy, first, last, as_given(f.count_if));
            }
        }
        return unsupported;
    }

    // The result of a call that returned read_later, from the containers
    template <typename Target, typename Container, typename T>
    std::ptrdiff_t read_result(Target const& target,
        std::string const& algorithm, inputs<Container, T> const& in,
        std::size_t const size)
    {
        auto const read = [&](Container const& c, std::size_t const i) {
            return static_cast<std::ptrdiff_t>(target.read(c, i));
        };
        if (algorithm == "replace_copy")
            return read(in.b, 0) * 10 + read(in.b, size - 1);
        if (algorithm == "transform" || algorithm == "transform2" ||
            algorithm == "copy")
        {
            return read(in.b, size - 2) * 10 + read(in.b, size - 1);
        }
        if (algorithm == "replace" || algorithm == "for_each")
            return read(in.a, size - 2) * 10 + read(in.a, size - 1);
        return read(in.a, size / 2);
    }

    // The standard library's algorithms; unsupported where there is none here.
    template <typename T, typename Functions>
    outcome call_std(std::string const& algorithm,
        inputs<std::vector<T>, T>& in, Functions const& f)
    {
        auto const first = in.a.begin();
        auto const last = in.a.end();
        auto const pos = [&](auto it) { return std::distance(first, it); };

        if (algorithm == "equal")
            return std::equal(first, last, in.b.begin(), in.b.end()) ? 1 : 0;
        if (algorithm == "mismatch")
        {
            return pos(
                std::mismatch(first, last, in.b.begin(), in.b.end()).first);
        }
        if (algorithm == "find")
            return pos(std::find(first, last, T(2)));
        if (algorithm == "lexicographical_compare")
        {
            return std::lexicographical_compare(
                       first, last, in.b.begin(), in.b.end()) ?
                1 :
                0;
        }
        if (algorithm == "fill" || algorithm == "fill_zero")
        {
            T const value = static_cast<T>(
                algorithm == "fill" ? runtime_three : runtime_zero);
            std::fill(first, last, value);
            return read_later;
        }
        if (algorithm == "fill_n")
        {
            std::fill_n(first, in.a.size(), static_cast<T>(runtime_three));
            return read_later;
        }
        if (algorithm == "replace")
        {
            std::replace(first, last, static_cast<T>(runtime_zero),
                static_cast<T>(runtime_zero));
            return read_later;
        }
        if (algorithm == "replace_copy")
        {
            std::replace_copy(first, last, in.b.begin(),
                static_cast<T>(runtime_zero), static_cast<T>(runtime_two));
            return read_later;
        }
        if (algorithm == "transform")
        {
            std::transform(first, last, in.b.begin(), f.transform);
            return read_later;
        }
        if (algorithm == "transform2")
        {
            std::transform(
                first, last, in.b.begin(), in.b.begin(), f.transform2);
            return read_later;
        }
        if (algorithm == "for_each")
        {
            std::for_each(first, last, f.for_each);
            return read_later;
        }
        if (algorithm == "copy")
        {
            std::copy(first, last, in.b.begin());
            return read_later;
        }
        if (algorithm == "reduce")
            return static_cast<std::ptrdiff_t>(std::reduce(first, last, T(0)));
        if (algorithm == "transform_reduce")
        {
            return static_cast<std::ptrdiff_t>(std::transform_reduce(
                first, last, T(0), std::plus<T>(), f.transform));
        }
        if (algorithm == "transform_reduce2")
        {
            return static_cast<std::ptrdiff_t>(
                std::transform_reduce(first, last, first, T(0)));
        }
        if (algorithm == "count")
            return std::count(first, last, T(1));
        if (algorithm == "count_if")
            return std::count_if(first, last, f.count_if);
        return unsupported;
    }

    // The C library's functions, where they give the algorithm's result;
    // unsupported elsewhere.
    template <typename T>
    outcome call_libc(
        std::string const& algorithm, inputs<std::vector<T>, T>& in)
    {
        std::size_t const size = in.a.size();
        if (algorithm == "find" && sizeof(T) == 1 && std::is_integral_v<T>)
        {
            // (2 is a value of every type here, no range check needed)
            void const* p = std::memchr(
                in.a.data(), static_cast<unsigned char>(T(2)), size);
            return p == nullptr ? static_cast<std::ptrdiff_t>(size) :
                                  static_cast<T const*>(p) - in.a.data();
        }
        if (algorithm == "equal" && std::is_integral_v<T>)
        {
            return in.a.size() == in.b.size() &&
                    std::memcmp(in.a.data(), in.b.data(), size * sizeof(T)) ==
                        0 ?
                1 :
                0;
        }
        if (algorithm == "lexicographical_compare" &&
            std::is_same_v<T, std::uint8_t>)
        {
            std::size_t const n = (std::min) (in.a.size(), in.b.size());
            int const r = std::memcmp(in.a.data(), in.b.data(), n);
            return r < 0 || (r == 0 && in.a.size() < in.b.size()) ? 1 : 0;
        }
        if ((algorithm == "fill" || algorithm == "fill_n" ||
                algorithm == "fill_zero") &&
            sizeof(T) == 1)
        {
            T const value = static_cast<T>(
                algorithm == "fill_zero" ? runtime_zero : runtime_three);
            std::memset(in.a.data(), static_cast<unsigned char>(value), size);
            return read_later;
        }
        return unsupported;
    }

    ///////////////////////////////////////////////////////////////////////////
    struct options
    {
        std::vector<std::size_t> sizes;
        double min_time = 0.05;
        int min_runs = 5;
        int max_runs = 1000;
    };

    // The median of the times of one point (at least one timed run), after a
    // run that isn't timed, which gives the result (unsupported where f has
    // no such function); consistent says whether all runs gave it.
    template <typename F>
    double time_function(
        F&& f, options const& opts, outcome& result, bool& consistent)
    {
        result = f();
        consistent = true;
        if (result == unsupported)
            return 0.0;

        std::vector<double> times;
        double total = 0.0;
        int const min_runs = (std::max) (opts.min_runs, 1);
        while (static_cast<int>(times.size()) < min_runs ||
            (total < opts.min_time &&
                static_cast<int>(times.size()) < opts.max_runs))
        {
            std::uint64_t const start =
                hpx::chrono::high_resolution_clock::now();
            outcome const r = f();
            double const t =
                static_cast<double>(
                    hpx::chrono::high_resolution_clock::now() - start) *
                1e-9;
            if (r != result)
                consistent = false;
            times.push_back(t);
            total += t;
        }
        std::sort(times.begin(), times.end());
        return times[times.size() / 2];
    }

    template <typename T, typename Target>
    void run_type(Target const& target,
        std::vector<std::string> const& algorithms,
        std::vector<std::string> const& policies, options const& opts)
    {
        for (auto const& algorithm : algorithms)
        {
            for (std::size_t const size : opts.sizes)
            {
                if (!target.template fits<T>(size))
                {
                    std::cout << "# " << algorithm << ',' << type_name<T>()
                              << ',' << size << ": too large here\n";
                    continue;
                }

                if (size < min_size)
                {
                    std::cout << "# " << algorithm << ',' << type_name<T>()
                              << ',' << size << ": too small, at least "
                              << min_size << " elements\n";
                    continue;
                }

                if (algorithm == "minmax_element" && size > max_minmax_size)
                {
                    std::cout << "# " << algorithm << ',' << type_name<T>()
                              << ',' << size << ": too large to check, at most "
                              << max_minmax_size << " elements\n";
                    continue;
                }

                auto const values = make_values<T>(algorithm, size);
                using container = typename Target::template container<T>;
                std::ptrdiff_t expected = 0;
                bool have_expected = false;
                bool first_policy = true;

                for (auto const& policy : policies)
                {
                    // every policy starts from the same data (not timed)
                    inputs<container, T> in{target.make(values.a),
                        target.make(values.b), values.needle};
                    // every name in --policies counts, known or not
                    bool const is_first = std::exchange(first_policy, false);

                    outcome result;
                    bool consistent = true;
                    double t = 0.0;
                    auto const timed = [&](auto const& f) {
                        t = time_function(f, opts, result, consistent);
                    };
                    bool const known = target.with_policy(policy,
                        [&](auto const& p, auto const opaque_ops,
                            auto const& mark) {
                            auto const once = [&] {
                                return call(
                                    target, algorithm, p, opaque_ops, mark, in);
                            };
                            timed(once);

                            // the check reads what the timed calls left,
                            // before measure may call once more
                            if (result == read_later)
                                result =
                                    read_result(target, algorithm, in, size);
                            if (result != unsupported)
                            {
                                target.measure(algorithm, type_name<T>(), size,
                                    policy, once);
                            }
                        });
                    if (!known)
                    {
                        if constexpr (Target::host_memory)
                        {
                            if (policy == "std")
                            {
                                timed([&] {
                                    return call_std(algorithm, in,
                                        target.template functions<T>());
                                });
                            }
                            else if (policy == "libc")
                            {
                                timed([&] { return call_libc(algorithm, in); });
                            }
                            else
                            {
                                std::cerr << "unknown policy " << policy
                                          << "\n";
                                continue;
                            }
                        }
                        else
                        {
                            std::cerr << "unknown policy " << policy << "\n";
                            continue;
                        }
                    }

                    // no such function for this point
                    if (result == unsupported)
                        continue;
                    if (result == read_later)
                        result = read_result(target, algorithm, in, size);

                    // an inconsistent point is wrong, and isn't the reference;
                    // a reference other than the first policy says so, as its
                    // row wasn't compared with anything
                    char const* status = "WRONG";
                    if (consistent && !have_expected)
                    {
                        expected = result.value;
                        have_expected = true;
                        status = is_first ? "ok" : "reference";
                    }
                    else if (consistent && result.value == expected)
                    {
                        status = "ok";
                    }

                    std::size_t const bytes =
                        (in.a.size() + in.b.size()) * sizeof(T);
                    std::cout << algorithm << ',' << type_name<T>() << ','
                              << size << ',' << policy << ','
                              << target.threads() << ',' << t << ','
                              << (static_cast<double>(bytes) / t * 1e-9) << ','
                              << status << std::endl;
                }
            }
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    /// The options of the driver, with the program's default policies and
    /// types; the program adds its executors.
    inline void add_options(hpx::program_options::options_description& desc,
        std::string const& policies =
            "seq_scalar,seq,simd,par_scalar,par,par_simd",
        std::string const& types = "int32,float,double")
    {
        using namespace hpx::program_options;
        // clang-format off
        desc.add_options()
            ("algorithms", value<std::string>()->default_value("all"),
             "comma separated algorithms and groups: all (search), group4 "
             "(fill and replace), elements")
            ("policies", value<std::string>()->default_value(policies),
             "comma separated policies (the first one gives the expected "
             "result; where it can't run an algorithm, the next one does, and "
             "its row says reference instead of ok)")
            ("types", value<std::string>()->default_value(types),
             "comma separated value types (int8, uint8, int16, int32, int64, "
             "float, double)")
            ("min_exp", value<int>()->default_value(10),
             "smallest size, a power of two")
            ("max_exp", value<int>()->default_value(24),
             "largest size, a power of two")
            ("min_time", value<double>()->default_value(0.05),
             "time in seconds to fill with runs of each point")
            ("min_runs", value<int>()->default_value(5),
             "least number of timed runs of each point")
            ("header", "print the CSV header line")
            ;
        // clang-format on
    }

    /// The lines before the times: the datapar backend, and the CSV header
    inline void print_preamble(hpx::program_options::variables_map& vm)
    {
        std::cout << "# datapar";
#if defined(HPX_HAVE_DATAPAR_EVE)
        std::cout << " EVE";
#elif defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
        std::cout << " std::experimental::simd";
#elif defined(HPX_HAVE_DATAPAR_EMULATION)
        std::cout << " emulation";
#elif defined(HPX_HAVE_DATAPAR_SVE)
        std::cout << " SVE";
#endif
#if defined(HPX_HAVE_DATAPAR_ARCH)
        std::cout << ", instruction set " << HPX_HAVE_DATAPAR_ARCH;
#endif
#if defined(HPX_HAVE_DATAPAR)
        std::cout << ", native packs of "
                  << hpx::parallel::traits::vector_pack_size_v<
                         hpx::parallel::traits::vector_pack_type_t<float>> *
                sizeof(float)
                  << " bytes";
#endif
        std::cout << "\n";
        if (vm.count("header"))
        {
            std::cout << "algorithm,type,size,policy,threads,seconds,"
                         "gbytes_per_s,check"
                      << std::endl;
        }
    }

    /// Times the algorithms, policies, types and sizes of the options on
    /// the target.
    template <typename Target>
    void run(Target const& target, hpx::program_options::variables_map& vm)
    {
        options opts;
        int const min_exp = vm["min_exp"].as<int>();
        int const max_exp = vm["max_exp"].as<int>();
        if (min_exp < 0 || max_exp < min_exp ||
            max_exp >= std::numeric_limits<std::size_t>::digits)
        {
            throw std::invalid_argument(
                "--min_exp and --max_exp: 0 <= min_exp <= max_exp < the bits "
                "of a size");
        }
        for (int e = min_exp; e <= max_exp; ++e)
            opts.sizes.push_back(std::size_t(1) << e);
        opts.min_time = vm["min_time"].as<double>();
        opts.min_runs = vm["min_runs"].as<int>();

        // the algorithms, with the names of the groups replaced by theirs
        std::vector<std::string> algorithms;
        for (auto const& name : split(vm["algorithms"].as<std::string>()))
        {
            auto const append = [&](std::vector<std::string> const& group) {
                algorithms.insert(algorithms.end(), group.begin(), group.end());
            };
            if (name == "all")
                append(search_algorithms);
            else if (name == "group4")
            {
                append(fill_algorithms);
                append(replace_algorithms);
            }
            else if (name == "elements")
                append(element_algorithms);
            else
                algorithms.push_back(name);
        }
        std::vector<std::string> const policies =
            split(vm["policies"].as<std::string>());

        auto const run_if = [&](auto type) {
            using T = decltype(type);
            if constexpr (Target::template has_type<T>)
                run_type<T>(target, algorithms, policies, opts);
            else
                std::cerr << "type " << type_name<T>() << " not here\n";
        };
        for (auto const& type : split(vm["types"].as<std::string>()))
        {
            if (type == "int8")
                run_if(std::int8_t());
            else if (type == "uint8")
                run_if(std::uint8_t());
            else if (type == "int16")
                run_if(std::int16_t());
            else if (type == "int32")
                run_if(std::int32_t());
            else if (type == "int64")
                run_if(std::int64_t());
            else if (type == "float")
                run_if(float());
            else if (type == "double")
                run_if(double());
            else
                std::cerr << "unknown type " << type << "\n";
        }
    }
}    // namespace datapar_benchmark
