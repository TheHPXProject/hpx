//  Copyright (c) 2026 Anshuman Agrawal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// In an optimistic archive, a save that needs the preprocessing pass (a
// managed id_type, a future or task_group that is not ready, data a device
// conduit would move) marks the archive and saves nothing, with no side
// effect. Everything else saves as usual.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/experimental/task_group.hpp>
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/components.hpp>
#include <hpx/modules/lcos_local.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <list>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// A component, to get an id_type that is managed
struct test_server : hpx::components::component_base<test_server>
{
};

using test_server_type = hpx::components::component<test_server>;
HPX_REGISTER_COMPONENT(test_server_type, test_server)

///////////////////////////////////////////////////////////////////////////////
// Save t into an optimistic archive. Returns true if a save asked for the
// preprocessing pass. The preprocessing archive has the side effects that the
// skipped saves must not do (splitting credits, running deferred futures).
template <typename T>
bool defers_in(hpx::serialization::output_archive& ar, T& t)
{
    ar.enable_optimistic_save();
    ar << t;
    ar.flush();
    if (ar.needs_await())
    {
        // nothing waits for a future or splits a credit
        using hpx::serialization::detail::preprocess_futures;
        using hpx::serialization::detail::preprocess_gid_types;
        HPX_TEST(ar.try_get_extra_data<preprocess_futures>() == nullptr);
        HPX_TEST(ar.try_get_extra_data<preprocess_gid_types>() == nullptr);
    }
    return ar.needs_await();
}

template <typename T>
bool defers(T& t, std::vector<char>* out = nullptr)
{
    std::vector<char> buffer;
    hpx::serialization::output_archive ar(buffer);
    bool const asked = defers_in(ar, t);
    if (out != nullptr)
    {
        *out = HPX_MOVE(buffer);
    }
    return asked;
}

template <typename T>
bool defers_preprocessing(T& t)
{
    hpx::serialization::detail::preprocess_container data;
    hpx::serialization::output_archive ar(data);
    return defers_in(ar, t);
}

template <typename T>
std::vector<char> save(T& t)
{
    std::vector<char> buffer;
    hpx::serialization::output_archive ar(buffer);
    ar << t;
    ar.flush();
    return buffer;
}

std::vector<char> save_nothing()
{
    std::vector<char> buffer;
    hpx::serialization::output_archive ar(buffer);
    ar.flush();
    return buffer;
}

// saves one zero-copy chunk
struct chunk
{
    std::vector<char> const* data = nullptr;
    hpx::serialization::chunk_memory memory =
        hpx::serialization::chunk_memory::host;
    bool may_arrive_later = false;

    template <typename Archive>
    void save(Archive& ar, unsigned) const
    {
        ar.save_binary_chunk(
            hpx::serialization::detail::fundamental_types::none, data->data(),
            data->size(), memory, may_arrive_later);
    }

    template <typename Archive>
    void load(Archive&, unsigned)
    {
    }

    HPX_SERIALIZATION_SPLIT_MEMBER()
};

// Save c into an archive with the flags a device conduit adds, without its
// transport, as the fast path does. Returns true if the save asked for the
// preprocessing pass, which then saved nothing.
bool defers_with_flags(chunk const& c, hpx::serialization::archive_flags flags,
    bool optimistic = true)
{
    std::vector<char> buffer;
    std::vector<hpx::serialization::serialization_chunk> chunks;
    hpx::serialization::output_archive ar(buffer, flags, &chunks, nullptr, 128);
    if (optimistic)
    {
        ar.enable_optimistic_save();
    }
    std::size_t const before = ar.bytes_written();
    std::size_t const chunks_before = chunks.size();
    ar << c;
    if (ar.needs_await())
    {
        HPX_TEST_EQ(ar.bytes_written(), before);
        HPX_TEST_EQ(chunks.size(), chunks_before);
    }
    ar.flush();
    return ar.needs_await();
}

///////////////////////////////////////////////////////////////////////////////
void test_plain_data()
{
    // the mode is not saved, so it does not change the bytes
    std::vector<double> data{1.0, 2.0, 3.0};
    std::vector<char> optimistic;
    HPX_TEST(!defers(data, &optimistic));
    HPX_TEST(optimistic == save(data));

    HPX_TEST(!defers_preprocessing(data));

    std::string text("no futures here");
    HPX_TEST(!defers(text));
    HPX_TEST(!defers_preprocessing(text));
}

void test_futures()
{
    hpx::future<int> ready = hpx::make_ready_future(42);
    HPX_TEST(!defers(ready));
    HPX_TEST(!defers_preprocessing(ready));

    hpx::promise<int> p;
    hpx::future<int> pending = p.get_future();
    std::vector<char> skipped;
    HPX_TEST(defers(pending, &skipped));
    HPX_TEST(defers_preprocessing(pending));

    // the skipped save wrote nothing
    HPX_TEST(skipped == save_nothing());

    // the skipped save left the future as it was
    HPX_TEST(pending.valid());
    HPX_TEST(!pending.is_ready());
    p.set_value(43);
    HPX_TEST_EQ(pending.get(), 43);

    // a pending future after some data that is saved already
    hpx::promise<int> q;
    std::vector<hpx::future<int>> futures;
    futures.push_back(hpx::make_ready_future(1));
    futures.push_back(q.get_future());
    HPX_TEST(defers(futures));

    // a pending future first, then ready ones
    hpx::promise<int> r;
    std::vector<hpx::future<int>> pending_first;
    pending_first.push_back(r.get_future());
    pending_first.push_back(hpx::make_ready_future(3));
    pending_first.push_back(hpx::make_ready_future(4));
    HPX_TEST(defers(pending_first));
    HPX_TEST(defers_preprocessing(pending_first));
    r.set_value(5);
    HPX_TEST(!defers(pending_first));

    q.set_value(2);
    HPX_TEST(!defers(futures));

    // reset() of the archive clears needs_await
    hpx::promise<int> t;
    hpx::future<int> pending_reset = t.get_future();
    std::vector<char> buffer;
    hpx::serialization::output_archive ar(buffer);
    HPX_TEST(defers_in(ar, pending_reset));
    ar.reset();
    HPX_TEST(!ar.needs_await());
    // reset() keeps the mode
    HPX_TEST(ar.defer_to_preprocessing());
    t.set_value(6);

    // an archive that is not optimistic does not defer
    std::vector<char> plain_buffer;
    hpx::serialization::output_archive plain(plain_buffer);
    HPX_TEST(!plain.defer_to_preprocessing());
    HPX_TEST(!plain.needs_await());

    // the preprocessing pass runs a deferred future, the skipped save does not
    bool ran = false;
    hpx::future<int> deferred = hpx::async(hpx::launch::deferred, [&ran]() {
        ran = true;
        return 44;
    });
    HPX_TEST(defers_preprocessing(deferred));
    HPX_TEST(!ran);
    HPX_TEST_EQ(deferred.get(), 44);
    HPX_TEST(ran);
}

void test_task_group()
{
    hpx::promise<void> p;
    hpx::shared_future<void> release = p.get_future().share();

    hpx::experimental::task_group tg;
    tg.run([release]() { release.get(); });
    HPX_TEST(defers(tg));
    HPX_TEST(defers_preprocessing(tg));

    p.set_value();
    tg.wait();
    HPX_TEST(!defers(tg));
}

// saves an id_type through its own serialize: its specialization (the
// primary template) has no call
struct id_holder
{
    hpx::id_type id;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & id;
    }
};

std::int64_t get_credit(hpx::id_type const& id)
{
    return hpx::naming::detail::get_credit_from_gid(id.get_gid());
}

void test_ids()
{
    hpx::id_type here = hpx::find_here();
    HPX_TEST(
        here.get_management_type() == hpx::id_type::management_type::unmanaged);
    HPX_TEST(!defers(here));
    HPX_TEST(!defers_preprocessing(here));

    hpx::id_type managed = hpx::new_<test_server>(hpx::find_here()).get();
    HPX_TEST(managed.get_management_type() ==
        hpx::id_type::management_type::managed);

    // the preprocessing pass splits the credit, the skipped save does not
    std::int64_t const credit = get_credit(managed);
    HPX_TEST(credit != 0);
    HPX_TEST(defers(managed));
    HPX_TEST(defers_preprocessing(managed));
    HPX_TEST_EQ(get_credit(managed), credit);

    // the real pass moves all credits of this id, the skipped save does not
    hpx::id_type move_credit(
        hpx::naming::detail::split_credits_for_gid(managed.get_gid()),
        hpx::id_type::management_type::managed_move_credit);
    std::int64_t const moved = get_credit(move_credit);
    HPX_TEST(moved != 0);
    HPX_TEST(defers(move_credit));
    HPX_TEST_EQ(get_credit(move_credit), moved);

    // the answer for a value: only ids that aren't unmanaged need the
    // preprocessing pass, and the containers ask their elements
    using hpx::traits::needs_preprocessing_for;
    HPX_TEST(!needs_preprocessing_for(here));
    HPX_TEST(needs_preprocessing_for(managed));
    HPX_TEST(needs_preprocessing_for(move_credit));
    HPX_TEST(!needs_preprocessing_for(hpx::id_type()));

    std::vector<hpx::id_type> ids{here, here};
    HPX_TEST(!needs_preprocessing_for(ids));
    ids.push_back(managed);
    HPX_TEST(needs_preprocessing_for(ids));

    HPX_TEST(!needs_preprocessing_for(hpx::tuple<int, hpx::id_type>(1, here)));
    HPX_TEST(
        needs_preprocessing_for(hpx::tuple<int, hpx::id_type>(1, managed)));
    HPX_TEST(
        !needs_preprocessing_for(std::pair<bool, hpx::id_type>(true, here)));
    HPX_TEST(needs_preprocessing_for(
        std::tuple<std::string, hpx::id_type>(std::string("x"), managed)));
    HPX_TEST(!needs_preprocessing_for(hpx::optional<hpx::id_type>()));
    HPX_TEST(!needs_preprocessing_for(hpx::optional<hpx::id_type>(here)));
    HPX_TEST(needs_preprocessing_for(hpx::optional<hpx::id_type>(managed)));
    HPX_TEST(
        !needs_preprocessing_for(hpx::tuple<std::vector<hpx::id_type>, int>(
            std::vector<hpx::id_type>{here}, 2)));

    // the other containers ask their elements too
    HPX_TEST(!needs_preprocessing_for(std::map<int, hpx::id_type>{{1, here}}));
    HPX_TEST(needs_preprocessing_for(
        std::map<int, hpx::id_type>{{1, here}, {2, managed}}));
    HPX_TEST(!needs_preprocessing_for(
        std::unordered_map<int, hpx::id_type>{{1, here}}));
    HPX_TEST(needs_preprocessing_for(
        std::unordered_multimap<int, hpx::id_type>{{1, managed}}));
    HPX_TEST(!needs_preprocessing_for(std::list<hpx::id_type>{here}));
    HPX_TEST(needs_preprocessing_for(std::deque<hpx::id_type>{here, managed}));
    HPX_TEST(!needs_preprocessing_for(std::set<hpx::id_type>{here}));
    HPX_TEST(
        !needs_preprocessing_for(std::array<hpx::id_type, 2>{{here, here}}));
    HPX_TEST(
        needs_preprocessing_for(std::array<hpx::id_type, 2>{{here, managed}}));
    HPX_TEST(!needs_preprocessing_for(std::variant<int, hpx::id_type>(here)));
    HPX_TEST(needs_preprocessing_for(std::variant<int, hpx::id_type>(managed)));
    HPX_TEST(!needs_preprocessing_for(std::variant<int, hpx::id_type>(3)));
    HPX_TEST(!needs_preprocessing_for(
        std::map<std::string, std::vector<hpx::id_type>>{{"a", {here}}}));

    // a type without a call answers for its type, whatever its values
    HPX_TEST(needs_preprocessing_for(id_holder{here}));

    // types that never need the pass, at compile time too
    static_assert(!needs_preprocessing_for(42));
    static_assert(!needs_preprocessing_for(std::pair<int, double>(1, 2.0)));
}

// The data a device conduit would move: its transport would start the
// transfer during the save, so an optimistic save stops there.
void test_device_transport()
{
    using hpx::serialization::archive_flags;
    using hpx::serialization::chunk_memory;
    namespace detail = hpx::serialization::detail;

    // one threshold per destination class (the same node or not), both the
    // same here
    std::size_t const threshold_same_node =
        detail::host_transport_threshold(true);
    std::size_t const threshold_other_nodes =
        detail::host_transport_threshold(false);
    detail::set_host_transport_threshold(true, 1024);
    detail::set_host_transport_threshold(false, 1024);

    std::vector<char> const large(4096, 'x');
    std::vector<char> const small_data(512, 'x');

    archive_flags const transport = archive_flags::enable_device_transport |
        archive_flags::enable_device_chunks;
    archive_flags const host_transport =
        transport | archive_flags::enable_host_transport;
    archive_flags const host_pending =
        transport | archive_flags::host_transport_pending;

    // device memory
    chunk const device{&large, chunk_memory::device};
    HPX_TEST(defers_with_flags(device, transport));
    HPX_TEST(!defers_with_flags(device, transport, false));

    chunk const device_small{&small_data, chunk_memory::device};
    HPX_TEST(defers_with_flags(device_small, transport));

    // a large host chunk whose object allows it: the transport moves it, or
    // is told that it isn't ready yet
    chunk const host{&large, chunk_memory::host, true};
    HPX_TEST(defers_with_flags(host, host_transport));
    HPX_TEST(defers_with_flags(host, host_pending));
    HPX_TEST(!defers_with_flags(host, transport));
    HPX_TEST(!defers_with_flags(host, host_transport, false));
    HPX_TEST(!defers_with_flags(host, host_pending, false));

    // host chunks the transport doesn't move
    chunk const host_small{&small_data, chunk_memory::host, true};
    HPX_TEST(!defers_with_flags(host_small, host_transport));
    HPX_TEST(!defers_with_flags(host_small, host_pending));

    chunk const host_in_place{&large, chunk_memory::host, false};
    HPX_TEST(!defers_with_flags(host_in_place, host_transport));
    HPX_TEST(!defers_with_flags(host_in_place, host_pending));

    // no device conduit
    HPX_TEST(!defers_with_flags(host, archive_flags::no_archive_flags));

    detail::set_host_transport_threshold(true, threshold_same_node);
    detail::set_host_transport_threshold(false, threshold_other_nodes);
}

int hpx_main()
{
    test_plain_data();
    test_futures();
    test_task_group();
    test_ids();
    test_device_transport();
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#endif
