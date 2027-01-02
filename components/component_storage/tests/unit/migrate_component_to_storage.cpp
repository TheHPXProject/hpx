//  Copyright (c) 2015-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/component_storage.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/naming.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/include/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    test_server() = default;

    // Components which should be migrated using hpx::migrate<> need to
    // be Serializable and CopyConstructable. Components can be
    // MoveConstructable in which case the serialized data is moved into the
    // components constructor.
    test_server(test_server const& src)
      : hpx::components::migration_support<
            hpx::components::component_base<test_server>>(src)
    {
    }
    test_server(test_server&&) noexcept {}

    test_server& operator=(test_server const&)
    {
        return *this;
    }
    test_server& operator=(test_server&&) noexcept
    {
        return *this;
    }

    hpx::id_type call() const
    {
        return hpx::find_here();
    }

    HPX_DEFINE_COMPONENT_ACTION(test_server, call, call_action)

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

typedef hpx::components::component<test_server> server_type;
HPX_REGISTER_COMPONENT(server_type, test_server)

typedef test_server::call_action call_action;
HPX_REGISTER_ACTION_DECLARATION(call_action)
HPX_REGISTER_ACTION(call_action)

struct test_client : hpx::components::client_base<test_client, test_server>
{
    typedef hpx::components::client_base<test_client, test_server> base_type;

    test_client() = default;

    test_client(hpx::id_type target_locality)
      : base_type(hpx::new_<test_server>(target_locality))
    {
    }
    test_client(hpx::shared_future<hpx::id_type> const& id)
      : base_type(id)
    {
    }

    hpx::id_type call() const
    {
        return call_action()(this->get_id());
    }
};

///////////////////////////////////////////////////////////////////////////////
// AGAS deletes objects asynchronously, wait until the storage holds the
// expected number of objects
bool wait_for_size(
    hpx::components::component_storage const& storage, std::size_t expected)
{
    for (int i = 0; i != 500; ++i)
    {
        if (storage.size(hpx::launch::sync) == expected)
            return true;
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

///////////////////////////////////////////////////////////////////////////////
bool test_migrate_component_to_storage(hpx::id_type const& source,
    hpx::components::component_storage storage, hpx::id_type::management_type t)
{
    hpx::id_type oldid;

    {
        // create component on given locality
        test_client t1(source);
        HPX_TEST_NEQ(hpx::invalid_id, t1.get_id());

        // the new object should live on the source locality
        HPX_TEST_EQ(t1.call(), source);

        // remember the original id for later resurrection, either as another
        // reference to the object, or without keeping it alive
        oldid = t == hpx::id_type::management_type::unmanaged ?
            hpx::id_type(t1.get_id().get_gid(), t) :
            t1.get_id();

        try
        {
            // migrate of t1 to the target storage
            test_client t2(hpx::components::migrate_to_storage(t1, storage));
            HPX_TEST_EQ(hpx::invalid_id, t2.get_id());
        }
        catch (hpx::exception const&)
        {
            return false;
        }

        HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));

        // make sure all local references go out of scope if t ==
        // management_type::unmanaged
    }

    // Without a managed reference the stored object was deleted when t1 went
    // out of scope: AGAS hands the deletion to the storage, which drops the
    // data. There is nothing left to resurrect.
    if (t == hpx::id_type::management_type::unmanaged)
    {
        HPX_TEST(wait_for_size(storage, 0));
        return true;
    }

    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));

    {
        test_client t1(
            hpx::components::migrate_from_storage<test_server>(oldid));

        // the id of the newly resurrected object should be the same as the old id
        HPX_TEST_EQ(oldid, t1.get_id());

        // the new object should live on the (original) source locality
        HPX_TEST_EQ(t1.call(), source);

        HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
    }

    return true;
}

bool test_migrate_component_to_storage(hpx::id_type const& source,
    hpx::id_type const& target, hpx::components::component_storage storage,
    hpx::id_type::management_type t)
{
    hpx::id_type oldid;

    {
        // create component on given locality
        test_client t1(source);
        HPX_TEST_NEQ(hpx::invalid_id, t1.get_id());

        // the new object should live on the source locality
        HPX_TEST_EQ(t1.call(), source);

        // remember the original id for later resurrection, either as another
        // reference to the object, or without keeping it alive
        oldid = t == hpx::id_type::management_type::unmanaged ?
            hpx::id_type(t1.get_id().get_gid(), t) :
            t1.get_id();

        try
        {
            // migrate of t1 to the target storage
            test_client t2(hpx::components::migrate_to_storage(t1, storage));
            HPX_TEST_EQ(hpx::invalid_id, t2.get_id());
        }
        catch (hpx::exception const&)
        {
            return false;
        }

        HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));

        // make sure all local references go out of scope if t ==
        // management_type::unmanaged
    }

    // Without a managed reference the stored object was deleted when t1 went
    // out of scope: AGAS hands the deletion to the storage, which drops the
    // data. There is nothing left to resurrect.
    if (t == hpx::id_type::management_type::unmanaged)
    {
        HPX_TEST(wait_for_size(storage, 0));
        return true;
    }

    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));

    {
        test_client t1(
            hpx::components::migrate_from_storage<test_server>(oldid, target));

        // the id of the newly resurrected object should be the same as the old id
        HPX_TEST_EQ(oldid, t1.get_id());

        // the new object should now live on the target locality
        HPX_TEST_EQ(t1.call(), target);

        HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
    }

    return true;
}

///////////////////////////////////////////////////////////////////////////////
bool test_migrate_component_from_storage(
    hpx::id_type const& source, hpx::components::component_storage storage)
{
    hpx::id_type oldid;

    {
        // create component on given locality
        test_client t1(source);
        HPX_TEST_NEQ(hpx::invalid_id, t1.get_id());

        // the new object should live on the source locality
        HPX_TEST_EQ(t1.call(), source);

        // remember the original id for later action invocation
        oldid = t1.get_id();

        try
        {
            // migrate of t1 to the target storage
            test_client t2(hpx::components::migrate_to_storage(t1, storage));
            HPX_TEST_EQ(hpx::invalid_id, t2.get_id());
        }
        catch (hpx::exception const&)
        {
            return false;
        }

        HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));
    }

    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));

    // The object is stored in the storage now, apply an action which should
    // transparently bring it back.
    {
        test_client t1;
        t1.reset(oldid);

        // transparently resurrect object on the original source locality
        HPX_TEST_EQ(t1.call(), source);

        HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
    }

    return true;
}

///////////////////////////////////////////////////////////////////////////////
void test_storage(hpx::id_type const& here, hpx::id_type const& there)
{
    // create a new storage instance
    hpx::components::component_storage storage =
        hpx::new_<hpx::components::component_storage>(here);
    HPX_TEST_NEQ(hpx::invalid_id, storage.get_id());

    HPX_TEST(test_migrate_component_to_storage(
        here, storage, hpx::id_type::management_type::unmanaged));
    HPX_TEST(test_migrate_component_to_storage(
        here, storage, hpx::id_type::management_type::managed));

    HPX_TEST(test_migrate_component_to_storage(
        here, there, storage, hpx::id_type::management_type::unmanaged));
    HPX_TEST(test_migrate_component_to_storage(
        here, there, storage, hpx::id_type::management_type::managed));

    //     HPX_TEST(test_migrate_component_from_storage(here, storage));
}

///////////////////////////////////////////////////////////////////////////////
// An object that counts how many of its instances are alive on this locality
struct counted_server : hpx::components::component_base<counted_server>
{
    counted_server()
    {
        ++alive;
    }
    ~counted_server()
    {
        --alive;
    }

    static int get_alive()
    {
        return alive;
    }

    int call() const
    {
        return 42;
    }
    HPX_DEFINE_COMPONENT_ACTION(counted_server, call, call_action)

    static std::atomic<int> alive;
};
std::atomic<int> counted_server::alive(0);

using counted_server_type = hpx::components::component<counted_server>;
HPX_REGISTER_COMPONENT(counted_server_type, counted_server)

using counted_call_action = counted_server::call_action;
HPX_REGISTER_ACTION_DECLARATION(counted_call_action)
HPX_REGISTER_ACTION(counted_call_action)

HPX_PLAIN_ACTION(counted_server::get_alive, get_alive_action)

///////////////////////////////////////////////////////////////////////////////
// An object with a state that has to survive, which includes a managed id and a
// future
struct state_server
  : hpx::components::migration_support<
        hpx::components::component_base<state_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<state_server>>;

    state_server() = default;
    state_server(std::vector<int> data, hpx::id_type const& other)
      : data_(std::move(data))
      , other_(other)
    {
    }

    // migration moves the state, the base (migration_support) can't be copied
    state_server(state_server const&) = delete;
    state_server(state_server&&) = default;
    state_server& operator=(state_server const&) = delete;
    state_server& operator=(state_server&&) = default;

    hpx::id_type where() const
    {
        return hpx::find_here();
    }
    std::vector<int> get_data() const
    {
        return data_;
    }
    int call_other() const
    {
        return counted_call_action()(other_);
    }

    // leave a future behind that becomes ready only later
    void start()
    {
        later_ = hpx::make_ready_future_after(std::chrono::milliseconds(200))
                     .then([](auto&&) { return 43; });
    }
    int get_later()
    {
        return later_.get();
    }

    void busy_work() const
    {
        ++started;
        hpx::this_thread::sleep_for(std::chrono::milliseconds(200));
        ++finished;
    }

    HPX_DEFINE_COMPONENT_ACTION(state_server, where, where_action)
    HPX_DEFINE_COMPONENT_ACTION(state_server, get_data, get_data_action)
    HPX_DEFINE_COMPONENT_ACTION(state_server, call_other, call_other_action)
    HPX_DEFINE_COMPONENT_ACTION(state_server, start, start_action)
    HPX_DEFINE_COMPONENT_ACTION(state_server, get_later, get_later_action)
    HPX_DEFINE_COMPONENT_ACTION(state_server, busy_work, busy_work_action)

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & data_;
        // clang-format on

        // fails once on request, right before loading a managed id
        if constexpr (std::is_same_v<Archive,
                          hpx::serialization::input_archive>)
        {
            if (fail_before_load.exchange(false))
            {
                throw std::runtime_error("failed to load on request");
            }
        }

        // clang-format off
        ar & other_;
        // clang-format on

        // fails once on request, right after loading a managed id
        if constexpr (std::is_same_v<Archive,
                          hpx::serialization::input_archive>)
        {
            if (fail_next_load.exchange(false))
            {
                throw std::runtime_error("failed to load on request");
            }
        }

        // clang-format off
        ar & later_;
        // clang-format on
    }

    static void set_fail_next_load()
    {
        fail_next_load = true;
    }

    static void set_fail_before_load()
    {
        fail_before_load = true;
    }

    static int get_finished()
    {
        return finished;
    }

    static int get_started()
    {
        return started;
    }
    static std::atomic<int> finished;
    static std::atomic<int> started;
    static std::atomic<bool> fail_next_load;
    static std::atomic<bool> fail_before_load;

private:
    std::vector<int> data_;
    hpx::id_type other_;
    hpx::shared_future<int> later_ = hpx::make_ready_future(0);
};
std::atomic<int> state_server::finished(0);
std::atomic<int> state_server::started(0);
std::atomic<bool> state_server::fail_next_load(false);
std::atomic<bool> state_server::fail_before_load(false);

using state_server_type = hpx::components::component<state_server>;
HPX_REGISTER_COMPONENT(state_server_type, state_server)

using where_action = state_server::where_action;
using get_data_action = state_server::get_data_action;
using call_other_action = state_server::call_other_action;
using start_action = state_server::start_action;
using get_later_action = state_server::get_later_action;
using busy_work_action = state_server::busy_work_action;
HPX_REGISTER_ACTION(where_action)
HPX_REGISTER_ACTION(get_data_action)
HPX_REGISTER_ACTION(call_other_action)
HPX_REGISTER_ACTION(start_action)
HPX_REGISTER_ACTION(get_later_action)
HPX_REGISTER_ACTION(busy_work_action)

HPX_PLAIN_ACTION(state_server::get_finished, get_finished_action)
HPX_PLAIN_ACTION(state_server::get_started, get_started_action)
HPX_PLAIN_ACTION(state_server::set_fail_next_load, set_fail_next_load_action)
HPX_PLAIN_ACTION(
    state_server::set_fail_before_load, set_fail_before_load_action)

namespace {

    // references are released asynchronously
    bool wait_for_alive(hpx::id_type const& where, int const expected)
    {
        for (int i = 0; i != 500; ++i)
        {
            if (get_alive_action()(where) == expected)
                return true;
            hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    }

    void store(hpx::id_type const& id,
        hpx::components::component_storage const& storage)
    {
        hpx::components::migrate_to_storage<state_server>(id, storage.get_id())
            .get();
    }

    void restore(hpx::id_type const& id, hpx::id_type const& target)
    {
        HPX_TEST_EQ(
            hpx::components::migrate_from_storage<state_server>(id, target)
                .get(),
            id);
        HPX_TEST_EQ(where_action()(id), target);
    }

    // The state is the same afterwards. The stored object keeps the object it
    // refers to alive, and doesn't leak the reference.
    void test_state(hpx::id_type const& source, hpx::id_type const& target,
        hpx::components::component_storage const& storage)
    {
        std::vector<int> const data = {1, 2, 3};
        {
            hpx::id_type id;
            {
                hpx::id_type const other =
                    hpx::new_<counted_server>(hpx::find_here()).get();
                id = hpx::new_<state_server>(source, data, other).get();
            }
            HPX_TEST_EQ(call_other_action()(id), 42);

            // several times, also back to where it was before
            for (hpx::id_type const& where : {target, source, target})
            {
                store(id, storage);
                HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));
                HPX_TEST_EQ(get_alive_action()(hpx::find_here()), 1);

                restore(id, where);
                HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
                HPX_TEST(get_data_action()(id) == data);
                HPX_TEST_EQ(call_other_action()(id), 42);
            }
        }
        HPX_TEST(wait_for_alive(hpx::find_here(), 0));
    }

    // Storing an object waits for a future it holds
    void test_future(hpx::id_type const& source, hpx::id_type const& target,
        hpx::components::component_storage const& storage)
    {
        hpx::id_type const id =
            hpx::new_<state_server>(source, std::vector<int>(), hpx::id_type())
                .get();
        start_action()(id);
        store(id, storage);
        restore(id, target);
        HPX_TEST_EQ(get_later_action()(id), 43);
    }

    // Storing an object waits until its actions have finished
    void test_busy(hpx::id_type const& source, hpx::id_type const& target,
        hpx::components::component_storage const& storage)
    {
        hpx::id_type const id =
            hpx::new_<state_server>(source, std::vector<int>(), hpx::id_type())
                .get();

        int const before = get_finished_action()(source);
        int const started = get_started_action()(source);
        hpx::future<void> const busy = hpx::async(busy_work_action(), id);

        // store only once the action runs (and so has pinned the object)
        while (get_started_action()(source) == started)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        store(id, storage);
        HPX_TEST_EQ(get_finished_action()(source), before + 1);
        busy.wait();
        HPX_TEST(!busy.has_exception());

        restore(id, target);
    }

    // An error must not block the id, and must not lose the data
    void test_error(hpx::id_type const& source,
        hpx::components::component_storage const& storage)
    {
        {
            std::vector<int> const data = {4, 5};
            hpx::id_type id;
            {
                // the stored object holds the only reference to this one
                hpx::id_type const other =
                    hpx::new_<counted_server>(hpx::find_here()).get();
                id = hpx::new_<state_server>(source, data, other).get();
            }

            // it isn't stored
            bool caught = false;
            try
            {
                hpx::components::migrate_from_storage<state_server>(id, source)
                    .get();
            }
            catch (hpx::exception const&)
            {
                caught = true;
            }
            HPX_TEST(caught);
            HPX_TEST(get_data_action()(id) == data);

            store(id, storage);

            // there is no such locality
            caught = false;
            try
            {
                hpx::components::migrate_from_storage<state_server>(id,
                    hpx::naming::get_id_from_locality_id(
                        hpx::get_initial_num_localities() + 10))
                    .get();
            }
            catch (hpx::exception const&)
            {
                caught = true;
            }
            HPX_TEST(caught);
            HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));
            HPX_TEST_EQ(get_alive_action()(hpx::find_here()), 1);

            restore(id, source);
            HPX_TEST(get_data_action()(id) == data);
            HPX_TEST_EQ(call_other_action()(id), 42);
        }

        // the failed tries kept no reference to the object it refers to
        HPX_TEST(wait_for_alive(hpx::find_here(), 0));
    }

    // A re-creation that fails while de-serializing, after it has loaded a
    // managed id, must not give back the reference the stored data owns. The
    // object stays stored, and a second try succeeds. One that fails before
    // it has loaded the id gives back the reference it has taken for it: the
    // object it refers to is deleted in the end.
    void test_failed_load(hpx::id_type const& source,
        hpx::id_type const& target,
        hpx::components::component_storage const& storage)
    {
        {
            std::vector<int> const data = {9};
            hpx::id_type id;
            {
                // the stored object holds the only reference to this one
                hpx::id_type const other =
                    hpx::new_<counted_server>(hpx::find_here()).get();
                id = hpx::new_<state_server>(source, data, other).get();
            }
            store(id, storage);

            set_fail_next_load_action()(target);
            bool caught = false;
            try
            {
                hpx::components::migrate_from_storage<state_server>(id, target)
                    .get();
            }
            catch (std::exception const&)
            {
                caught = true;
            }
            HPX_TEST(caught);
            HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));

            // give a wrongly returned reference the time to delete the object
            hpx::this_thread::sleep_for(std::chrono::milliseconds(200));
            HPX_TEST_EQ(get_alive_action()(hpx::find_here()), 1);

            // A re-creation that fails before it has loaded the managed id
            // must give back the credit renewed for it: nobody else does, and
            // the object it refers to would never be deleted.
            set_fail_before_load_action()(target);
            caught = false;
            try
            {
                hpx::components::migrate_from_storage<state_server>(id, target)
                    .get();
            }
            catch (std::exception const&)
            {
                caught = true;
            }
            HPX_TEST(caught);
            HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));
            hpx::this_thread::sleep_for(std::chrono::milliseconds(200));
            HPX_TEST_EQ(get_alive_action()(hpx::find_here()), 1);

            restore(id, target);
            HPX_TEST(get_data_action()(id) == data);
            HPX_TEST_EQ(call_other_action()(id), 42);
        }
        HPX_TEST(wait_for_alive(hpx::find_here(), 0));
    }

    // A stored object is deleted when its last reference goes away: AGAS hands
    // the deletion to the storage, which drops the data and gives back the
    // references the data holds
    void test_delete_stored(hpx::id_type const& source,
        hpx::components::component_storage const& storage)
    {
        {
            hpx::id_type id;
            {
                hpx::id_type const other =
                    hpx::new_<counted_server>(hpx::find_here()).get();
                id = hpx::new_<state_server>(source, std::vector<int>(), other)
                         .get();
            }
            store(id, storage);
            HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));
            HPX_TEST_EQ(get_alive_action()(hpx::find_here()), 1);
        }
        HPX_TEST(wait_for_size(storage, 0));
        HPX_TEST(wait_for_alive(hpx::find_here(), 0));
    }

    // Stored objects keep their storage alive, like a locality: dropping the
    // last client reference to a storage holding objects doesn't delete it
    void test_delete_storage(hpx::id_type const& source,
        hpx::id_type const& where, hpx::id_type const& target)
    {
        // deleted when the stored object is deleted
        {
            hpx::components::component_storage const storage =
                hpx::new_<hpx::components::component_storage>(where);
            hpx::id_type const other =
                hpx::new_<counted_server>(hpx::find_here()).get();
            hpx::id_type const id =
                hpx::new_<state_server>(source, std::vector<int>(), other)
                    .get();
            store(id, storage);
        }
        HPX_TEST(wait_for_alive(hpx::find_here(), 0));

        // still there after its last client reference went away
        {
            std::vector<int> const data = {6, 7, 8};
            hpx::id_type id;
            {
                hpx::components::component_storage const storage =
                    hpx::new_<hpx::components::component_storage>(where);
                hpx::id_type const other =
                    hpx::new_<counted_server>(hpx::find_here()).get();
                id = hpx::new_<state_server>(source, data, other).get();
                store(id, storage);
            }

            // give AGAS the chance to (wrongly) delete the storage
            hpx::this_thread::sleep_for(std::chrono::milliseconds(100));

            restore(id, target);
            HPX_TEST(get_data_action()(id) == data);
            HPX_TEST_EQ(call_other_action()(id), 42);
        }
        HPX_TEST(wait_for_alive(hpx::find_here(), 0));
    }

    void test_state_of_component(
        hpx::id_type const& here, hpx::id_type const& there)
    {
        for (hpx::id_type const& where : {here, there})
        {
            hpx::components::component_storage const storage =
                hpx::new_<hpx::components::component_storage>(where);
            test_state(here, there, storage);
            test_state(there, here, storage);
            test_future(there, here, storage);
            test_busy(there, here, storage);
            test_error(there, storage);
            test_failed_load(there, here, storage);
            test_delete_stored(there, storage);
        }
        for (hpx::id_type const& where : {here, there})
        {
            test_delete_storage(there, where, here);
        }
    }
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// A re-creation removes the data it re-created the object from only after the
// object's id has been rebound, when the object is in use already. If the
// object has been migrated to the same storage again by then, the removal must
// leave that later entry alone: it holds the only copy of the object. The
// storage tells the entries apart by their generation (see
// component_storage::get_data). The removal is invoked directly here, with the
// generation of the earlier entry, as the re-creation would.
void test_remove_only_restored_entry(hpx::id_type const& here)
{
    using hpx::components::server::component_storage;

    hpx::components::component_storage storage =
        hpx::new_<hpx::components::component_storage>(here);

    test_client t1(here);
    hpx::id_type const id = t1.get_id();
    hpx::naming::gid_type const gid =
        hpx::naming::detail::get_stripped_gid(id.get_gid());

    // Store the object, and remember the generation of its entry.
    hpx::components::migrate_to_storage(t1, storage).get();
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));
    std::uint64_t const first =
        hpx::async<component_storage::get_data_action>(storage.get_id(), gid)
            .get()
            .generation;

    // Re-create it, and store it again: the storage holds a new entry.
    test_client t2(hpx::components::migrate_from_storage<test_server>(id));
    HPX_TEST_EQ(t2.call(), here);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));

    hpx::components::migrate_to_storage(t2, storage).get();
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));
    std::uint64_t const second =
        hpx::async<component_storage::get_data_action>(storage.get_id(), gid)
            .get()
            .generation;
    HPX_TEST_NEQ(first, second);

    // A late removal of the earlier entry leaves the new one alone.
    HPX_TEST(!hpx::async<component_storage::remove_data_action>(
        storage.get_id(), gid, first)
            .get());
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));

    // The object can still be re-created from the new entry.
    test_client t3(hpx::components::migrate_from_storage<test_server>(id));
    HPX_TEST_EQ(t3.call(), here);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
}

int main()
{
    test_remove_only_restored_entry(hpx::find_here());
    test_storage(hpx::find_here(), hpx::find_here());
    test_state_of_component(hpx::find_here(), hpx::find_here());

    for (hpx::id_type const& id : hpx::find_remote_localities())
    {
        test_storage(hpx::find_here(), id);
        test_storage(id, hpx::find_here());
        test_storage(id, id);
        test_state_of_component(hpx::find_here(), id);
    }

    return hpx::util::report_errors();
}
#endif
