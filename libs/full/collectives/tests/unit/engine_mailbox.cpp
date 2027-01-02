//  Copyright (c) 2026 Anshuman Agrawal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Runs the schedules of the collectives engine on its mailbox. All sites are in
// this process, and the messages between them are delivered in random order,
// also before the operation has started at the receiving site.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

namespace engine = hpx::collectives::detail::engine;

namespace {

    unsigned int seed = std::random_device{}();
    std::mt19937 gen;

    // The messages that are on their way.
    hpx::spinlock network_mtx;
    std::vector<std::function<void()>> network;

    void add_to_network(std::function<void()> message)
    {
        std::lock_guard lock(network_mtx);
        network.push_back(std::move(message));
    }

    template <typename T>
    void send_by_hand(hpx::id_type const&, engine::msg_header const& header,
        engine::message_payload<T> payload)
    {
        add_to_network(
            [header,
                p = std::make_shared<engine::message_payload<T>>(std::move(
                    payload))] { engine::deliver<T>(header, std::move(*p)); });
    }

    void send_error_by_hand(hpx::id_type const&,
        engine::msg_header const& header, std::string message)
    {
        add_to_network([header, message = std::move(message)] {
            engine::registry_deliver_error(header, message);
        });
    }

    // Every message is delivered by a thread of its own.
    template <typename T>
    void send_by_thread(hpx::id_type const&, engine::msg_header const& header,
        engine::message_payload<T> payload)
    {
        hpx::post([header, p = std::move(payload)]() mutable {
            engine::deliver<T>(header, std::move(p));
        });
    }

    void send_error_by_thread(hpx::id_type const&,
        engine::msg_header const& header, std::string message)
    {
        hpx::post([header, message = std::move(message)] {
            engine::registry_deliver_error(header, message);
        });
    }

    // Start all operations and deliver all messages, in random order, until the
    // operations have completed. They may continue on threads of their own.
    void run_shuffled(std::vector<std::function<void()>> starts,
        std::atomic<std::size_t> const& completed)
    {
        std::size_t const expected = starts.size();
        while (true)
        {
            std::function<void()> next;
            {
                std::lock_guard lock(network_mtx);
                std::size_t const size = starts.size() + network.size();
                if (size != 0)
                {
                    std::size_t index =
                        std::uniform_int_distribution<std::size_t>(0, size - 1)(
                            gen);
                    auto& from = index < starts.size() ? starts : network;
                    if (index >= starts.size())
                    {
                        index -= starts.size();
                    }
                    next = std::move(from[index]);
                    from.erase(
                        from.begin() + static_cast<std::ptrdiff_t>(index));
                }
                else if (completed == expected)
                {
                    return;
                }
            }
            if (next)
            {
                next();
            }
            else
            {
                hpx::this_thread::yield();
            }
        }
    }

    engine::comm_key new_communicator()
    {
        static std::uint64_t id = 0;
        return {0x5a17c0de, ++id};
    }

    template <typename T>
    struct outcome
    {
        std::optional<T> value;
        std::vector<T> parts;
        std::exception_ptr error;
    };

    // What one site passes to its operation.
    template <typename T>
    struct input
    {
        engine::program prog;
        std::optional<T> value;
        std::vector<T> slices;
        bool gather = false;
    };

    template <typename T>
    using reducer = std::function<T(T const&, T const&)>;

    template <typename T>
    void start(engine::registry_key const& key, input<T> in,
        reducer<T> const& op, bool use_threads,
        std::function<void(outcome<T>)> done)
    {
        typename engine::op_state<T>::start_config cfg;
        cfg.prog = std::make_shared<engine::program const>(std::move(in.prog));
        cfg.route = [](std::uint32_t peer) {
            return engine::peer_route{hpx::id_type(), peer};
        };
        cfg.send_fn = use_threads ? &send_by_thread<T> : &send_by_hand<T>;
        cfg.send_error_fn =
            use_threads ? &send_error_by_thread : &send_error_by_hand;
        cfg.value = std::move(in.value);
        cfg.expect_slice_source = !in.slices.empty();
        cfg.slice_source = std::move(in.slices);
        cfg.gather_parts = in.gather;
        cfg.consume_acc_on_send = !engine::is_truly_copy_constructible_v<T>;
        if (op)
        {
            cfg.reducer = [op](std::optional<T>& acc,
                              engine::message_payload<T>&& incoming,
                              bool incoming_on_left) {
                T const& other = incoming.get();    // leaves it there
                acc = incoming_on_left ? op(other, *acc) : op(*acc, other);
            };
        }
        cfg.completion = [done = std::move(done), gather = in.gather](
                             engine::op_state<T>* s, std::exception_ptr ep) {
            outcome<T> result;
            result.error = std::move(ep);
            if (!result.error)
            {
                if (gather)
                {
                    result.parts = s->take_parts();
                }
                else if (s->has_value())
                {
                    result.value = s->take_value();
                }
            }
            done(std::move(result));
        };
        engine::start_operation<T>(key, std::move(cfg));
    }

    // Run one operation at all sites and return what they get.
    template <typename T>
    std::vector<outcome<T>> run_all(std::vector<input<T>> inputs,
        engine::op_kind kind, reducer<T> const& op, bool use_threads)
    {
        std::size_t const n = inputs.size();
        auto const comm = new_communicator();
        std::vector<outcome<T>> results(n);

        if (use_threads)
        {
            std::vector<hpx::promise<void>> promises(n);
            std::vector<hpx::future<void>> ready;
            for (auto& p : promises)
            {
                ready.push_back(p.get_future());
            }
            for (std::uint32_t site = 0; site != n; ++site)
            {
                hpx::post([&, site] {
                    start<T>({comm, site, 1, kind}, std::move(inputs[site]), op,
                        true, [&, site](outcome<T> r) {
                            results[site] = std::move(r);
                            promises[site].set_value();
                        });
                });
            }
            hpx::wait_all(ready);
            return results;
        }

        std::atomic<std::size_t> completed(0);
        std::vector<std::function<void()>> starts;
        for (std::uint32_t site = 0; site != n; ++site)
        {
            starts.push_back([&, site] {
                start<T>({comm, site, 1, kind}, std::move(inputs[site]), op,
                    false, [&, site](outcome<T> r) {
                        results[site] = std::move(r);
                        ++completed;
                    });
            });
        }
        run_shuffled(std::move(starts), completed);
        return results;
    }

    std::string value_of(std::uint32_t site)
    {
        return "(" + std::to_string(site) + ")";
    }

    // Concatenation shows each change of the order of the operands.
    std::string join(std::uint32_t begin, std::uint32_t end)
    {
        std::string result;
        for (std::uint32_t site = begin; site != end; ++site)
        {
            result += value_of(site);
        }
        return result;
    }

    template <typename Generator>
    std::vector<input<std::string>> with_values(
        std::uint32_t n, Generator&& generator)
    {
        std::vector<input<std::string>> inputs(n);
        for (std::uint32_t site = 0; site != n; ++site)
        {
            inputs[site].prog = generator(site);
            inputs[site].value = value_of(site);
        }
        return inputs;
    }

    ///////////////////////////////////////////////////////////////////////////
    void test_schedules(std::uint32_t n, bool use_threads)
    {
        using engine::op_kind;
        reducer<std::string> const concat = std::plus<std::string>();
        std::uint32_t const root = n / 2;

        for (std::uint32_t const radix : {2u, 3u, 4u})
        {
            auto const results = run_all<std::string>(
                with_values(n,
                    [&](std::uint32_t site) {
                        return engine::recursive_multiplying(n, site, radix);
                    }),
                op_kind::all_reduce, concat, use_threads);
            for (auto const& r : results)
            {
                HPX_TEST(!r.error);
                HPX_TEST_EQ(r.value.value_or(""), join(0, n));
            }
        }

        {
            auto inputs = with_values(n, [&](std::uint32_t site) {
                return engine::binomial_broadcast(n, site, root);
            });
            for (std::uint32_t site = 0; site != n; ++site)
            {
                if (site != root)
                {
                    inputs[site].value.reset();
                }
            }
            auto const results = run_all<std::string>(
                std::move(inputs), op_kind::broadcast, {}, use_threads);
            for (auto const& r : results)
            {
                HPX_TEST(!r.error);
                HPX_TEST_EQ(r.value.value_or(""), value_of(root));
            }
        }

        {
            auto inputs = with_values(n, [&](std::uint32_t site) {
                return engine::star_gather(n, site, root);
            });
            inputs[root].gather = true;
            auto const results = run_all<std::string>(
                std::move(inputs), op_kind::gather, {}, use_threads);
            for (std::uint32_t site = 0; site != n; ++site)
            {
                HPX_TEST(!results[site].error);
                HPX_TEST_EQ(results[site].parts.size(),
                    site == root ? std::size_t(n) : std::size_t(0));
            }
            for (std::uint32_t i = 0; i != results[root].parts.size(); ++i)
            {
                HPX_TEST_EQ(results[root].parts[i], value_of(i));
            }
        }

        {
            std::vector<input<std::string>> inputs(n);
            for (std::uint32_t site = 0; site != n; ++site)
            {
                inputs[site].prog = engine::star_scatter(n, site, root);
                if (site == root)
                {
                    for (std::uint32_t i = 0; i != n; ++i)
                    {
                        inputs[site].slices.push_back(value_of(i));
                    }
                }
            }
            auto const results = run_all<std::string>(
                std::move(inputs), op_kind::scatter, {}, use_threads);
            for (std::uint32_t site = 0; site != n; ++site)
            {
                HPX_TEST(!results[site].error);
                HPX_TEST_EQ(results[site].value.value_or(""), value_of(site));
            }
        }

        {
            std::vector<input<std::string>> inputs(n);
            for (std::uint32_t site = 0; site != n; ++site)
            {
                inputs[site].prog = engine::all_pairs(n, site, true);
                inputs[site].gather = true;
                for (std::uint32_t i = 0; i != n; ++i)
                {
                    inputs[site].slices.push_back(value_of(site) + value_of(i));
                }
            }
            auto const results = run_all<std::string>(
                std::move(inputs), op_kind::all_to_all, {}, use_threads);
            for (std::uint32_t site = 0; site != n; ++site)
            {
                HPX_TEST(!results[site].error);
                HPX_TEST_EQ(results[site].parts.size(), std::size_t(n));
                for (std::uint32_t i = 0; i != results[site].parts.size(); ++i)
                {
                    HPX_TEST_EQ(
                        results[site].parts[i], value_of(i) + value_of(site));
                }
            }
        }

        {
            auto const results = run_all<std::string>(
                with_values(n,
                    [&](std::uint32_t site) {
                        return engine::kogge_stone_inclusive_scan(n, site);
                    }),
                op_kind::inclusive_scan, concat, use_threads);
            for (std::uint32_t site = 0; site != n; ++site)
            {
                HPX_TEST(!results[site].error);
                HPX_TEST_EQ(
                    results[site].value.value_or(""), join(0, site + 1));
            }
        }

        {
            auto const results = run_all<std::string>(
                with_values(n,
                    [&](std::uint32_t site) {
                        return engine::kogge_stone_exclusive_scan(n, site);
                    }),
                op_kind::exclusive_scan, concat, use_threads);
            for (std::uint32_t site = 1; site < n; ++site)
            {
                HPX_TEST(!results[site].error);
                HPX_TEST_EQ(results[site].value.value_or(""), join(0, site));
            }
        }

        {
            std::vector<input<engine::empty_payload>> inputs(n);
            for (std::uint32_t site = 0; site != n; ++site)
            {
                inputs[site].prog = engine::dissemination_barrier(n, site);
                inputs[site].value.emplace();
            }
            auto const results = run_all<engine::empty_payload>(
                std::move(inputs), op_kind::barrier, {}, use_threads);
            for (auto const& r : results)
            {
                HPX_TEST(!r.error);
            }
        }
    }

    // Values that can't be copied are moved into the messages. A vector claims
    // to be copyable, whatever its elements are.
    void test_move_only(std::uint32_t n, bool use_threads)
    {
        using value_type = std::vector<std::unique_ptr<std::uint32_t>>;
        std::uint32_t const root = n / 2;
        auto const make_value = [](std::uint32_t i) {
            value_type value;
            value.push_back(std::make_unique<std::uint32_t>(i));
            return value;
        };

        std::vector<input<value_type>> gather(n);
        std::vector<input<value_type>> scatter(n);
        for (std::uint32_t site = 0; site != n; ++site)
        {
            gather[site].prog = engine::star_gather(n, site, root);
            gather[site].value = make_value(site);
            gather[site].gather = site == root;
            scatter[site].prog = engine::star_scatter(n, site, root);
            scatter[root].slices.push_back(make_value(site));
        }

        auto const gathered = run_all<value_type>(
            std::move(gather), engine::op_kind::gather, {}, use_threads);
        auto const scattered = run_all<value_type>(
            std::move(scatter), engine::op_kind::scatter, {}, use_threads);
        HPX_TEST_EQ(gathered[root].parts.size(), std::size_t(n));
        for (std::uint32_t site = 0; site != n; ++site)
        {
            HPX_TEST(!gathered[site].error);
            HPX_TEST_EQ(*gathered[root].parts.at(site).at(0), site);
            HPX_TEST(!scattered[site].error);
            HPX_TEST_EQ(*scattered[site].value.value().at(0), site);
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // Operations on the same communicator overlap: each site starts them in an
    // order of its own, and all their messages are on their way together.
    void test_overlapping_generations()
    {
        constexpr std::uint32_t n = 5;
        constexpr std::uint32_t generations = 20;
        auto const comm = new_communicator();
        reducer<std::string> const concat = std::plus<std::string>();

        std::vector<std::vector<std::string>> results(
            n, std::vector<std::string>(generations));
        std::atomic<std::size_t> completed(0);
        std::vector<std::function<void()>> starts;
        for (std::uint32_t site = 0; site != n; ++site)
        {
            for (std::uint32_t g = 0; g != generations; ++g)
            {
                starts.push_back([&, site, g] {
                    input<std::string> in;
                    in.prog = engine::recursive_multiplying(n, site);
                    in.value = std::to_string(g) + value_of(site);
                    start<std::string>(
                        {comm, site, g + 1, engine::op_kind::all_reduce},
                        std::move(in), concat, false,
                        [&, site, g](outcome<std::string> r) {
                            HPX_TEST(!r.error);
                            results[site][g] = r.value.value_or("");
                            ++completed;
                        });
                });
            }
        }
        run_shuffled(std::move(starts), completed);

        for (std::uint32_t g = 0; g != generations; ++g)
        {
            std::string expected;
            for (std::uint32_t site = 0; site != n; ++site)
            {
                expected += std::to_string(g) + value_of(site);
            }
            for (std::uint32_t site = 0; site != n; ++site)
            {
                HPX_TEST_EQ(results[site][g], expected);
            }
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    template <typename F>
    void expect_error(hpx::error expected, F&& f)
    {
        try
        {
            f();
            HPX_TEST(false);
        }
        catch (hpx::exception const& e)
        {
            HPX_TEST_EQ(e.get_error(), expected);
        }
    }

    engine::msg_header header_for(engine::registry_key const& key)
    {
        engine::msg_header header{};
        header.comm = key.comm;
        header.generation = key.gen;
        header.dest_site = key.dest_site;
        header.kind = key.kind;
        header.sender = 1;
        return header;
    }

    bool is_finished(engine::registry_key const& key)
    {
        auto const res = engine::registry_acquire_entry(
            key, typeid(int), &engine::make_op_state<int>);
        return res.status == engine::acquire_status::finished;
    }

    // The error that starting an operation completes with, if it does so at once.
    template <typename T>
    std::exception_ptr start_error(engine::registry_key const& key)
    {
        std::exception_ptr error;
        input<T> in;
        in.prog = engine::recursive_multiplying(2, key.dest_site);
        in.value = T();
        start<T>(key, std::move(in), std::plus<T>(), true,
            [&](outcome<T> r) { error = r.error; });
        return error;
    }

    template <typename T>
    void expect_start_error(
        hpx::error expected, engine::registry_key const& key)
    {
        auto const error = start_error<T>(key);
        HPX_TEST(error);
        if (error)
        {
            expect_error(expected, [&] { std::rethrow_exception(error); });
        }
    }

    // A generation stays finished, however many finish after it and in whatever
    // order. Late messages leave nothing behind.
    void test_finished_generations()
    {
        constexpr std::uint64_t count = 10000;
        auto const comm = new_communicator();
        auto const key = [&](std::uint64_t g) {
            return engine::registry_key{
                comm, 0, g, engine::op_kind::all_reduce};
        };

        std::vector<std::uint64_t> order(count);
        std::iota(order.begin(), order.end(), std::uint64_t(1));
        std::shuffle(order.begin(), order.end(), gen);
        for (std::uint64_t const g : order)
        {
            auto const res = engine::registry_acquire_entry(
                key(g), typeid(int), &engine::make_op_state<int>);
            HPX_TEST(res.status == engine::acquire_status::ok);
            engine::registry_finish_entry(key(g), *res.entry);
        }

        for (std::uint64_t g = 1; g <= count; ++g)
        {
            HPX_TEST(is_finished(key(g)));
        }

        auto header = header_for(key(1));
        engine::deliver<int>(
            header, engine::message_payload<int>::from_owned(42));
        header.flags = engine::msg_flags::error;
        engine::registry_deliver_error(header, "late");
        HPX_TEST(is_finished(key(1)));
        expect_start_error<int>(hpx::error::invalid_status, key(1));

        // the ones around them are not affected
        HPX_TEST(!is_finished(key(0)));
        HPX_TEST(!is_finished(key(count + 1)));

        // a canceled operation drops what has arrived for it
        engine::deliver<int>(header_for(key(count + 2)),
            engine::message_payload<int>::from_owned(42));
        engine::registry_cancel_entry(key(count + 2));
        HPX_TEST(is_finished(key(count + 2)));
    }

    ///////////////////////////////////////////////////////////////////////////
    // Combining the values of the first two sites throws. Only some sites do
    // that, but all of them fail, and none waits forever.
    void test_throwing_reducer(std::uint32_t n, bool use_threads)
    {
        std::atomic<std::uint32_t> thrown(0);
        reducer<std::string> const op = [&](std::string const& lhs,
                                            std::string const& rhs) {
            if (lhs == value_of(0) && rhs.starts_with(value_of(1)))
            {
                ++thrown;
                throw std::runtime_error("reducer failed");
            }
            return lhs + rhs;
        };
        auto const results = run_all<std::string>(
            with_values(n,
                [&](std::uint32_t site) {
                    return engine::recursive_multiplying(n, site);
                }),
            engine::op_kind::all_reduce, op, use_threads);
        HPX_TEST(thrown != 0 && thrown < n);
        for (auto const& r : results)
        {
            HPX_TEST(r.error);
            HPX_TEST(engine::extract_error_message(r.error).find(
                         "reducer failed") != std::string::npos);
        }
    }

    // The first one of two sites, the other one doesn't start its operation.
    hpx::future<int> start_waiting(engine::registry_key const& key)
    {
        auto p = std::make_shared<hpx::promise<int>>();
        auto f = p->get_future();
        input<int> in;
        in.prog = engine::recursive_multiplying(2, key.dest_site);
        in.value = 1;
        start<int>(
            key, std::move(in), std::plus<int>(), true, [p](outcome<int> r) {
                if (r.error)
                {
                    p->set_exception(r.error);
                }
                else
                {
                    p->set_value(*r.value);
                }
            });
        return f;
    }

    // An error that arrives before the operation has started is kept.
    void test_early_error()
    {
        engine::registry_key const key{
            new_communicator(), 0, 1, engine::op_kind::all_reduce};
        auto header = header_for(key);
        header.flags = engine::msg_flags::error;
        engine::registry_deliver_error(header, "early error");

        auto f = start_waiting(key);
        f.wait();
        HPX_TEST_EQ(engine::extract_error_message(f.get_exception_ptr()),
            std::string("early error"));
    }

    void expect_error_soon(hpx::error expected, hpx::future<int> f)
    {
        HPX_TEST(
            f.wait_for(std::chrono::seconds(30)) == hpx::future_status::ready);
        if (f.is_ready())
        {
            expect_error(expected, [&] { f.get(); });
        }
    }

    // Two sites start different operations for the same generation. Both fail,
    // whichever of them is first.
    void test_mismatch()
    {
        auto const kind = engine::op_kind::all_reduce;
        auto const bad = hpx::error::bad_parameter;

        // the message arrives after this site has started
        auto comm = new_communicator();
        auto f0 = start_waiting({comm, 0, 1, kind});
        engine::deliver<double>(header_for({comm, 0, 1, kind}),
            engine::message_payload<double>::from_owned(1.0));
        expect_error_soon(bad, std::move(f0));

        // the message arrives first
        comm = new_communicator();
        f0 = start_waiting({comm, 1, 1, kind});
        engine::deliver<int>(header_for({comm, 0, 1, kind}),
            engine::message_payload<int>::from_owned(1));
        expect_start_error<double>(bad, {comm, 0, 1, kind});
        HPX_TEST(is_finished({comm, 0, 1, kind}));
        expect_error_soon(bad, std::move(f0));

        // The root of a gather sends nothing, but has to tell the other site.
        // The type is the same, only the kind differs.
        for (bool const root_first : {true, false})
        {
            comm = new_communicator();
            hpx::promise<int> p;
            auto root = p.get_future();
            auto const start_root = [&] {
                input<int> in;
                in.prog = engine::star_gather(2, 1, 1);
                in.value = 1;
                start<int>({comm, 1, 1, engine::op_kind::gather}, std::move(in),
                    {}, true, [&p](outcome<int> r) {
                        if (r.error)
                        {
                            p.set_exception(r.error);
                        }
                        else
                        {
                            p.set_value(0);
                        }
                    });
            };
            if (root_first)
            {
                start_root();
            }
            f0 = start_waiting({comm, 0, 1, kind});
            if (!root_first)
            {
                // let the message arrive first
                hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
                start_root();
            }
            expect_error_soon(bad, std::move(f0));
            expect_error_soon(bad, std::move(root));
        }

        // An error that another kind of operation has sent shows the mismatch
        // as well, before and after the start.
        for (std::uint64_t const g : {1, 2})
        {
            comm = new_communicator();
            auto header = header_for({comm, 0, g, engine::op_kind::barrier});
            header.flags = engine::msg_flags::error;
            if (g == 1)
            {
                engine::registry_deliver_error(header, "another error");
            }
            f0 = start_waiting({comm, 0, g, kind});
            if (g == 2)
            {
                engine::registry_deliver_error(header, "another error");
            }
            expect_error_soon(bad, std::move(f0));
        }
    }

    // The sites use different roots, so some wait for messages that nobody
    // sends. The one that gets an unexpected message tells all others.
    void test_different_roots(bool use_threads)
    {
        for (auto const& roots : {std::vector<std::uint32_t>{1, 2, 2},
                 std::vector<std::uint32_t>{2, 1, 1}})
        {
            std::vector<input<int>> inputs(3);
            for (std::uint32_t site = 0; site != 3; ++site)
            {
                inputs[site].prog =
                    engine::binomial_broadcast(3, site, roots[site]);
                if (site == roots[site])
                {
                    inputs[site].value = 1;
                }
            }
            auto const results = run_all<int>(
                std::move(inputs), engine::op_kind::broadcast, {}, use_threads);

            // a site may have finished before it is told
            int failed = 0;
            for (auto const& r : results)
            {
                if (r.error)
                {
                    ++failed;
                    expect_error(hpx::error::bad_parameter,
                        [&] { std::rethrow_exception(r.error); });
                }
            }
            HPX_TEST(failed != 0);
        }
    }

    // The operation waits for a message of this round, but from another site.
    void test_unexpected_sender()
    {
        engine::registry_key const key{
            new_communicator(), 0, 1, engine::op_kind::all_reduce};
        auto f = start_waiting(key);
        auto header = header_for(key);
        header.sender = 0;
        engine::deliver<int>(
            header, engine::message_payload<int>::from_owned(1));
        expect_error_soon(hpx::error::bad_parameter, std::move(f));
    }

    // Errors that arrive before the start: the first one decides.
    void test_first_error_decides()
    {
        engine::registry_key const key{
            new_communicator(), 0, 1, engine::op_kind::all_reduce};
        engine::deliver<int>(
            header_for(key), engine::message_payload<int>::from_owned(1));
        auto header = header_for(key);
        header.flags = engine::msg_flags::error;
        engine::registry_deliver_error(header, "first");
        engine::registry_deliver_error(header, "second");

        auto f = start_waiting(key);
        f.wait();
        HPX_TEST_EQ(engine::extract_error_message(f.get_exception_ptr()),
            std::string("first"));
    }

    // The second start of an operation fails, the first one is not affected.
    void test_duplicate_start()
    {
        engine::registry_key const key{
            new_communicator(), 0, 1, engine::op_kind::all_reduce};
        auto f = start_waiting(key);
        expect_start_error<int>(hpx::error::invalid_status, key);
        expect_start_error<double>(hpx::error::invalid_status, key);

        engine::deliver<int>(
            header_for(key), engine::message_payload<int>::from_owned(41));
        HPX_TEST_EQ(f.get(), 42);
    }

    // A site that is told about a lost locality reports that error as well.
    void test_told_about_lost_locality()
    {
        engine::registry_key const key{
            new_communicator(), 0, 1, engine::op_kind::all_reduce};
        auto f = start_waiting(key);
        auto header = header_for(key);
        header.flags = engine::msg_flags::locality_lost;
        engine::registry_deliver_error(header, "locality 1 was lost");
        expect_error(hpx::error::locality_was_disconnected, [&] { f.get(); });
    }

    // Counts its copies. It has no move operations, so moving copies it as well.
    struct copied
    {
        copied() = default;
        copied(copied const&)
        {
            ++copies;
        }
        copied& operator=(copied const&)
        {
            ++copies;
            return *this;
        }

        template <typename Archive>
        void serialize(Archive&, unsigned)
        {
        }

        static inline std::atomic<int> copies{0};
    };

    // Messages that wait in the mailbox are not copied when others arrive: that
    // would run user code while the mailbox is locked.
    void test_payloads_stay_in_place()
    {
        engine::registry_key const key{
            new_communicator(), 0, 1, engine::op_kind::all_reduce};
        auto header = header_for(key);
        int per_message = 0;
        for (std::uint32_t i = 0; i != 64; ++i)
        {
            header.sender = i + 1;
            auto payload =
                engine::message_payload<copied>::from_owned(copied{});
            copied::copies = 0;
            engine::deliver<copied>(header, std::move(payload));
            if (i == 0)
            {
                per_message = copied::copies;
            }
            HPX_TEST_EQ(copied::copies.load(), per_message);
        }
        engine::registry_cancel_entry(key);
    }

    ///////////////////////////////////////////////////////////////////////////
    void test_lost_locality()
    {
        // These localities don't exist, the loss is only announced here.
        constexpr std::uint32_t lost = 1000;
        constexpr std::uint32_t alive = 1001;
        auto const kind = engine::op_kind::all_reduce;
        auto const comm = new_communicator();
        auto const other = new_communicator();

        auto watch = engine::registry_watch_localities(comm, 0, {alive, lost});
        expect_error(hpx::error::invalid_status, [&] {
            (void) engine::registry_watch_localities(comm, 0, {alive});
        });
        auto const watch_other =
            engine::registry_watch_localities(other, 0, {alive});

        std::vector<hpx::future<int>> running;
        for (std::uint64_t g = 1; g != 4; ++g)
        {
            running.push_back(start_waiting({comm, 0, g, kind}));
        }
        auto unaffected = start_waiting({other, 0, 1, kind});

        engine::registry_locality_lost(lost);
        for (auto& f : running)
        {
            HPX_TEST(f.wait_for(std::chrono::seconds(30)) ==
                hpx::future_status::ready);
            expect_error(
                hpx::error::locality_was_disconnected, [&] { f.get(); });
        }

        // Later operations fail right away, and tell a site that has not seen
        // the loss.
        auto told = start_waiting({comm, 1, 4, kind});
        (void) start_error<int>({comm, 0, 4, kind});
        expect_error_soon(
            hpx::error::locality_was_disconnected, std::move(told));

        // a late message does no harm
        engine::deliver<int>(header_for({comm, 0, 5, kind}),
            engine::message_payload<int>::from_owned(1));
        expect_start_error<int>(
            hpx::error::locality_was_disconnected, {comm, 0, 5, kind});

        // a communicator without the lost locality still works
        HPX_TEST(!unaffected.is_ready());
        engine::deliver<int>(header_for({other, 0, 1, kind}),
            engine::message_payload<int>::from_owned(41));
        HPX_TEST_EQ(unaffected.get(), 42);

        // the registry forgets the site together with the last handle
        auto copy = watch;
        watch.reset();
        expect_start_error<int>(
            hpx::error::locality_was_disconnected, {comm, 0, 5, kind});
        copy.reset();
        HPX_TEST(!start_error<int>({comm, 0, 5, kind}));
        engine::registry_cancel_entry({comm, 0, 5, kind});
    }

    // The locality is lost while the operations of all sites start, exchange
    // messages, and complete. None may wait forever.
    void test_lost_locality_race()
    {
        constexpr std::uint32_t n = 4;
        constexpr std::uint64_t generations = 4;
        constexpr std::uint32_t rounds = 34;    // twice at each point
        std::atomic<int> succeeded(0);
        std::atomic<int> failed(0);

        for (std::uint32_t round = 0; round != rounds; ++round)
        {
            std::uint32_t const lost = 2000 + round;
            auto const comm = new_communicator();
            std::vector<std::shared_ptr<void const>> watches;
            for (std::uint32_t site = 0; site != n; ++site)
            {
                watches.push_back(
                    engine::registry_watch_localities(comm, site, {lost}));
            }

            std::vector<hpx::promise<void>> promises(n * generations);
            std::vector<hpx::future<void>> ready;
            for (auto& p : promises)
            {
                ready.push_back(p.get_future());
            }
            std::size_t const loss_at = round % (promises.size() + 1);
            for (std::size_t i = 0; i <= promises.size(); ++i)
            {
                if (i == loss_at)
                {
                    hpx::post([lost] { engine::registry_locality_lost(lost); });
                }
                if (i == promises.size())
                {
                    break;
                }
                hpx::post([&, i] {
                    auto const site = static_cast<std::uint32_t>(i % n);
                    input<int> in;
                    in.prog = engine::recursive_multiplying(n, site);
                    in.value = 1;
                    start<int>(
                        {comm, site, i / n + 1, engine::op_kind::all_reduce},
                        std::move(in), std::plus<int>(), true,
                        [&, i](outcome<int> r) {
                            if (r.error)
                            {
                                expect_error(
                                    hpx::error::locality_was_disconnected,
                                    [&] { std::rethrow_exception(r.error); });
                                ++failed;
                            }
                            else
                            {
                                HPX_TEST_EQ(*r.value, static_cast<int>(n));
                                ++succeeded;
                            }
                            promises[i].set_value();
                        });
                });
            }
            hpx::wait_all(ready);
        }
        std::cout << "loss race: " << succeeded << " succeeded, " << failed
                  << " failed" << std::endl;
        HPX_TEST_EQ(
            succeeded + failed, static_cast<int>(rounds * n * generations));
        HPX_TEST(failed != 0);
    }

    // Messages can still arrive while the runtime stops, after the registry was
    // cleared.
    void deliver_after_exit()
    {
        engine::registry_key const key{
            {424242, 0}, 0, 3, engine::op_kind::all_reduce};
        engine::deliver<int>(
            header_for(key), engine::message_payload<int>::from_owned(1));
        engine::registry_cancel_entry(key);

        engine::registry_key const key2{
            {424242, 0}, 0, 4, engine::op_kind::all_reduce};
        engine::deliver<double>(
            header_for(key2), engine::message_payload<double>::from_owned(1.0));
    }

    // Every run of the runtime uses the same ids, and must not see what the one
    // before has left behind.
    void test_restart()
    {
        // new_communicator never returns this one
        engine::comm_key const comm{424242, 0};
        auto const kind = engine::op_kind::all_reduce;

        // fails if the site is still watched, the old handle has no effect
        static std::shared_ptr<void const> watch;
        watch = engine::registry_watch_localities(comm, 0, {1000});
        expect_error(hpx::error::invalid_status,
            [&] { (void) engine::registry_watch_localities(comm, 0, {1000}); });

        // a generation that has finished
        HPX_TEST(!is_finished({comm, 0, 1, kind}));
        engine::registry_cancel_entry({comm, 0, 1, kind});

        // an operation that never completes
        HPX_TEST(!start_error<int>({comm, 0, 2, kind}));

        HPX_TEST(!is_finished({comm, 0, 3, kind}));
        // this one would find the message of another type
        HPX_TEST(!start_error<int>({comm, 0, 4, kind}));
        hpx::register_on_exit(&deliver_after_exit);
    }

    // Both kinds of payloads look the same to the receiver.
    void test_payload_serialization()
    {
        using payload = engine::message_payload<std::vector<std::string>>;
        std::vector<std::string> const data{"a", "", "bcd"};

        for (bool const shared : {false, true})
        {
            payload const sent = shared ?
                payload::from_shared(
                    std::make_shared<std::vector<std::string> const>(data)) :
                payload::from_copy(data);
            std::vector<char> buffer;
            {
                hpx::serialization::output_archive out(buffer);
                out << sent;
            }
            payload received;
            hpx::serialization::input_archive in(buffer);
            in >> received;
            HPX_TEST(received.is_owned());
            HPX_TEST(received.take() == data);
            HPX_TEST(!received.has_value());
        }
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
    {
        seed = vm["seed"].as<unsigned int>();
    }
    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    for (std::uint32_t const n : {1u, 2u, 3u, 4u, 5u, 8u, 13u, 20u})
    {
        test_schedules(n, false);
        test_schedules(n, true);
        test_move_only(n, false);
        test_move_only(n, true);
    }
    test_overlapping_generations();
    test_finished_generations();
    test_throwing_reducer(7, false);
    test_throwing_reducer(7, true);
    test_early_error();
    test_mismatch();
    test_different_roots(false);
    test_different_roots(true);
    test_unexpected_sender();
    test_first_error_decides();
    test_duplicate_start();
    test_lost_locality();
    test_lost_locality_race();
    test_told_about_lost_locality();
    test_payloads_stay_in_place();
    test_payload_serialization();

    test_restart();

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc("Usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()("seed,s", value<unsigned int>(),
        "the random number generator seed to use for this run");

    hpx::init_params init_args;
    init_args.desc_cmdline = desc;

    for (int i = 0; i != 3; ++i)
    {
        HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    }
    return hpx::util::report_errors();
}

#endif
