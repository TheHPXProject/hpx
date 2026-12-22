//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that a checkpoint of a component storage has everything that is needed
// to re-create the stored components: they themselves, and the components they
// refer to, wherever those are. Living components have to go on living as if
// nothing had happened.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/include/component_storage.hpp>
#include <hpx/modules/checkpoint.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// A migratable component that refers to others
struct node_server
  : hpx::components::migration_support<
        hpx::components::component_base<node_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<node_server>>;

    node_server() = default;

    explicit node_server(std::string name)
      : name_(HPX_MOVE(name))
    {
    }

    node_server(node_server const& rhs)
      : base_type(rhs)
      , name_(rhs.name_)
      , refs_(rhs.refs_)
      , begun_(rhs.begun_)
      , ended_(rhs.ended_)
    {
    }
    node_server(node_server&& rhs) noexcept
      : name_(HPX_MOVE(rhs.name_))
      , refs_(HPX_MOVE(rhs.refs_))
      , begun_(rhs.begun_)
      , ended_(rhs.ended_)
    {
    }

    node_server& operator=(node_server const&) = delete;
    node_server& operator=(node_server&&) = delete;

    ~node_server() = default;

    void refer_to(std::vector<hpx::id_type> refs)
    {
        refs_ = HPX_MOVE(refs);
    }
    HPX_DEFINE_COMPONENT_ACTION(node_server, refer_to, refer_to_action)

    // Where this instance is: it must not change while it is saved
    std::pair<hpx::id_type, std::uint64_t> where() const
    {
        return {hpx::find_here(), reinterpret_cast<std::uint64_t>(this)};
    }
    HPX_DEFINE_COMPONENT_ACTION(node_server, where, where_action)

    // The state is inconsistent while this is running.
    std::uint64_t update()
    {
        ++begun_;
        hpx::this_thread::sleep_for(std::chrono::microseconds(200));
        return ++ended_;
    }
    HPX_DEFINE_COMPONENT_ACTION(node_server, update, update_action)

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & name_ & refs_ & begun_ & ended_;
        // clang-format on
    }

    std::string name_;
    std::vector<hpx::id_type> refs_;
    std::uint64_t begun_ = 0;
    std::uint64_t ended_ = 0;
};

using node_type = hpx::components::component<node_server>;
HPX_REGISTER_COMPONENT(node_type, node_server)

using refer_to_action = node_server::refer_to_action;
HPX_REGISTER_ACTION_DECLARATION(refer_to_action)
HPX_REGISTER_ACTION(refer_to_action)
using where_action = node_server::where_action;
HPX_REGISTER_ACTION_DECLARATION(where_action)
HPX_REGISTER_ACTION(where_action)
using update_action = node_server::update_action;
HPX_REGISTER_ACTION_DECLARATION(update_action)
HPX_REGISTER_ACTION(update_action)

// Can be serialized, but can't be migrated: it can't be saved either, its
// actions could change it while it is serialized.
struct config_server : hpx::components::component_base<config_server>
{
    config_server() = default;
    explicit config_server(int value)
      : value_(value)
    {
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & value_;
        // clang-format on
    }

    int value_ = 0;
};

using config_type = hpx::components::component<config_server>;
HPX_REGISTER_COMPONENT(config_type, config_server)

// Can't be saved
struct plain_server : hpx::components::component_base<plain_server>
{
};

using plain_type = hpx::components::component<plain_server>;
HPX_REGISTER_COMPONENT(plain_type, plain_server)

// Migratable, but without a serialization function: this has to compile, but
// can't be saved.
struct no_serialize_server
  : hpx::components::migration_support<
        hpx::components::component_base<no_serialize_server>>
{
};

using no_serialize_type = hpx::components::component<no_serialize_server>;
HPX_REGISTER_COMPONENT(no_serialize_type, no_serialize_server)

// Could be saved, but doesn't want to
struct opted_out_server
  : hpx::components::migration_support<
        hpx::components::component_base<opted_out_server>>
{
    static constexpr bool supports_checkpoint() noexcept
    {
        return false;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

using opted_out_type = hpx::components::component<opted_out_server>;
HPX_REGISTER_COMPONENT(opted_out_type, opted_out_server)

template <typename T>
constexpr bool supports_checkpoint =
    hpx::traits::component_supports_checkpoint<T>::call();

static_assert(supports_checkpoint<node_server>);
static_assert(!supports_checkpoint<config_server>);
static_assert(!supports_checkpoint<hpx::components::server::component_storage>);
static_assert(!supports_checkpoint<plain_server>);
static_assert(!supports_checkpoint<no_serialize_server>);
static_assert(!supports_checkpoint<opted_out_server>);

///////////////////////////////////////////////////////////////////////////////
using hpx::components::server::external_reference;
using hpx::components::server::saved_component;
using hpx::components::server::storage_checkpoint;
using storage_server = hpx::components::server::component_storage;

hpx::naming::gid_type stripped(hpx::id_type const& id)
{
    return hpx::naming::detail::get_stripped_gid(id.get_gid());
}

hpx::id_type make_node(hpx::id_type const& where, std::string const& name)
{
    return hpx::new_<node_server>(where, name).get();
}

void refer(hpx::id_type const& from, std::vector<hpx::id_type> const& to)
{
    refer_to_action()(from, to);
}

void store(
    hpx::id_type const& id, hpx::components::component_storage const& storage)
{
    hpx::components::migrate_to_storage<node_server>(id, storage.get_id())
        .get();
}

storage_checkpoint take_checkpoint(
    hpx::components::component_storage const& storage)
{
    return hpx::get_ptr<storage_server>(storage.get_id())
        .get()
        ->take_checkpoint();
}

saved_component const* find(storage_checkpoint const& c, hpx::id_type const& id)
{
    auto const it = std::find_if(c.components.begin(), c.components.end(),
        [&](saved_component const& s) { return s.id == stripped(id); });
    return it == c.components.end() ? nullptr : &*it;
}

external_reference const* find_external(
    storage_checkpoint const& c, hpx::id_type const& id)
{
    auto const it = std::find_if(c.external.begin(), c.external.end(),
        [&](external_reference const& e) { return e.id == stripped(id); });
    return it == c.external.end() ? nullptr : &*it;
}

// Checks the saved state of a component. It isn't de-serialized, as the
// checkpoint owns no credits for the managed ids.
void check_saved(storage_checkpoint const& c, hpx::id_type const& id,
    std::string const& name, std::vector<hpx::id_type> const& refs)
{
    saved_component const* s = find(c, id);
    HPX_TEST(s != nullptr);
    if (s == nullptr)
    {
        return;
    }
    HPX_TEST(s->type_name.find("node_server") != std::string::npos);

    std::string const data(s->data.data(), s->data.size());
    HPX_TEST(data.find(name) != std::string::npos);

    std::vector<hpx::naming::gid_type> saved;
    for (std::uint64_t const position : s->id_positions)
    {
        saved.push_back(hpx::naming::detail::get_stripped_gid(
            hpx::serialization::detail::read_saved_gid(data, position)));
    }

    std::vector<hpx::naming::gid_type> expected;
    for (hpx::id_type const& ref : refs)
    {
        expected.push_back(stripped(ref));
    }
    HPX_TEST(saved == expected);
}

///////////////////////////////////////////////////////////////////////////////
// here is this locality, there may be another one
void test_save(hpx::id_type const& here, hpx::id_type const& there)
{
    hpx::components::component_storage const storage =
        hpx::new_<hpx::components::component_storage>(here);
    hpx::components::component_storage const other_storage =
        hpx::new_<hpx::components::component_storage>(there);

    hpx::id_type const a = make_node(here, "stored-a");
    hpx::id_type const b = make_node(there, "stored-b");
    hpx::id_type const other = make_node(there, "other");
    hpx::id_type const direct = make_node(there, "direct");
    hpx::id_type const indirect = make_node(here, "indirect");
    hpx::id_type const cycle = make_node(there, "cycle");
    hpx::id_type const config = hpx::new_<config_server>(there, 42).get();
    hpx::id_type const plain = hpx::new_<plain_server>(there).get();
    hpx::id_type const no_serialize =
        hpx::new_<no_serialize_server>(here).get();
    hpx::id_type const unrelated = make_node(here, "unrelated");

    // Two stored components refer to each other. Living ones are referred to
    // directly and through others, some of them in a cycle.
    refer(a, {b, direct, other, config, plain, no_serialize, here});
    refer(b, {a, direct, there});
    refer(direct, {indirect, a});
    refer(indirect, {cycle});
    refer(cycle, {direct, cycle});

    // They are the same instances afterwards
    std::vector<hpx::id_type> const living{direct, indirect, cycle};
    std::vector<std::pair<hpx::id_type, std::uint64_t>> before;
    for (hpx::id_type const& id : living)
    {
        before.push_back(where_action()(id));
    }

    store(a, storage);
    store(b, storage);
    store(other, other_storage);

    // This can be repeated, nothing changes
    for (int i = 0; i != 3; ++i)
    {
        storage_checkpoint const c = take_checkpoint(storage);
        HPX_TEST_EQ(c.version, storage_checkpoint::current_version);
        HPX_TEST_EQ(c.components.size(), std::size_t(6));

        check_saved(c, a, "stored-a",
            {b, direct, other, config, plain, no_serialize, here});
        check_saved(c, b, "stored-b", {a, direct, there});
        check_saved(c, other, "other", {});
        check_saved(c, direct, "direct", {indirect, a});
        check_saved(c, indirect, "indirect", {cycle});
        check_saved(c, cycle, "cycle", {direct, cycle});
        HPX_TEST(find(c, unrelated) == nullptr);
        HPX_TEST(find(c, config) == nullptr);

        // Everything else is reported
        HPX_TEST_EQ(c.external.size(), std::size_t(here == there ? 4 : 5));
        for (hpx::id_type const& id : {config, plain, no_serialize})
        {
            external_reference const* e = find_external(c, id);
            HPX_TEST(e != nullptr);
            HPX_TEST(e != nullptr && !e->is_locality && !e->type_name.empty());
        }
        for (hpx::id_type const& id : {here, there})
        {
            external_reference const* e = find_external(c, id);
            HPX_TEST(e != nullptr);
            HPX_TEST(e != nullptr && e->is_locality &&
                e->is_console == (id == hpx::find_root_locality()));
        }
    }

    for (std::size_t i = 0; i != living.size(); ++i)
    {
        HPX_TEST(where_action()(living[i]) == before[i]);
    }

    // The stored components are still there and can be re-created
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(2));
    hpx::components::migrate_from_storage<node_server>(a).get();
    HPX_TEST(where_action()(a).first == here);

    // The existing interface does the same
    hpx::util::checkpoint const saved =
        hpx::util::save_checkpoint(hpx::launch::sync, storage);
    HPX_TEST_LT(std::size_t(0), saved.size());

    // break the cycles, otherwise the components are never deleted
    for (hpx::id_type const& id : {a, direct, indirect, cycle})
    {
        refer(id, {});
    }
    hpx::components::migrate_from_storage<node_server>(b).get();
    refer(b, {});
}

// Components are saved between two actions, never while one is running. The
// callers don't notice.
void test_save_busy(hpx::id_type const& here, hpx::id_type const& there)
{
    hpx::components::component_storage const storage =
        hpx::new_<hpx::components::component_storage>(here);

    hpx::id_type const a = make_node(here, "stored-a");
    hpx::id_type const busy = make_node(there, "busy");
    refer(a, {busy});
    store(a, storage);

    std::atomic<bool> stop(false);
    std::vector<hpx::future<std::uint64_t>> callers;
    for (int i = 0; i != 2; ++i)
    {
        callers.push_back(hpx::async([&]() {
            // relaxed: this only ends the loop
            std::uint64_t calls = 0;
            while (!stop.load(std::memory_order_relaxed))
            {
                update_action()(busy);
                ++calls;
            }
            return calls;
        }));
    }

    for (int i = 0; i != 20; ++i)
    {
        storage_checkpoint const c = take_checkpoint(storage);
        saved_component const* s = find(c, busy);
        HPX_TEST(s != nullptr);
        if (s != nullptr)
        {
            // It refers to nothing, so this can be de-serialized
            hpx::serialization::input_archive ar(s->data, s->data.size());
            std::shared_ptr<node_server> p;
            ar >> p;
            HPX_TEST_EQ(p->begun_, p->ended_);
        }
    }
    stop.store(true, std::memory_order_relaxed);

    // no call was lost or executed twice
    std::uint64_t calls = 0;
    for (auto& f : callers)
    {
        calls += f.get();
    }
    HPX_TEST_EQ(update_action()(busy), calls + 1);
}

// Components are found also if they are moving while the checkpoint is taken
void test_save_migrating(hpx::id_type const& here, hpx::id_type const& there)
{
    hpx::components::component_storage const storage =
        hpx::new_<hpx::components::component_storage>(here);

    hpx::id_type const a = make_node(here, "stored-a");
    hpx::id_type const moving = make_node(there, "direct");
    refer(a, {moving});
    store(a, storage);

    hpx::future<void> f = hpx::async([&]() {
        for (int i = 0; i != 20; ++i)
        {
            hpx::components::migrate<node_server>(
                moving, i % 2 == 0 ? here : there)
                .get();
        }
    });

    for (int i = 0; i != 20; ++i)
    {
        HPX_TEST(find(take_checkpoint(storage), moving) != nullptr);
    }
    f.get();
    HPX_TEST(where_action()(moving).first == there);
}

// It isn't known where data stored this way has ids.
void test_unknown_positions(hpx::id_type const& here)
{
    hpx::components::component_storage storage =
        hpx::new_<hpx::components::component_storage>(here);

    hpx::id_type const a = make_node(here, "stored-a");
    store(a, storage);
    std::vector<char> const data =
        storage.migrate_from_here(hpx::launch::sync, stripped(a));
    storage.migrate_to_here(hpx::launch::sync, data, a,
        hpx::naming::address(here.get_gid(),
            hpx::components::get_component_type<node_server>(), nullptr));

    bool caught = false;
    try
    {
        take_checkpoint(storage);
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::invalid_status;
    }
    HPX_TEST(caught);
}

// A stored component whose type can't be saved is reported, like a living
// one: here, a type that opted out.
void test_stored_opted_out(hpx::id_type const& here)
{
    hpx::components::component_storage const storage =
        hpx::new_<hpx::components::component_storage>(here);
    hpx::id_type const opted_out = hpx::new_<opted_out_server>(here).get();
    hpx::id_type const a = make_node(here, "stored-a");
    refer(a, {opted_out});

    hpx::components::migrate_to_storage<opted_out_server>(
        opted_out, storage.get_id())
        .get();
    store(a, storage);

    storage_checkpoint const c = take_checkpoint(storage);
    HPX_TEST_EQ(c.components.size(), std::size_t(1));
    HPX_TEST(find(c, a) != nullptr);
    HPX_TEST(find(c, opted_out) == nullptr);

    external_reference const* e = find_external(c, opted_out);
    HPX_TEST(e != nullptr);
    HPX_TEST(e != nullptr && !e->is_locality &&
        e->type_name.find("opted_out_server") != std::string::npos);

    hpx::components::migrate_from_storage<node_server>(a).get();
    refer(a, {});
    hpx::components::migrate_from_storage<opted_out_server>(opted_out).get();
}

int main()
{
    hpx::id_type const here = hpx::find_here();
    for (hpx::id_type const& there : hpx::find_all_localities())
    {
        test_save(here, there);
        test_save_busy(here, there);
        if (here != there)
        {
            test_save_migrating(here, there);
        }
    }
    test_unknown_positions(here);
    test_stored_opted_out(here);
    return hpx::util::report_errors();
}
#endif
