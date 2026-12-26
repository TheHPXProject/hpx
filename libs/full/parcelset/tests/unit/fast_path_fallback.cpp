//  Copyright (c) 2026 Anshuman Agrawal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// With hpx.parcel.fast_path=1 a parcel is encoded once, without the
// preprocessing pass. Arguments that need that pass (a managed id_type, a
// future that is not ready) must stop that encode and take the usual path.
// This test sends such arguments to another locality and checks the results.
// With --fast-path it also checks that some of 20 single parcels skipped the
// preprocessing pass (a parcel put while the destination is still busy takes
// the usual path), without it that none did. With --plain-fast-path (the fast
// path setting at its default, -1) it checks that some parcels of a type that
// says it needs no preprocessing (hpx::traits::needs_preprocessing) skipped
// the pass, and the 20 of a type that doesn't say so did not. With
// --no-fast-path (the setting 0) it checks that no parcel skipped it. A save
// that throws during the one-pass encode must send the parcel on the usual
// path as well, instead of giving the exception to the caller.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/lcos.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
std::int32_t add(std::int32_t a, std::int32_t b)
{
    return a + b;
}
HPX_PLAIN_ACTION(add)

std::int32_t add_future(hpx::shared_future<std::int32_t> f, std::int32_t b)
{
    return f.get() + b;
}
HPX_PLAIN_ACTION(add_future)

///////////////////////////////////////////////////////////////////////////////
// counts the saves of a value on this locality: a parcel on the usual path
// saves it twice (the preprocessing pass first), on the fast path once
std::atomic<int> saves(0);
std::atomic<int> preprocessing_saves(0);

struct counted
{
    std::int32_t value = 0;

    template <typename Archive>
    void save(Archive& ar, unsigned) const
    {
        ++(ar.is_preprocessing() ? preprocessing_saves : saves);
        ar << value;
    }

    template <typename Archive>
    void load(Archive& ar, unsigned)
    {
        ar >> value;
    }

    HPX_SERIALIZATION_SPLIT_MEMBER()
};

std::int32_t add_counted(counted c, std::int32_t b)
{
    return c.value + b;
}
HPX_PLAIN_ACTION(add_counted)

// counted as well, but saving it never needs the preprocessing pass
struct counted_plain : counted
{
};

template <>
struct hpx::traits::needs_preprocessing<counted_plain> : std::false_type
{
};

std::int32_t add_counted_plain(counted_plain c, std::int32_t b)
{
    return c.value + b;
}
HPX_PLAIN_ACTION(add_counted_plain)

// counted_plain with ids: the parcel needs the preprocessing pass only if
// one of the ids isn't unmanaged
std::int32_t add_counted_ids(
    counted_plain c, std::vector<hpx::id_type> const& ids)
{
    return c.value + static_cast<std::int32_t>(ids.size());
}
HPX_PLAIN_ACTION(add_counted_ids)

///////////////////////////////////////////////////////////////////////////////
// throws once from a save that no preprocessing save of the same value came
// before, which only happens in the one-pass encode: the usual path runs the
// preprocessing pass first
std::atomic<bool> throw_armed(false);
std::atomic<int> thrown(0);

struct throws_once
{
    std::int32_t value = 0;
    mutable bool preprocessed = false;

    template <typename Archive>
    void save(Archive& ar, unsigned) const
    {
        if (ar.is_preprocessing())
        {
            preprocessed = true;
        }
        else if (!preprocessed && throw_armed.exchange(false))
        {
            ++thrown;
            throw std::runtime_error("throws_once: thrown from save");
        }
        ar << value;
    }

    template <typename Archive>
    void load(Archive& ar, unsigned)
    {
        ar >> value;
    }

    HPX_SERIALIZATION_SPLIT_MEMBER()
};

template <>
struct hpx::traits::needs_preprocessing<throws_once> : std::false_type
{
};

std::int32_t add_throws_once(throws_once c, std::int32_t b)
{
    return c.value + b;
}
HPX_PLAIN_ACTION(add_throws_once)

///////////////////////////////////////////////////////////////////////////////
struct value_server : hpx::components::component_base<value_server>
{
    std::int32_t get_value() const
    {
        return 42;
    }

    HPX_DEFINE_COMPONENT_ACTION(value_server, get_value)
};

using server_type = hpx::components::component<value_server>;
HPX_REGISTER_COMPONENT(server_type, value_server)

using get_value_action = value_server::get_value_action;
HPX_REGISTER_ACTION_DECLARATION(get_value_action)
HPX_REGISTER_ACTION(get_value_action)

// receives a managed id_type as an argument and uses it
std::int32_t call_through(hpx::id_type const& id)
{
    return hpx::async<get_value_action>(id).get();
}
HPX_PLAIN_ACTION(call_through)

///////////////////////////////////////////////////////////////////////////////
// what the actions report to the parcel
static_assert(!hpx::traits::needs_preprocessing_v<hpx::naming::gid_type>);
static_assert(hpx::traits::needs_preprocessing_v<hpx::id_type>);

// asks as the parcel does, through base_action, for an action with the
// given arguments
template <typename Action, typename... Ts>
bool action_needs_preprocessing(Ts&&... vs)
{
    hpx::actions::transfer_action<Action> action(std::forward<Ts>(vs)...);
    hpx::actions::base_action const& base = action;
    return base.needs_preprocessing();
}

void test_action_needs_preprocessing()
{
    HPX_TEST(!action_needs_preprocessing<add_action>());
    HPX_TEST(!action_needs_preprocessing<add_counted_plain_action>());
    HPX_TEST(action_needs_preprocessing<add_counted_action>());
    HPX_TEST(action_needs_preprocessing<add_future_action>());

    // the answer depends on the id: an empty or unmanaged one is saved as it
    // is, a managed one splits its credit in the preprocessing pass
    HPX_TEST(!action_needs_preprocessing<call_through_action>());
    HPX_TEST(
        !action_needs_preprocessing<call_through_action>(hpx::find_here()));
    HPX_TEST(action_needs_preprocessing<call_through_action>(
        hpx::components::new_<value_server>(hpx::find_here()).get()));
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    test_action_needs_preprocessing();

    hpx::id_type there = hpx::find_here();
    bool const remote = hpx::get_num_localities(hpx::launch::sync) > 1;
    if (remote)
    {
        there = hpx::find_remote_localities()[0];
    }

    // one parcel at a time; a parcel is still queued (and takes the usual
    // path) if the destination is busy with the previous send when it is
    // put: its result can arrive before the sender has released the
    // destination (the mailbox based parcelports, GASNet and OpenSHMEM)
    if (remote)
    {
        for (std::int32_t i = 0; i != 20; ++i)
        {
            HPX_TEST_EQ(
                hpx::async<add_counted_action>(there, counted{i}, 1).get(),
                i + 1);
        }

        HPX_TEST_EQ(saves.load(), 20);
        if (vm.count("fast-path") != 0)
        {
            HPX_TEST_LT(preprocessing_saves.load(), 20);
        }
        else if (hpx::get_config_entry("hpx.parcel.fast_path", "-1") != "1")
        {
            HPX_TEST_EQ(preprocessing_saves.load(), saves.load());
        }

        // a type that needs no preprocessing takes the fast path without
        // the setting (again only some of the parcels must skip the
        // preprocessing pass)
        saves = 0;
        preprocessing_saves = 0;
        for (std::int32_t i = 0; i != 20; ++i)
        {
            counted_plain c;
            c.value = i;
            HPX_TEST_EQ(
                hpx::async<add_counted_plain_action>(there, c, 1).get(), i + 1);
        }

        HPX_TEST_EQ(saves.load(), 20);
        if (vm.count("fast-path") != 0 || vm.count("plain-fast-path") != 0)
        {
            HPX_TEST_LT(preprocessing_saves.load(), 20);
        }
        else if (vm.count("no-fast-path") != 0)
        {
            HPX_TEST_EQ(preprocessing_saves.load(), 20);
        }

        // the same with ids: the localities' ids are unmanaged, so these
        // parcels take the fast path as well (the answer for the values of
        // the arguments)
        saves = 0;
        preprocessing_saves = 0;
        std::vector<hpx::id_type> const unmanaged{hpx::find_here(), there};
        for (std::int32_t i = 0; i != 20; ++i)
        {
            counted_plain c;
            c.value = i;
            HPX_TEST_EQ(
                hpx::async<add_counted_ids_action>(there, c, unmanaged).get(),
                i + 2);
        }

        HPX_TEST_EQ(saves.load(), 20);
        if (vm.count("fast-path") != 0 || vm.count("plain-fast-path") != 0)
        {
            HPX_TEST_LT(preprocessing_saves.load(), 20);
        }
        else if (vm.count("no-fast-path") != 0)
        {
            HPX_TEST_EQ(preprocessing_saves.load(), 20);
        }

        // a managed id splits its credit in the preprocessing pass: every
        // parcel takes it (more than once if it waits for a split). With the
        // fast path forced on, a parcel first tries the single pass, which
        // saves counted_plain before the id gives up, and then takes both
        // passes: up to two saves for each parcel
        saves = 0;
        preprocessing_saves = 0;
        std::vector<hpx::id_type> const managed{
            hpx::components::new_<value_server>(there).get()};
        for (std::int32_t i = 0; i != 20; ++i)
        {
            counted_plain c;
            c.value = i;
            HPX_TEST_EQ(
                hpx::async<add_counted_ids_action>(there, c, managed).get(),
                i + 1);
        }

        if (vm.count("fast-path") != 0)
        {
            HPX_TEST_LTE(20, saves.load());
            HPX_TEST_LTE(saves.load(), 40);
        }
        else
        {
            HPX_TEST_EQ(saves.load(), 20);
        }
        HPX_TEST_LTE(20, preprocessing_saves.load());

        // a save that throws in the one-pass encode: the parcel takes the
        // usual path, the caller sees no exception; the save throws in the
        // first of the parcels that takes the fast path. A parcel put while
        // the destination is still busy doesn't, so each send waits a little
        // for the sender to release the destination, and the sends go on
        // until the save has thrown (or 1000 sends didn't make it throw)
        bool const expect_throw =
            vm.count("fast-path") != 0 || vm.count("plain-fast-path") != 0;
        throw_armed = true;
        for (std::int32_t i = 0;
            i < 20 || (expect_throw && thrown.load() == 0 && i < 1000); ++i)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(1));

            throws_once c;
            c.value = i;
            HPX_TEST_EQ(
                hpx::async<add_throws_once_action>(there, c, 1).get(), i + 1);
        }

        if (expect_throw)
        {
            HPX_TEST_EQ(thrown.load(), 1);
        }
        else if (vm.count("no-fast-path") != 0)
        {
            HPX_TEST_EQ(thrown.load(), 0);
        }
        throw_armed = false;
    }

    // plain values: no stop
    {
        std::vector<hpx::future<std::int32_t>> results;
        for (std::int32_t i = 0; i != 100; ++i)
        {
            results.push_back(hpx::async<add_action>(there, i, 1));
        }
        for (std::int32_t i = 0; i != 100; ++i)
        {
            HPX_TEST_EQ(results[i].get(), i + 1);
        }
    }

    // a ready future: no stop
    {
        hpx::shared_future<std::int32_t> f = hpx::make_ready_future(7);
        HPX_TEST_EQ(hpx::async<add_future_action>(there, f, 1).get(), 8);
    }

    // a future that is not ready: the encode stops, the parcel waits
    {
        hpx::promise<std::int32_t> p;
        hpx::shared_future<std::int32_t> f = p.get_future();

        hpx::future<std::int32_t> result =
            hpx::async<add_future_action>(there, f, 1);

        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        HPX_TEST(!result.is_ready());

        p.set_value(41);
        HPX_TEST_EQ(result.get(), 42);
    }

    // a managed id_type as an argument: the encode stops before the credit
    // split; 64 sends use up the credits, so later splits ask AGAS
    {
        hpx::id_type id = hpx::components::new_<value_server>(there).get();

        std::vector<hpx::future<std::int32_t>> results;
        for (int i = 0; i != 64; ++i)
        {
            results.push_back(hpx::async<call_through_action>(there, id));
        }
        for (auto& r : results)
        {
            HPX_TEST_EQ(r.get(), 42);
        }

        // the object is still reachable with the id that was split
        HPX_TEST_EQ(hpx::async<get_value_action>(id).get(), 42);
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_commandline.add_options()
        ("fast-path", "expect the fast path to send the single parcels")
        ("plain-fast-path", "expect the fast path to send the single parcels "
            "that need no preprocessing")
        ("no-fast-path", "expect no single parcel to skip the preprocessing "
            "pass")
        ;
    // clang-format on

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;

    HPX_TEST_EQ_MSG(hpx::init(argc, argv, init_args), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
#endif
