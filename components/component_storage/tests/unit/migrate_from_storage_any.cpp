//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that stored components can be re-created without knowing their type
// (hpx::components::migrate_from_storage without a template argument): the
// storage knows the type of each object, the loader registered for it
// re-creates the object. Objects of different types are re-created from the
// same storage, on the locality they lived on last or on another one, and keep
// the references they hold. An object whose type has no loader is refused, it
// stays in the storage and can be re-created naming its type.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/include/component_storage.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <string>
#include <utility>

///////////////////////////////////////////////////////////////////////////////
// The state all test components share, Derived is the component. The copy and
// move constructors are needed for the migration. The functions the actions
// call are members of each component: those of a base class would make it the
// component of the actions.
template <typename Derived>
struct test_server
  : hpx::components::migration_support<hpx::components::component_base<Derived>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<Derived>>;

    test_server() = default;

    test_server(std::string name, hpx::id_type ref)
      : name_(HPX_MOVE(name))
      , ref_(HPX_MOVE(ref))
    {
    }

    test_server(test_server const& rhs)
      : base_type(rhs)
      , name_(rhs.name_)
      , ref_(rhs.ref_)
    {
    }
    test_server(test_server&& rhs) noexcept
      : name_(HPX_MOVE(rhs.name_))
      , ref_(HPX_MOVE(rhs.ref_))
    {
    }

    test_server& operator=(test_server const&) = delete;
    test_server& operator=(test_server&&) = delete;

    ~test_server() = default;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & name_ & ref_;
        // clang-format on
    }

    std::string name_;
    hpx::id_type ref_;    // another component this one keeps alive
};

// Two types that support checkpoints: both have a loader
struct first_server : test_server<first_server>
{
    using test_server::test_server;

    std::string name() const
    {
        return name_;
    }
    HPX_DEFINE_COMPONENT_ACTION(first_server, name, name_action)

    hpx::id_type ref() const
    {
        return ref_;
    }
    HPX_DEFINE_COMPONENT_ACTION(first_server, ref, ref_action)
};

struct second_server : test_server<second_server>
{
    using test_server::test_server;

    std::string name() const
    {
        return name_;
    }
    HPX_DEFINE_COMPONENT_ACTION(second_server, name, name_action)

    hpx::id_type ref() const
    {
        return ref_;
    }
    HPX_DEFINE_COMPONENT_ACTION(second_server, ref, ref_action)
};

// A type that opts out of checkpoints: it has no loader, but can still be
// stored and re-created naming its type
struct opted_out_server : test_server<opted_out_server>
{
    using test_server::test_server;

    static constexpr bool supports_checkpoint() noexcept
    {
        return false;
    }

    std::string name() const
    {
        return name_;
    }
    HPX_DEFINE_COMPONENT_ACTION(opted_out_server, name, name_action)
};

using first_type = hpx::components::component<first_server>;
HPX_REGISTER_COMPONENT(first_type, first_server)
using second_type = hpx::components::component<second_server>;
HPX_REGISTER_COMPONENT(second_type, second_server)
using opted_out_type = hpx::components::component<opted_out_server>;
HPX_REGISTER_COMPONENT(opted_out_type, opted_out_server)

using first_name_action = first_server::name_action;
HPX_REGISTER_ACTION_DECLARATION(first_name_action)
HPX_REGISTER_ACTION(first_name_action)
using first_ref_action = first_server::ref_action;
HPX_REGISTER_ACTION_DECLARATION(first_ref_action)
HPX_REGISTER_ACTION(first_ref_action)
using second_name_action = second_server::name_action;
HPX_REGISTER_ACTION_DECLARATION(second_name_action)
HPX_REGISTER_ACTION(second_name_action)
using second_ref_action = second_server::ref_action;
HPX_REGISTER_ACTION_DECLARATION(second_ref_action)
HPX_REGISTER_ACTION(second_ref_action)
using opted_out_name_action = opted_out_server::name_action;
HPX_REGISTER_ACTION_DECLARATION(opted_out_name_action)
HPX_REGISTER_ACTION(opted_out_name_action)

///////////////////////////////////////////////////////////////////////////////
using hpx::components::component_storage;

hpx::id_type colocation(hpx::id_type const& id)
{
    return hpx::get_colocation_id(hpx::launch::sync, id);
}

// Objects of different types are stored in one storage and re-created from it
// without naming their types: on the locality they lived on last, and on the
// given one.
void test_mixed_types(hpx::id_type const& here, hpx::id_type const& there)
{
    component_storage const storage(hpx::new_<component_storage>(here));

    // first refers to second, which is kept alive by it only while both are
    // stored
    hpx::id_type second =
        hpx::new_<second_server>(there, std::string("second"), hpx::invalid_id)
            .get();
    hpx::id_type const first =
        hpx::new_<first_server>(here, std::string("first"), second).get();

    hpx::components::migrate_to_storage<first_server>(first, storage.get_id())
        .get();
    hpx::components::migrate_to_storage<second_server>(second, storage.get_id())
        .get();
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(2));

    // the only reference to second is now the one held by the stored first
    second = hpx::invalid_id;

    // first goes back to where it lived
    HPX_TEST_EQ(hpx::components::migrate_from_storage(first).get(), first);
    HPX_TEST_EQ(colocation(first), here);
    HPX_TEST_EQ(first_name_action()(first), std::string("first"));
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));

    // second is re-created through the reference first holds, on the
    // locality given
    hpx::id_type const ref = first_ref_action()(first);
    HPX_TEST_EQ(hpx::components::migrate_from_storage(ref, here).get(), ref);
    HPX_TEST_EQ(colocation(ref), here);
    HPX_TEST_EQ(second_name_action()(ref), std::string("second"));
    HPX_TEST(!second_ref_action()(ref));
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));

    // and it can be stored and re-created again, now on the other locality
    hpx::components::migrate_to_storage<second_server>(ref, storage.get_id())
        .get();
    HPX_TEST_EQ(hpx::components::migrate_from_storage(ref, there).get(), ref);
    HPX_TEST_EQ(colocation(ref), there);
    HPX_TEST_EQ(second_name_action()(ref), std::string("second"));
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
}

// An object whose type has no loader can't be re-created without naming its
// type: it stays stored, and can be re-created naming the type.
void test_no_loader(hpx::id_type const& here, hpx::id_type const& there)
{
    component_storage const storage(hpx::new_<component_storage>(here));

    hpx::id_type const id = hpx::new_<opted_out_server>(
        there, std::string("opted out"), hpx::invalid_id)
                                .get();
    hpx::components::migrate_to_storage<opted_out_server>(id, storage.get_id())
        .get();

    bool caught_exception = false;
    try
    {
        hpx::components::migrate_from_storage(id).get();
    }
    catch (hpx::exception const& e)
    {
        caught_exception = true;
        HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);
    }
    HPX_TEST(caught_exception);

    // nothing has changed: the object is still stored
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));

    HPX_TEST_EQ(
        hpx::components::migrate_from_storage<opted_out_server>(id).get(), id);
    HPX_TEST_EQ(colocation(id), there);
    HPX_TEST_EQ(opted_out_name_action()(id), std::string("opted out"));
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
}

int main()
{
    hpx::id_type const here = hpx::find_here();
    for (hpx::id_type const& there : hpx::find_all_localities())
    {
        test_mixed_types(here, there);
        test_no_loader(here, there);
    }
    return hpx::util::report_errors();
}
#endif
