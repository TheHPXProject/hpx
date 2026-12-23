//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This test checks that a migration the target locality refuses leaves the
// object usable where it was. The target refuses by throwing from the
// constructor that creates the new instance there (the same happens if the
// component is disabled on the target, or if the data can't be
// de-serialized). The object must not be destroyed on the source locality, it
// must still answer from there, and a second migration to the same locality,
// which now accepts it, must succeed.
//
// The same is checked for a migration that fails after the target locality
// has created the new instance, but before the migration is committed. It
// fails there by throwing from the test hook called at that point (see
// hpx::components::testing::set_migration_commit_hook).

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/include/serialization.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading.hpp>
#include <hpx/modules/timing.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// The atomics below are flags and counters which publish no other data: the
// test polls them (or reads them after the corresponding call returned), so
// relaxed memory order is sufficient.

// Set on a locality to make it refuse to create migrated instances there.
std::atomic<bool> refuse_migration(false);

// The number of test_server instances destroyed on this locality, the
// temporaries created while (de-)serializing a migrated object are not
// counted.
std::atomic<int> destroyed_instances(0);

void set_refuse_migration(bool const refuse)
{
    refuse_migration.store(refuse, std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(set_refuse_migration, set_refuse_migration_action)

int get_destroyed_instances()
{
    return destroyed_instances.load(std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(get_destroyed_instances, get_destroyed_instances_action)

///////////////////////////////////////////////////////////////////////////////
struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<test_server>>;

    test_server() = default;

    explicit test_server(int const data)
      : data_(data)
      , counted_(true)
    {
    }

    test_server(test_server const&) = delete;
    test_server& operator=(test_server const&) = delete;

    // Migration moves the de-serialized data into the new instance. This is
    // where the target locality refuses to accept the object.
    test_server(test_server&& rhs)
      : base_type(static_cast<base_type&&>(rhs))
      , data_(rhs.data_)
    {
        if (refuse_migration.load(std::memory_order_relaxed))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_request,
                "test_server::test_server(test_server&&)",
                "this locality refuses to accept migrated objects");
        }
        counted_ = true;
    }

    test_server& operator=(test_server&&) = delete;

    ~test_server()
    {
        if (counted_)
        {
            destroyed_instances.fetch_add(1, std::memory_order_relaxed);
        }
    }

    [[nodiscard]] std::uint32_t call() const
    {
        return hpx::get_locality_id();
    }

    [[nodiscard]] int get_data() const
    {
        return data_;
    }

    HPX_DEFINE_COMPONENT_ACTION(test_server, call, call_action)
    HPX_DEFINE_COMPONENT_ACTION(test_server, get_data, get_data_action)

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & data_;
        // clang-format on
    }

private:
    int data_ = 0;

    // Whether this is a component instance (bound to the global id), not a
    // temporary created while (de-)serializing the object.
    bool counted_ = false;
};

using server_type = hpx::components::component<test_server>;
HPX_REGISTER_COMPONENT(server_type, test_server)

using call_action = test_server::call_action;
HPX_REGISTER_ACTION_DECLARATION(call_action)
HPX_REGISTER_ACTION(call_action)

using get_data_action = test_server::get_data_action;
HPX_REGISTER_ACTION_DECLARATION(get_data_action)
HPX_REGISTER_ACTION(get_data_action)

struct test_client : hpx::components::client_base<test_client, test_server>
{
    using base_type = hpx::components::client_base<test_client, test_server>;

    test_client() = default;
    test_client(hpx::shared_future<hpx::id_type> const& id)
      : base_type(id)
    {
    }
    test_client(hpx::future<hpx::id_type>&& id)
      : base_type(std::move(id))
    {
    }
    explicit test_client(hpx::id_type&& id)
      : base_type(std::move(id))
    {
    }

    [[nodiscard]] std::uint32_t call() const
    {
        return call_action()(this->get_id());
    }

    [[nodiscard]] int get_data() const
    {
        return get_data_action()(this->get_id());
    }
};

///////////////////////////////////////////////////////////////////////////////
// How long a call to the object, or its destruction, may take before it is
// considered hung.
constexpr std::chrono::seconds call_timeout(60);

void test_refused_migration(hpx::id_type const& target)
{
    hpx::id_type const here = hpx::find_here();
    std::uint32_t const here_id = hpx::get_locality_id();
    std::uint32_t const target_id =
        hpx::naming::get_locality_id_from_id(target);

    test_client const object = hpx::new_<test_client>(here, 42);
    HPX_TEST_EQ(object.call(), here_id);

    // the target refuses to create the new instance, the migration fails
    set_refuse_migration_action()(target, true);

    bool caught_exception = false;
    try
    {
        test_client const migrated(hpx::components::migrate(object, target));
        migrated.get();
    }
    catch (hpx::exception const& e)
    {
        caught_exception = true;
        HPX_TEST_EQ(e.get_error(), hpx::error::bad_request);
    }
    HPX_TEST(caught_exception);

    // The object was not destroyed here. Don't touch it if it was, the calls
    // below would use a deleted instance.
    int const destroyed = get_destroyed_instances_action()(here);
    HPX_TEST_EQ(destroyed, 0);
    if (destroyed != 0)
    {
        return;
    }

    // it is still here and still usable
    HPX_TEST_EQ(object.call(), here_id);
    HPX_TEST_EQ(object.get_data(), 42);

    // the target accepts migrated objects again, a second migration succeeds
    set_refuse_migration_action()(target, false);

    test_client const migrated(hpx::components::migrate(object, target));
    HPX_TEST_EQ(migrated.get(), object.get_id());
    HPX_TEST_EQ(migrated.call(), target_id);
    HPX_TEST_EQ(migrated.get_data(), 42);

    // Only now the instance here is gone. It is destroyed once the last shared
    // pointer to it goes out of scope, which may happen shortly after the
    // migration has finished.
    hpx::chrono::high_resolution_timer const timer;
    while (get_destroyed_instances() == 0 &&
        timer.elapsed() < static_cast<double>(call_timeout.count()))
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    HPX_TEST_EQ(get_destroyed_instances(), 1);

    // and the object is still reachable through its original id
    HPX_TEST_EQ(object.call(), target_id);
}

///////////////////////////////////////////////////////////////////////////////
void test_commit_hook_throws(hpx::id_type const& target)
{
    hpx::id_type const here = hpx::find_here();
    std::uint32_t const here_id = hpx::get_locality_id();
    std::uint32_t const target_id =
        hpx::naming::get_locality_id_from_id(target);

    test_client const object = hpx::new_<test_client>(here, 43);
    HPX_TEST_EQ(object.call(), here_id);

    int const destroyed_before = get_destroyed_instances_action()(here);

    // the migration fails right before it is committed
    hpx::id_type const id = object.get_id();
    hpx::components::testing::set_migration_commit_hook(
        [id](hpx::id_type const& migrated) {
            if (migrated == id)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_request,
                    "test_commit_hook_throws",
                    "the migration fails before it is committed");
            }
        });

    bool caught_exception = false;
    try
    {
        test_client const migrated(hpx::components::migrate(object, target));
        migrated.get();
    }
    catch (hpx::exception const& e)
    {
        caught_exception = true;
        HPX_TEST_EQ(e.get_error(), hpx::error::bad_request);
    }
    HPX_TEST(caught_exception);

    hpx::components::testing::set_migration_commit_hook({});

    // The object was not destroyed here. Don't touch it if it was, the calls
    // below would use a deleted instance.
    int const destroyed =
        get_destroyed_instances_action()(here) - destroyed_before;
    HPX_TEST_EQ(destroyed, 0);
    if (destroyed != 0)
    {
        return;
    }

    // It is still here and still usable: the migration was rolled back here,
    // the object doesn't consider itself migrated away. A call that doesn't
    // answer in time means it does (the call would be sent around forever).
    hpx::future<std::uint32_t> called =
        hpx::async<call_action>(object.get_id());
    HPX_TEST(called.wait_for(call_timeout) == hpx::future_status::ready);
    if (!called.is_ready())
    {
        return;
    }
    HPX_TEST_EQ(called.get(), here_id);
    HPX_TEST_EQ(object.get_data(), 43);

    // without the failing hook a second migration succeeds
    test_client const migrated(hpx::components::migrate(object, target));
    HPX_TEST_EQ(migrated.get(), object.get_id());
    HPX_TEST_EQ(migrated.call(), target_id);
    HPX_TEST_EQ(migrated.get_data(), 43);
}

int main()
{
    std::vector<hpx::id_type> const localities = hpx::find_remote_localities();
    HPX_TEST(!localities.empty());
    if (!localities.empty())
    {
        test_refused_migration(localities[0]);
        test_commit_hook_throws(localities[0]);
    }

    return hpx::util::report_errors();
}
#endif
