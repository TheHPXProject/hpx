//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <numeric>
#include <random>
#include <variant>
#include <vector>

#include "loops.hpp"

namespace single_loop {

    data::data(std::size_t const n, std::uint64_t const seed)
      : a(n)
      , b(n)
      , c(n)
      , rest(n)
      , chars_a(n, 'a')
      , chars_b(n, 'a')
      , ones(n, 1.0)
      , coin(n)
      , boxed_c(n)
      , boxed_rest(n)
    {
        std::mt19937_64 gen(seed);
        std::uniform_real_distribution<double> dist(0.0, 1.0);
        for (auto& x : a)
            x = dist(gen);
        b = a;
        // merge: two sorted halves of random values
        auto const half = static_cast<std::ptrdiff_t>(n / 2);
        std::sort(b.begin(), b.begin() + half);
        std::sort(b.begin() + half, b.end());
        sorted_b = b;
        values_a = a;
        std::bernoulli_distribution flip(0.5);
        std::copy_if(b.begin(), b.begin() + half, std::back_inserter(some_b),
            [&](double) { return flip(gen); });
        values_some_b = some_b;
        for (auto& x : coin)
            x = flip(gen) ? 1.0 : 0.0;
        values_coin = coin;
    }

    void restore(loop const& l, data& d)
    {
        if (l.properties.reads == input::coin && d.coin_changed)
        {
            std::copy(
                d.values_coin.begin(), d.values_coin.end(), d.coin.begin());
            d.coin_changed = false;
        }
    }

    void touch(loop const& l, data const& d)
    {
        input const reads = l.properties.reads;
        std::vector<double> const& values_read = reads == input::coin ? d.coin :
            reads == input::sorted_halves                             ? d.b :
            reads == input::ones                                      ? d.ones :
                                                                        d.a;

        double sum = std::accumulate(d.chars_a.begin(), d.chars_a.end(), 0.0);
        sum = std::accumulate(d.chars_b.begin(), d.chars_b.end(), sum);
        for (auto const* boxes : {&d.boxed_rest, &d.boxed_c})
        {
            sum = std::accumulate(boxes->begin(), boxes->end(), sum,
                [](double const x, boxed const& y) { return x + y.value; });
        }
        for (auto const* values : {&d.rest, &d.values_a, &d.b, &d.some_b, &d.c,
                 &d.ones, &values_read})
            sum = std::accumulate(values->begin(), values->end(), sum);
        double const volatile sink = sum;
        (void) sink;
    }

    // calls f with the number of each worker, on that worker
    template <typename F>
    void for_each_worker(
        executor const& exec, std::size_t const workers, F const& f)
    {
        std::visit(
            [&](auto const& e) {
                hpx::experimental::for_loop(
                    hpx::execution::par.on(e).with(ex::static_chunk_size(1)),
                    std::size_t(0), workers, f);
            },
            exec);
    }

    void write_foreign(executor const& exec, std::size_t const workers, data& d)
    {
        std::size_t const n = d.a.size();
        for_each_worker(exec, workers, [&](std::size_t const i) {
            std::size_t const block = workers - 1 - i;
            auto const first = static_cast<std::ptrdiff_t>(n * block / workers);
            auto const last =
                static_cast<std::ptrdiff_t>(n * (block + 1) / workers);
            std::copy(d.values_a.begin() + first, d.values_a.begin() + last,
                d.a.begin() + first);
            std::copy(d.sorted_b.begin() + first, d.sorted_b.begin() + last,
                d.b.begin() + first);
            std::size_t const some = d.some_b.size();
            auto const some_first =
                static_cast<std::ptrdiff_t>(some * block / workers);
            auto const some_last =
                static_cast<std::ptrdiff_t>(some * (block + 1) / workers);
            std::copy(d.values_some_b.begin() + some_first,
                d.values_some_b.begin() + some_last,
                d.some_b.begin() + some_first);
            std::fill(d.chars_a.begin() + first, d.chars_a.begin() + last, 'a');
            std::fill(d.chars_b.begin() + first, d.chars_b.begin() + last, 'a');
            std::fill(d.ones.begin() + first, d.ones.begin() + last, 1.0);
            std::copy(d.values_coin.begin() + first,
                d.values_coin.begin() + last, d.coin.begin() + first);
        });
        d.coin_changed = false;
    }

    void evict(executor const& exec, std::size_t const workers,
        std::vector<char>& buffer, char const value)
    {
        std::size_t const n = buffer.size();
        for_each_worker(exec, workers, [&](std::size_t const i) {
            auto const first = static_cast<std::ptrdiff_t>(n * i / workers);
            auto const last =
                static_cast<std::ptrdiff_t>(n * (i + 1) / workers);
            std::fill(buffer.begin() + first, buffer.begin() + last, value);
        });
    }

    void warm_up(config const& cfg, executor const& exec,
        std::vector<loop> const& loops, std::size_t const elements)
    {
        data d(elements);
        auto const start = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - start < cfg.warmup)
        {
            for (loop const& l : loops)
            {
                restore(l, d);
                l.run(exec, shape{}, d);
            }
        }
    }

    decision decide(executor const& exec, loop const& l, data& d)
    {
        decision chosen;
        restore(l, d);
        l.run(exec, shape{.record = &chosen}, d);
        return chosen;
    }
}    // namespace single_loop
