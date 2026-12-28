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
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/testing.hpp>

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
        auto const state = engine::acquire_op_state<T>(key);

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
        if (op)
        {
            cfg.reducer = [op](std::optional<T>& acc,
                              engine::message_payload<T>&& incoming,
                              bool incoming_on_left) {
                T const other = incoming.take();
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
        HPX_TEST(state->start(std::move(cfg)));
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
            auto const state = engine::acquire_op_state<int>(key(g));
            engine::registry_finish_entry(key(g), *state);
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
        expect_error(hpx::error::invalid_status,
            [&] { (void) engine::acquire_op_state<int>(key(1)); });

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

    void test_type_mismatch()
    {
        auto const comm = new_communicator();
        engine::registry_key const key{comm, 0, 1, engine::op_kind::all_reduce};
        auto f = start_waiting(key);
        expect_error(hpx::error::bad_parameter,
            [&] { (void) engine::acquire_op_state<double>(key); });
        f.wait();
        HPX_TEST(f.has_exception());

        // the same, the other type arrives in a message
        engine::registry_key const key2{
            comm, 0, 2, engine::op_kind::all_reduce};
        f = start_waiting(key2);
        engine::deliver<double>(
            header_for(key2), engine::message_payload<double>::from_owned(1.0));
        f.wait();
        HPX_TEST(f.has_exception());
    }

    // The second start of an operation fails, the first one is not affected.
    void test_duplicate_start()
    {
        engine::registry_key const key{
            new_communicator(), 0, 1, engine::op_kind::all_reduce};
        auto f = start_waiting(key);
        auto const state = engine::acquire_op_state<int>(key);

        std::exception_ptr error;
        engine::op_state<int>::start_config cfg;
        cfg.completion = [&](engine::op_state<int>*, std::exception_ptr ep) {
            error = std::move(ep);
        };
        HPX_TEST(!state->start(std::move(cfg)));
        expect_error(
            hpx::error::invalid_status, [&] { std::rethrow_exception(error); });

        engine::deliver<int>(
            header_for(key), engine::message_payload<int>::from_owned(41));
        HPX_TEST_EQ(f.get(), 42);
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

        // later operations fail right away, late messages are dropped
        expect_error(hpx::error::locality_was_disconnected,
            [&] { (void) engine::acquire_op_state<int>({comm, 0, 5, kind}); });
        engine::deliver<int>(header_for({comm, 0, 5, kind}),
            engine::message_payload<int>::from_owned(1));
        expect_error(hpx::error::locality_was_disconnected,
            [&] { (void) engine::acquire_op_state<int>({comm, 0, 5, kind}); });

        // a communicator without the lost locality still works
        HPX_TEST(!unaffected.is_ready());
        engine::deliver<int>(header_for({other, 0, 1, kind}),
            engine::message_payload<int>::from_owned(41));
        HPX_TEST_EQ(unaffected.get(), 42);

        // the registry forgets the site together with the last handle
        auto copy = watch;
        watch.reset();
        expect_error(hpx::error::locality_was_disconnected,
            [&] { (void) engine::acquire_op_state<int>({comm, 0, 5, kind}); });
        copy.reset();
        HPX_TEST(engine::acquire_op_state<int>({comm, 0, 5, kind}) != nullptr);
        engine::registry_cancel_entry({comm, 0, 5, kind});
    }

    // Both kinds of payloads look the same to the receiver.
    void test_payload_serialization()
    {
        using payload = engine::message_payload<std::vector<std::string>>;
        std::vector<std::string> const data{"a", "", "bcd"};

        for (auto const& sent : {payload::from_copy(data),
                 payload::from_shared(
                     std::make_shared<std::vector<std::string> const>(data))})
        {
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
    }
    test_overlapping_generations();
    test_finished_generations();
    test_throwing_reducer(7, false);
    test_throwing_reducer(7, true);
    test_early_error();
    test_type_mismatch();
    test_duplicate_start();
    test_lost_locality();
    test_payload_serialization();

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

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}

#endif
