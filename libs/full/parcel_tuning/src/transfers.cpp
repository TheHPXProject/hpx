//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/tuning.hpp>
#include <hpx/parcel_tuning/transfers.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

namespace hpx::tuning::detail {

    // the data of a transfer of the given size: a pattern the receiver
    // checks, the same for both localities
    std::vector<std::uint8_t> const& transfer_pattern(std::size_t const size)
    {
        static std::mutex mtx;
        static std::map<std::size_t, std::vector<std::uint8_t>> patterns;

        std::lock_guard<std::mutex> l(mtx);
        auto it = patterns.find(size);
        if (it == patterns.end())
        {
            std::vector<std::uint8_t> v(size);
            for (std::size_t i = 0; i != size; ++i)
            {
                v[i] = static_cast<std::uint8_t>((i * 131 + 7) & 0xff);
            }
            it = patterns.emplace(size, HPX_MOVE(v)).first;
        }
        return it->second;
    }

    bool matches_pattern(
        std::vector<std::uint8_t> const& v, std::size_t const size)
    {
        if (v.size() != size)
        {
            return false;
        }
        std::vector<std::uint8_t> const& expected = transfer_pattern(size);
        return size == 0 || std::memcmp(v.data(), expected.data(), size) == 0;
    }

    // get: the remote locality returns a vector of the size
    std::vector<std::uint8_t> tuning_transfer_get(std::size_t const size)
    {
        return transfer_pattern(size);
    }

    // set: a vector sent as an argument, checked where it arrives
    bool tuning_transfer_set(
        std::vector<std::uint8_t> const& v, std::size_t const size)
    {
        return matches_pattern(v, size);
    }

    // the chunks the conduit of this locality has received: a receive is
    // counted before its message runs, so after a round that sent chunks
    // here the count has them (a send is counted when the conduit reports
    // it complete, which can be after the round has returned)
    std::uint64_t tuning_conduit_chunks_received()
    {
        parcelset::device_conduit const* conduit =
            parcelset::get_device_conduit();
        return conduit == nullptr ? 0 : conduit->statistics().chunks_received;
    }
}    // namespace hpx::tuning::detail

HPX_PLAIN_ACTION(
    hpx::tuning::detail::tuning_transfer_get, hpx_tuning_transfer_get_action)
HPX_PLAIN_ACTION(
    hpx::tuning::detail::tuning_transfer_set, hpx_tuning_transfer_set_action)
HPX_PLAIN_ACTION(hpx::tuning::detail::tuning_conduit_chunks_received,
    hpx_tuning_conduit_chunks_received_action)

namespace hpx::tuning {

    std::vector<std::size_t> default_transfer_sizes()
    {
        std::vector<std::size_t> sizes;
        for (std::size_t size = 1024; size <= (std::size_t(64) << 20);
            size *= 2)
        {
            sizes.push_back(size);
        }
        return sizes;
    }

    namespace {

        // the chunks of each direction are counted where they arrive: a get
        // brings them here, a set to the remote locality (see
        // tuning_conduit_chunks_received)
        std::uint64_t chunks_received_here()
        {
            return detail::tuning_conduit_chunks_received();
        }

        std::uint64_t chunks_received_there(hpx::id_type const& remote)
        {
            return hpx_tuning_conduit_chunks_received_action()(remote);
        }

        // the rounds of one size and direction: their times in microseconds,
        // and the rounds whose data arrived wrong
        template <typename Round>
        std::vector<double> run_rounds(
            Round&& round, transfer_options const& options, std::size_t& errors)
        {
            for (std::size_t i = 0; i != options.warmup; ++i)
            {
                if (!round())
                {
                    ++errors;
                }
            }

            std::vector<double> times;
            times.reserve(options.rounds);
            auto const start = std::chrono::steady_clock::now();
            for (std::size_t i = 0; i != options.rounds; ++i)
            {
                auto const t0 = std::chrono::steady_clock::now();
                if (!round())
                {
                    ++errors;
                }
                auto const t1 = std::chrono::steady_clock::now();
                times.push_back(
                    std::chrono::duration<double, std::micro>(t1 - t0).count());

                if (times.size() >= options.min_rounds &&
                    std::chrono::duration<double>(t1 - start).count() >=
                        options.limit_s)
                {
                    break;
                }
            }
            return times;
        }

        // sends vectors to the destination until the conduit moves them, so
        // that its check whether it reaches the destination is done before
        // the measurements; gives up after a few seconds (the conduit
        // doesn't move host chunks, or not to this destination)
        void prime_conduit(hpx::id_type const& remote, std::size_t const size)
        {
            if (parcelset::get_device_conduit() == nullptr)
            {
                return;
            }
            // both directions: a set primes this locality's sending to the
            // remote one, a get the remote locality's sending to this one
            // (without it, the first gets of a size the conduit moves went
            // through the parcelport)
            std::vector<std::uint8_t> const& data =
                detail::transfer_pattern(size);
            bool set_primed = false;
            bool get_primed = false;
            auto const deadline =
                std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (!(set_primed && get_primed) &&
                std::chrono::steady_clock::now() < deadline)
            {
                if (!set_primed)
                {
                    std::uint64_t const before = chunks_received_there(remote);
                    hpx_tuning_transfer_set_action()(remote, data, size);
                    set_primed = chunks_received_there(remote) != before;
                }
                if (!get_primed)
                {
                    std::uint64_t const before = chunks_received_here();
                    hpx_tuning_transfer_get_action()(remote, size);
                    get_primed = chunks_received_here() != before;
                }
            }
        }
    }    // namespace

    namespace {

        double median_of(std::vector<double> values)
        {
            std::sort(values.begin(), values.end());
            std::size_t const n = values.size();
            return n % 2 != 0 ? values[n / 2] :
                                (values[n / 2 - 1] + values[n / 2]) / 2.0;
        }

        // the median over the passes of each value of a summary
        summary combine_summaries(std::vector<summary> const& s)
        {
            auto const median_field = [&](double summary::* field) {
                std::vector<double> values;
                values.reserve(s.size());
                for (summary const& x : s)
                    values.push_back(x.*field);
                return median_of(HPX_MOVE(values));
            };
            summary r;
            for (summary const& x : s)
                r.count += x.count;
            r.min = median_field(&summary::min);
            r.q1 = median_field(&summary::q1);
            r.median = median_field(&summary::median);
            r.q3 = median_field(&summary::q3);
            r.p90 = median_field(&summary::p90);
            r.max = median_field(&summary::max);
            return r;
        }
    }    // namespace

    combined_curve combine_passes(
        std::vector<std::vector<transfer_point>> const& passes,
        double const max_spread, std::size_t const requested)
    {
        combined_curve result;
        for (std::vector<transfer_point> const& pass : passes)
        {
            for (transfer_point const& p : pass)
            {
                result.errors += p.errors;
            }
        }
        if (passes.empty())
            return result;
        // the majority is one of the passes requested, of which some may
        // have failed
        std::size_t const voters = (std::max) (passes.size(), requested);
        if (voters == 1)
        {
            result.points = passes.front();
            return result;
        }

        // the sizes of the first pass, in its order, that every pass measured
        for (transfer_point const& first : passes.front())
        {
            std::vector<transfer_point const*> at_size;
            for (std::vector<transfer_point> const& pass : passes)
            {
                auto const it = std::find_if(
                    pass.begin(), pass.end(), [&](transfer_point const& p) {
                        return p.size == first.size;
                    });
                if (it == pass.end())
                    break;
                at_size.push_back(&*it);
            }
            if (at_size.size() != passes.size())
                continue;

            // the passes by their medians (get and set together)
            auto const cost = [](transfer_point const* p) {
                return p->get_us.median + p->set_us.median;
            };
            std::size_t errors = 0;
            for (transfer_point const* p : at_size)
            {
                errors += p->errors;    // of every pass, also one outvoted
            }
            std::sort(at_size.begin(), at_size.end(),
                [&](transfer_point const* a, transfer_point const* b) {
                    return cost(a) < cost(b);
                });

            // the largest group of passes whose medians lie within
            // max_spread of the group's smallest (of the groups of that
            // size, the one with the smallest spread)
            std::size_t group_begin = 0;
            std::size_t group_size = 0;
            double group_spread = 0.0;
            for (std::size_t lo = 0, hi = 0; lo != at_size.size(); ++lo)
            {
                double const lowest = cost(at_size[lo]);
                if (lowest <= 0.0)
                {
                    continue;
                }
                hi = (std::max) (hi, lo);
                while (hi + 1 != at_size.size() &&
                    cost(at_size[hi + 1]) <= lowest * (1.0 + max_spread))
                {
                    ++hi;
                }
                std::size_t const n = hi - lo + 1;
                double const spread = cost(at_size[hi]) / lowest;
                if (n > group_size ||
                    (n == group_size && spread < group_spread))
                {
                    group_begin = lo;
                    group_size = n;
                    group_spread = spread;
                }
            }

            // a majority of the passes has to agree
            if (2 * group_size <= voters)
            {
                result.unstable.push_back(first.size);
                continue;
            }

            std::vector<summary> gets;
            std::vector<summary> sets;
            std::vector<double> chunks;
            std::vector<double> chunks_get;
            std::vector<double> chunks_set;
            for (std::size_t i = group_begin; i != group_begin + group_size;
                ++i)
            {
                gets.push_back(at_size[i]->get_us);
                sets.push_back(at_size[i]->set_us);
                chunks.push_back(at_size[i]->conduit_chunks_per_round);
                chunks_get.push_back(at_size[i]->conduit_chunks_per_get);
                chunks_set.push_back(at_size[i]->conduit_chunks_per_set);
            }

            transfer_point combined;
            combined.size = first.size;
            combined.get_us = combine_summaries(gets);
            combined.set_us = combine_summaries(sets);
            combined.conduit_chunks_per_round = median_of(HPX_MOVE(chunks));
            combined.conduit_chunks_per_get = median_of(HPX_MOVE(chunks_get));
            combined.conduit_chunks_per_set = median_of(HPX_MOVE(chunks_set));
            combined.errors = errors;
            result.points.push_back(combined);
        }
        return result;
    }

    std::vector<transfer_point> measure_transfers(
        hpx::id_type const& remote, transfer_options const& options)
    {
        std::vector<std::size_t> const sizes =
            options.sizes.empty() ? default_transfer_sizes() : options.sizes;

        std::size_t largest = 0;
        for (std::size_t const size : sizes)
        {
            largest = (std::max) (largest, size);
        }
        prime_conduit(remote, (std::min) (largest, std::size_t(1) << 20));

        std::vector<transfer_point> points;
        points.reserve(sizes.size());
        for (std::size_t const size : sizes)
        {
            transfer_point p;
            p.size = size;

            bool const has_conduit = parcelset::get_device_conduit() != nullptr;
            std::uint64_t const get_before =
                has_conduit ? chunks_received_here() : 0;

            std::vector<double> const get_times = run_rounds(
                [&]() {
                    return detail::matches_pattern(
                        hpx_tuning_transfer_get_action()(remote, size), size);
                },
                options, p.errors);

            std::uint64_t const get_after =
                has_conduit ? chunks_received_here() : 0;
            std::uint64_t const set_before =
                has_conduit ? chunks_received_there(remote) : 0;

            std::vector<std::uint8_t> const& data =
                detail::transfer_pattern(size);
            std::vector<double> const set_times = run_rounds(
                [&]() {
                    return hpx_tuning_transfer_set_action()(remote, data, size);
                },
                options, p.errors);

            std::uint64_t const set_after =
                has_conduit ? chunks_received_there(remote) : 0;
            // (at least one, for no rounds at all)
            std::size_t const get_rounds =
                (std::max) (options.warmup + get_times.size(), std::size_t(1));
            std::size_t const set_rounds =
                (std::max) (options.warmup + set_times.size(), std::size_t(1));
            p.conduit_chunks_per_round =
                static_cast<double>(
                    (get_after - get_before) + (set_after - set_before)) /
                static_cast<double>(get_rounds + set_rounds);
            p.conduit_chunks_per_get =
                static_cast<double>(get_after - get_before) /
                static_cast<double>(get_rounds);
            p.conduit_chunks_per_set =
                static_cast<double>(set_after - set_before) /
                static_cast<double>(set_rounds);
            p.get_us = summarize(get_times);
            p.set_us = summarize(set_times);
            if (options.progress)
                options.progress(p);
            points.push_back(p);
        }
        return points;
    }
}    // namespace hpx::tuning

#endif
