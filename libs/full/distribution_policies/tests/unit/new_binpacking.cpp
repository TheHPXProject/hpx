//  Copyright (c) 2015 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/distribution_policies.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
struct test_server : hpx::components::component_base<test_server>
{
    hpx::id_type call() const
    {
        return hpx::find_here();
    }

    HPX_DEFINE_COMPONENT_ACTION(test_server, call)
};

typedef hpx::components::component<test_server> server_type;
HPX_REGISTER_COMPONENT(server_type, test_server)

typedef test_server::call_action call_action;
HPX_REGISTER_ACTION(call_action)

// Keep each indexed case's instance counts independent of the other tests.
template <bool MultipleLocalities>
struct indexed_server
  : hpx::components::component_base<indexed_server<MultipleLocalities>>
{
    explicit indexed_server(std::size_t index)
      : index_(index)
    {
    }

    std::size_t get_index() const
    {
        return index_;
    }

    HPX_DEFINE_COMPONENT_ACTION(indexed_server, get_index)

private:
    std::size_t index_;
};

using single_indexed_server = hpx::components::component<indexed_server<false>>;
HPX_REGISTER_COMPONENT(single_indexed_server)

using multiple_indexed_server =
    hpx::components::component<indexed_server<true>>;
HPX_REGISTER_COMPONENT(multiple_indexed_server)

using single_get_index_action = indexed_server<false>::get_index_action;
HPX_REGISTER_ACTION(single_get_index_action)

using multiple_get_index_action = indexed_server<true>::get_index_action;
HPX_REGISTER_ACTION(multiple_get_index_action)

struct test_client : hpx::components::client_base<test_client, test_server>
{
    typedef hpx::components::client_base<test_client, test_server> base_type;

    test_client(hpx::future<hpx::id_type>&& id)
      : base_type(std::move(id))
    {
    }
    test_client(hpx::id_type&& id)
      : base_type(std::move(id))
    {
    }

    hpx::id_type call()
    {
        return hpx::async<call_action>(this->get_id()).get();
    }
};

///////////////////////////////////////////////////////////////////////////////
std::vector<hpx::id_type> test_binpacking_multiple()
{
    std::vector<hpx::id_type> keep_alive;

    // create an increasing number of instances on all available localities
    std::vector<std::vector<hpx::id_type>> targets;

    std::vector<hpx::id_type> localities = hpx::find_all_localities();

    for (std::size_t i = 0; i != localities.size(); ++i)
    {
        hpx::id_type const& loc = localities[i];

        targets.push_back(hpx::new_<test_server[]>(loc, i + 1).get());
        for (hpx::id_type const& id : targets.back())
        {
            HPX_TEST_EQ(hpx::async<call_action>(id).get(), loc);
            keep_alive.push_back(id);
        }
    }

    std::string counter_name(hpx::components::default_binpacking_counter_name);
    counter_name += "test_server";

    std::uint64_t count = 0;
    for (std::size_t i = 0; i != localities.size(); ++i)
    {
        hpx::performance_counters::performance_counter instances(
            counter_name, localities[i]);

        std::uint64_t c = instances.get_value<std::uint64_t>(hpx::launch::sync);
        count += c;
        HPX_TEST_EQ(c, i + 1);
    }

    HPX_TEST_EQ(count, keep_alive.size());

    // now use bin-packing policy to fill up the number of instances
    std::vector<hpx::id_type> filled_targets =
        hpx::new_<test_server[]>(hpx::binpacked(localities), count).get();

    // now, all localities should have the same number of instances
    std::uint64_t new_count = 0;
    for (std::size_t i = 0; i != localities.size(); ++i)
    {
        hpx::performance_counters::performance_counter instances(
            counter_name, localities[i]);

        std::uint64_t c = instances.get_value<std::uint64_t>(hpx::launch::sync);
        new_count += c;
        HPX_TEST_EQ(c, localities.size() + 1);
    }

    HPX_TEST_EQ(2 * count, new_count);

    for (hpx::id_type const& id : filled_targets)
        keep_alive.push_back(id);

    return keep_alive;
}

///////////////////////////////////////////////////////////////////////////////
void test_binpacking_single()
{
    // create an increasing number of instances on all available localities
    std::vector<std::vector<hpx::id_type>> targets;

    std::vector<hpx::id_type> localities = hpx::find_all_localities();
    for (std::size_t i = 0; i != localities.size(); ++i)
    {
        hpx::id_type const& loc = localities[i];

        targets.push_back(hpx::new_<test_server[]>(loc, i + 1).get());
        for (hpx::id_type const& id : targets.back())
        {
            HPX_TEST_EQ(hpx::async<call_action>(id).get(), loc);
        }
    }

    std::string counter_name(hpx::components::default_binpacking_counter_name);
    counter_name += "test_server";

    hpx::performance_counters::performance_counter instances(
        counter_name, localities[0]);
    std::uint64_t before =
        instances.get_value<std::uint64_t>(hpx::launch::sync);

    // now use bin-packing policy to create one more instance
    hpx::id_type filled_target =
        hpx::new_<test_server>(hpx::binpacked(localities)).get();
    (void) filled_target;

    // now, the first locality should have one more instance
    std::uint64_t after = instances.get_value<std::uint64_t>(hpx::launch::sync);

    HPX_TEST_EQ(before + 1, after);

    if (localities.size() > 1)
    {
        // Make the second locality two instances heavier than the first.
        auto const extra_targets =
            hpx::new_<test_server[]>(localities[1], 2).get();

        auto const bulk_targets =
            hpx::new_<test_server[]>(hpx::binpacked(localities), 1).get();
        HPX_TEST_EQ(bulk_targets.size(), std::size_t{1});
    }
}

template <bool MultipleLocalities>
void test_binpacking_with_count(std::vector<hpx::id_type> const& localities)
{
    auto const policy = hpx::binpacked(localities);
    std::size_t const count = 2 * localities.size();
    using server = indexed_server<MultipleLocalities>;
    using get_index_action = typename server::get_index_action;
    auto const results = policy.bulk_create<true, server>(count).get();

    std::size_t index = 0;
    for (auto const& [locality, ids] : results)
    {
        HPX_TEST_EQ(ids.size(), std::size_t{2});
        for (auto const& id : ids)
        {
            HPX_TEST_EQ(hpx::async<get_index_action>(id).get(), index);
            ++index;
        }
    }
    HPX_TEST_EQ(index, count);
}

void test_binpacking_empty_counter()
{
    auto const localities = hpx::find_all_localities();
    if (localities.size() < 2)
        return;

    try
    {
        hpx::new_<test_server>(hpx::binpacked(localities, "")).get();
        HPX_TEST(false);
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST(e.get_error() == hpx::error::bad_parameter);
    }
}

struct lifetime_test_policy : hpx::binpacking_distribution_policy
{
    using base_type = hpx::binpacking_distribution_policy;
    using weak_localities = std::weak_ptr<std::vector<hpx::id_type> const>;

    lifetime_test_policy(
        std::vector<hpx::id_type> const& localities, weak_localities& owner)
      : base_type(localities, hpx::components::default_binpacking_counter_name)
    {
        owner = localities_;
    }

    using base_type::bulk_create_from_counters;
    using base_type::create_from_counters;
};

void test_binpacking_async_lifetime()
{
    auto localities = hpx::find_all_localities();
    if (localities.size() < 2)
        return;
    localities.resize(2);

    lifetime_test_policy::weak_localities owner;
    hpx::promise<std::vector<std::uint64_t>> single_counts;
    auto single =
        lifetime_test_policy(localities, owner)
            .create_from_counters<test_server>(single_counts.get_future());

    // The temporary is gone, but its locality list must survive the wait.
    HPX_TEST(!owner.expired());
    HPX_TEST(!single.is_ready());
    single_counts.set_value(std::vector<std::uint64_t>{1, 0});
    HPX_TEST_EQ(hpx::async<call_action>(single.get()).get(), localities[1]);

    hpx::promise<std::vector<std::uint64_t>> bulk_counts;
    auto bulk = lifetime_test_policy(localities, owner)
                    .bulk_create_from_counters<false, test_server>(
                        bulk_counts.get_future(), 2);

    HPX_TEST(!owner.expired());
    HPX_TEST(!bulk.is_ready());
    bulk_counts.set_value(std::vector<std::uint64_t>{0, 0});
    auto const created = bulk.get();
    HPX_TEST_EQ(created.size(), localities.size());
    for (auto const& [locality, ids] : created)
    {
        HPX_TEST_EQ(ids.size(), std::size_t{1});
        for (auto const& id : ids)
        {
            HPX_TEST_EQ(hpx::async<call_action>(id).get(), locality);
        }
    }
}

void test_binpacking_serialization()
{
    auto const localities = hpx::find_all_localities();
    std::vector<char> buffer;
    {
        hpx::serialization::output_archive out(buffer);
        out << hpx::binpacked(localities, "/test/counter");
        out << hpx::binpacked;
    }

    hpx::serialization::input_archive in(buffer);
    hpx::binpacking_distribution_policy restored;
    in >> restored;
    HPX_TEST_EQ(restored.get_num_localities(), localities.size());
    HPX_TEST_EQ(restored.get_counter_name(), "/test/counter");
    in >> restored;
    HPX_TEST_EQ(restored.get_num_localities(), std::size_t{0});
    HPX_TEST_EQ(restored.get_counter_name(),
        hpx::components::default_binpacking_counter_name);
}

int main()
{
    test_binpacking_empty_counter();

    auto const localities = hpx::find_all_localities();
    test_binpacking_with_count<false>({localities.front()});
    if (localities.size() > 1)
        test_binpacking_with_count<true>(localities);

    std::vector<hpx::id_type> ids = test_binpacking_multiple();
    (void) ids;

    test_binpacking_single();
    test_binpacking_async_lifetime();
    test_binpacking_serialization();

    return hpx::util::report_errors();
}
#endif
