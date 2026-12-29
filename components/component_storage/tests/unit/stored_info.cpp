//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that a component storage knows the type of the components it stores,
// and where their data holds global ids. Both are needed for a checkpoint: it
// has to find the objects a stored one refers to, and to replace the ids.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/include/component_storage.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// what the storage sends answers false for needs_preprocessing (one encode
// pass for its parcels): numbers, blocks of bytes, ids without credits
static_assert(
    !hpx::traits::needs_preprocessing_v<hpx::components::server::stored_info>);
static_assert(
    !hpx::traits::needs_preprocessing_v<hpx::components::server::stored_data>);
static_assert(!hpx::traits::needs_preprocessing_v<
    hpx::components::server::renewed_credits>);
static_assert(!hpx::traits::needs_preprocessing_v<
    hpx::components::server::storage_checkpoint>);
static_assert(!hpx::traits::needs_preprocessing_v<
    std::vector<hpx::components::server::external_reference>>);

///////////////////////////////////////////////////////////////////////////////
// Refers to other objects through its ids. The members in between have sizes
// that keep the ids at odd offsets.
struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<test_server>>;

    test_server() = default;

    test_server(std::string name, std::vector<hpx::id_type> ids)
      : name_(HPX_MOVE(name))
      , ids_(HPX_MOVE(ids))
    {
    }

    // Components which are migrated need to be copy and move constructible
    test_server(test_server const& rhs)
      : base_type(rhs)
      , name_(rhs.name_)
      , ids_(rhs.ids_)
    {
    }
    test_server(test_server&& rhs) noexcept
      : name_(HPX_MOVE(rhs.name_))
      , ids_(HPX_MOVE(rhs.ids_))
    {
    }

    test_server& operator=(test_server const&) = delete;
    test_server& operator=(test_server&&) = delete;

    ~test_server() = default;

    std::vector<hpx::id_type> get_ids() const
    {
        return ids_;
    }
    HPX_DEFINE_COMPONENT_ACTION(test_server, get_ids, get_ids_action)

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & name_ & ids_;
    }

    std::string name_;
    std::vector<hpx::id_type> ids_;
};

using server_type = hpx::components::component<test_server>;
HPX_REGISTER_COMPONENT(server_type, test_server)

using get_ids_action = test_server::get_ids_action;
HPX_REGISTER_ACTION_DECLARATION(get_ids_action)
HPX_REGISTER_ACTION(get_ids_action)

///////////////////////////////////////////////////////////////////////////////
using storage_server = hpx::components::server::component_storage;

hpx::naming::gid_type stripped(hpx::id_type const& id)
{
    return hpx::naming::detail::get_stripped_gid(id.get_gid());
}

// Returns the ids the stored data of the given object holds, as found at the
// positions the storage has recorded.
std::vector<hpx::naming::gid_type> stored_ids(
    hpx::id_type const& storage, hpx::id_type const& object)
{
    auto const info =
        hpx::async<storage_server::get_info_action>(storage, stripped(object))
            .get();
    auto const stored =
        hpx::async<storage_server::get_data_action>(storage, stripped(object))
            .get();

    HPX_TEST_EQ(info.type, hpx::components::get_component_type<test_server>());
    HPX_TEST(info.id_positions.has_value());

    // the positions belong to these bytes
    HPX_TEST_EQ(info.generation, stored.generation);

    std::vector<hpx::naming::gid_type> result;
    for (std::uint64_t const position : *info.id_positions)
    {
        result.push_back(hpx::naming::detail::get_stripped_gid(
            hpx::serialization::detail::read_saved_gid(
                {stored.data.data(), stored.data.size()}, position)));
    }
    return result;
}

void test_positions(hpx::components::component_storage const& storage,
    hpx::id_type const& where)
{
    hpx::id_type const first = hpx::new_<test_server>(where).get();
    hpx::id_type const second = hpx::new_<test_server>(where).get();
    hpx::id_type const unmanaged = hpx::find_here();

    // A copy of an id shares its representation: it is written once, the
    // data refers to it from the second place. An invalid id is not written.
    std::vector<hpx::id_type> const ids{
        first, unmanaged, second, first, hpx::invalid_id};

    // different alignments of the ids in the data
    for (std::size_t length = 0; length != 9; ++length)
    {
        hpx::id_type const object = hpx::new_<test_server>(
            hpx::find_here(), std::string(length, 'x'), ids)
                                        .get();

        hpx::components::migrate_to_storage<test_server>(
            object, storage.get_id())
            .get();

        std::vector<hpx::naming::gid_type> const expected{
            stripped(first), stripped(unmanaged), stripped(second)};
        HPX_TEST(stored_ids(storage.get_id(), object) == expected);

        // reading the data didn't change it, the object can be re-created
        hpx::components::migrate_from_storage<test_server>(object).get();
        HPX_TEST(get_ids_action()(object) == ids);
    }
}

// Replacing an id in the data changes the object that is created from it, and
// nothing else. A position without an id is refused.
void test_replace()
{
    using hpx::serialization::detail::read_saved_gid;
    using hpx::serialization::detail::replace_saved_gid;
    using hpx::serialization::detail::saved_gid_types;

    // Unmanaged ids: they own no credits, so no object is needed for them.
    auto const make_id = [](std::uint64_t msb, std::uint64_t lsb) {
        return hpx::id_type(msb, lsb, hpx::id_type::management_type::unmanaged);
    };
    std::vector<hpx::id_type> const ids{make_id(1, 2), make_id(3, 4)};

    std::vector<char> data;
    std::vector<std::uint64_t> positions;
    {
        hpx::serialization::output_archive ar(data);
        auto& saved = ar.get_extra_data<saved_gid_types>();
        ar << std::string("before") << ids << std::string("after");
        positions = saved.move_positions();
    }
    HPX_TEST_EQ(positions.size(), ids.size());

    hpx::naming::gid_type const replacement(5, 6);
    replace_saved_gid(data, positions[1], replacement);
    HPX_TEST_EQ(read_saved_gid(data, positions[0]), ids[0].get_gid());
    HPX_TEST_EQ(read_saved_gid(data, positions[1]), replacement);

    std::string before, after;
    std::vector<hpx::id_type> loaded;
    {
        hpx::serialization::input_archive ar(data);
        ar >> before >> loaded >> after;
    }
    HPX_TEST_EQ(before, std::string("before"));
    HPX_TEST_EQ(after, std::string("after"));
    HPX_TEST_EQ(loaded.size(), ids.size());
    HPX_TEST_EQ(loaded[0], ids[0]);
    HPX_TEST_EQ(loaded[1], make_id(5, 6));

    for (std::uint64_t const position :
        {static_cast<std::uint64_t>(data.size()), ~std::uint64_t(0)})
    {
        bool caught = false;
        try
        {
            read_saved_gid(data, position);
        }
        catch (hpx::exception const& e)
        {
            caught = e.get_error() == hpx::error::bad_parameter;
        }
        HPX_TEST(caught);
    }
}

void test_no_ids(hpx::components::component_storage const& storage)
{
    hpx::id_type const object = hpx::new_<test_server>(
        hpx::find_here(), std::string("no ids"), std::vector<hpx::id_type>{})
                                    .get();
    hpx::components::migrate_to_storage<test_server>(object, storage.get_id())
        .get();

    HPX_TEST(stored_ids(storage.get_id(), object).empty());
}

// An object that was created in the storage has the same information
void test_created_in_storage(hpx::components::component_storage const& storage)
{
    std::vector<hpx::id_type> const ids{hpx::find_here()};
    hpx::id_type const object = hpx::new_<test_server>(
        hpx::components::stored(storage), std::string("stored"), ids)
                                    .get();

    std::vector<hpx::naming::gid_type> const expected{
        stripped(hpx::find_here())};
    HPX_TEST(stored_ids(storage.get_id(), object) == expected);
}

// Taking the data out of the storage returns the stored bytes and removes the
// entry. The object can be re-created once the same bytes are stored again.
void test_take_out(hpx::id_type const& where)
{
    // This uses a storage of its own: objects from the other tests may still be
    // deleted from theirs, which changes its size.
    hpx::components::component_storage storage =
        hpx::new_<hpx::components::component_storage>(where);

    hpx::id_type const object = hpx::new_<test_server>(
        hpx::find_here(), std::string("taken"), std::vector<hpx::id_type>{})
                                    .get();
    hpx::components::migrate_to_storage<test_server>(object, storage.get_id())
        .get();

    auto const stored = hpx::async<storage_server::get_data_action>(
        storage.get_id(), stripped(object))
                            .get();
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));

    std::vector<char> const data =
        storage.migrate_from_here(hpx::launch::sync, stripped(object));
    HPX_TEST(data ==
        std::vector<char>(
            stored.data.data(), stored.data.data() + stored.data.size()));
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));

    // there is nothing left to take out
    bool caught = false;
    try
    {
        storage.migrate_from_here(hpx::launch::sync, stripped(object));
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::bad_parameter;
    }
    HPX_TEST(caught);

    storage.migrate_to_here(hpx::launch::sync, data, object,
        hpx::naming::address(hpx::find_here().get_gid(),
            hpx::components::get_component_type<test_server>(), nullptr));

    // data stored this way doesn't say where it holds ids
    HPX_TEST(!hpx::async<storage_server::get_info_action>(
        storage.get_id(), stripped(object))
            .get()
            .id_positions.has_value());

    hpx::components::migrate_from_storage<test_server>(object).get();
    HPX_TEST(get_ids_action()(object).empty());
}

int main()
{
    test_replace();

    // the storage is local and, if there is more than one locality, remote
    for (hpx::id_type const& where : hpx::find_all_localities())
    {
        hpx::components::component_storage const storage =
            hpx::new_<hpx::components::component_storage>(where);

        test_positions(storage, where);
        test_no_ids(storage);
        test_created_in_storage(storage);
        test_take_out(where);
    }
    return hpx::util::report_errors();
}
#endif
