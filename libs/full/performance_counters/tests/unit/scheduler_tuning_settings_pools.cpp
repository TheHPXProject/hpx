//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Pools whose schedulers have different tunable settings: every setting of any
// of them is a performance counter /scheduler/tuning/setting/<name>, which is
// discovered for the pools that have the setting only, and which can't be
// created for the others. The default pool uses the local-priority-tuned-fifo
// scheduler, the pool "extra" a scheduler with one setting of its own and one
// that the default pool's scheduler has as well.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/performance_counters.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_pools.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread_pools/scheduled_thread_pool_impl.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace policies = hpx::threads::policies;

// the local priority queue scheduler, with settings for the counters only
class extra_settings_scheduler final
  : public policies::local_priority_queue_scheduler<>
{
public:
    using base_type = policies::local_priority_queue_scheduler<>;

    explicit extra_settings_scheduler(init_parameter_type const& init)
      : base_type(init)
      , parameters_(init.num_queues_)
    {
        // shared with the scheduler of the default pool
        parameters_.add(
            "hpx.min_idle_backoff_time", 0.0f, 1000.0f, true, 11.0f);
        // this scheduler's only
        parameters_.add("hpx.test.extra_setting", 0u, 100u, false, 7u);
    }

    [[nodiscard]] policies::scheduler_tuning_parameters const*
    find_tuning_parameters() const noexcept override
    {
        return &parameters_;
    }

private:
    policies::scheduler_tuning_parameters parameters_;
};

std::string counter_name(std::string const& instance, std::string const& name)
{
    return "/scheduler{locality#0/" + instance + "}/tuning/" + name;
}

std::int64_t query(std::string const& instance, std::string const& name)
{
    hpx::performance_counters::performance_counter const counter(
        counter_name(instance, name));
    return counter.get_value<std::int64_t>(hpx::launch::sync);
}

bool query_throws(std::string const& instance, std::string const& name)
{
    try
    {
        query(instance, name);
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);
        return true;
    }
    return false;
}

// the instances the counter of the given name is discovered for
std::vector<std::string> discover(std::string const& name)
{
    std::vector<hpx::performance_counters::counter_info> infos;
    hpx::performance_counters::discover_counter_type(
        "/scheduler/tuning/" + name, infos,
        hpx::performance_counters::discover_counters_mode::full);

    std::vector<std::string> discovered;
    for (auto const& info : infos)
    {
        discovered.push_back(info.fullname_);
    }
    std::ranges::sort(discovered);
    return discovered;
}

// the counter of the given name is discovered for the given pools only
void check_discovered(
    std::string const& name, std::vector<std::string> const& pools)
{
    std::vector<std::string> expected;
    for (auto const& pool : pools)
    {
        expected.push_back(counter_name("pool#" + pool, name));
        expected.push_back(
            counter_name("pool#" + pool + "/worker-thread#*", name));
    }
    std::ranges::sort(expected);

    std::vector<std::string> const discovered = discover(name);
    HPX_TEST(discovered == expected);
    if (discovered != expected)
    {
        for (auto const& n : discovered)
            std::cerr << "discovered: " << n << "\n";
        for (auto const& n : expected)
            std::cerr << "expected: " << n << "\n";
    }
}

int hpx_main()
{
    // the setting of the pool "extra" only
    std::string const extra = "setting/test-extra-setting";
    check_discovered(extra, {"extra"});
    HPX_TEST_EQ(query("pool#extra", extra), 7);
    HPX_TEST_EQ(query("pool#extra/worker-thread#0", extra), 7);
    HPX_TEST(query_throws("pool#default", extra));
    HPX_TEST(query_throws("pool#default/worker-thread#0", extra));
    HPX_TEST(query_throws("worker-thread#0", extra));
    HPX_TEST(query_throws("total", extra));

    // a setting of both pools, with the value of each
    std::string const shared = "setting/min-idle-backoff-time";
    check_discovered(shared, {"default", "extra"});
    HPX_TEST_EQ(query("pool#default", shared), 37);
    HPX_TEST_EQ(query("pool#extra", shared), 11);

    // a setting of the default pool only
    std::string const own = "setting/scheduler-policy-wake-target-only";
    check_discovered(own, {"default"});
    HPX_TEST_EQ(query("pool#default", own), 1);
    HPX_TEST(query_throws("pool#extra", own));
    HPX_TEST(query_throws("pool#extra/worker-thread#0", own));

    // the counters (not the settings) exist for the pool that counts only
    std::vector<std::string> const counted = discover("created-small");
    HPX_TEST(std::ranges::none_of(counted, [](std::string const& n) {
        return n.find("pool#extra") != std::string::npos;
    }));
    HPX_TEST(query_throws("pool#extra", "created-small"));

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::init_params init_args;
    init_args.cfg = {
        "hpx.force_min_os_threads!=2", "hpx.min_idle_backoff_time!=37"};
    init_args.rp_callback = [](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const&) {
        rp.create_thread_pool("default",
            hpx::resource::scheduling_policy::local_priority_tuned_fifo);

        rp.create_thread_pool("extra",
            [](hpx::threads::thread_pool_init_parameters init,
                policies::thread_queue_init_parameters const& queue_init)
                -> std::unique_ptr<hpx::threads::thread_pool_base> {
                extra_settings_scheduler::init_parameter_type const
                    scheduler_init(init.num_threads_, init.affinity_data_,
                        init.num_threads_, queue_init, "extra_settings");
                auto scheduler =
                    std::make_unique<extra_settings_scheduler>(scheduler_init);
                scheduler->set_scheduler_mode(init.mode_,
                    hpx::resource::get_partitioner().get_pool_pus_mask(
                        init.name_));
                return std::make_unique<hpx::threads::detail::
                        scheduled_thread_pool<extra_settings_scheduler>>(
                    HPX_MOVE(scheduler), init);
            });
        rp.add_resource(rp.numa_domains()[0].cores()[0].pus()[0], "extra");
    };

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
#endif
