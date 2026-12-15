//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Sends messages with the connections and queues of the mailbox parcelports
// through a mailbox in local memory, and damages some of the pages on the way.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/errors.hpp>
#include <hpx/modules/parcelport_mailbox.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/parcelset/parcel_buffer.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

namespace mailbox = hpx::parcelset::policies::mailbox;

////////////////////////////////////////////////////////////////////////////////
// The memory of all localities.
struct network
{
    network(std::size_t num_pes, std::size_t slots, std::size_t mtu)
      : num_pes(num_pes)
      , slots(slots)
      , mtu(mtu)
      , pages(num_pes * num_pes * slots * mtu)
      , produced(num_pes * num_pes)
      , consumed(num_pes * num_pes)
    {
    }

    unsigned char* page(std::size_t src, std::size_t dst, std::size_t n)
    {
        return pages.data() + ((src * num_pes + dst) * slots + n % slots) * mtu;
    }

    std::size_t num_pes;
    std::size_t slots;
    std::size_t mtu;
    std::vector<unsigned char> pages;
    std::vector<std::uint32_t> produced;    // [src * num_pes + dst]
    std::vector<std::uint32_t> consumed;
};

// The mailbox of one locality. delay: how many calls it takes until a batch or
// a returned credit is seen to have completed.
class test_mailbox
{
public:
    test_mailbox(network& net, std::size_t my_pe, int delay)
      : net_(net)
      , my_pe_(my_pe)
      , delay_(delay)
      , tx_(net.num_pes * net.slots * net.mtu)
      , sending_(net.num_pes)
      , returning_(net.num_pes)
      , taken_(net.num_pes)
    {
    }

    std::size_t num_pes() const noexcept
    {
        return net_.num_pes;
    }
    std::size_t my_pe() const noexcept
    {
        return my_pe_;
    }
    std::size_t mtu() const noexcept
    {
        return net_.mtu;
    }
    static constexpr bool checksum_enabled() noexcept
    {
        return true;
    }
    std::uint64_t next_message_id() noexcept
    {
        return ++message_id_;
    }

    // sending
    bool send_ready(std::size_t dst) noexcept
    {
        return sending_[dst] == 0 || --sending_[dst] == 0;
    }

    std::size_t send_credits(std::size_t dst) noexcept
    {
        if (!send_ready(dst))
            return 0;
        std::size_t const w = my_pe_ * net_.num_pes + dst;
        return net_.slots - (net_.produced[w] - net_.consumed[w]);
    }

    unsigned char* tx_page_at(std::size_t dst, std::size_t k) noexcept
    {
        std::size_t const n = net_.produced[my_pe_ * net_.num_pes + dst] + k;
        return tx_.data() + (dst * net_.slots + n % net_.slots) * net_.mtu;
    }

    class page_batch
    {
    public:
        page_batch(test_mailbox& m, std::size_t dst) noexcept
          : m_(m)
          , dst_(dst)
        {
        }

        void put_page(std::size_t k, std::size_t count) noexcept
        {
            std::size_t const n =
                m_.net_.produced[m_.my_pe_ * m_.net_.num_pes + dst_] + k;
            HPX_TEST_LTE(count, m_.net_.mtu);
            std::memcpy(m_.net_.page(m_.my_pe_, dst_, n),
                m_.tx_page_at(dst_, k), count);
        }

        void publish(std::size_t n) noexcept
        {
            m_.net_.produced[m_.my_pe_ * m_.net_.num_pes + dst_] +=
                static_cast<std::uint32_t>(n);
            m_.sending_[dst_] = m_.delay_;
        }

    private:
        test_mailbox& m_;
        std::size_t dst_;
    };

    // receiving
    bool credit_ready(std::size_t src) noexcept
    {
        return returning_[src] == 0 || --returning_[src] == 0;
    }

    bool page_ready(std::size_t src) const noexcept
    {
        return net_.produced[src * net_.num_pes + my_pe_] != taken_[src];
    }

    int try_detect_pe_notification(std::size_t, std::size_t) noexcept
    {
        for (std::size_t i = 0; i != net_.num_pes; ++i)
        {
            std::size_t const src = scan_++ % net_.num_pes;
            if (page_ready(src))
                return static_cast<int>(src);
        }
        return -1;
    }

    unsigned char const* peek_page(std::size_t src) noexcept
    {
        if (!credit_ready(src) || !page_ready(src))
            return nullptr;
        return net_.page(src, my_pe_, taken_[src]);
    }

    // the credit is returned by flush_credits only, or the sender gets stuck
    void release_page(std::size_t src) noexcept
    {
        ++taken_[src];
        returning_[src] = delay_;
    }

    void flush_credits(std::size_t src) noexcept
    {
        net_.consumed[src * net_.num_pes + my_pe_] = taken_[src];
    }

private:
    network& net_;
    std::size_t my_pe_;
    int delay_;
    std::vector<unsigned char> tx_;
    std::vector<int> sending_;
    std::vector<int> returning_;
    std::vector<std::uint32_t> taken_;
    std::uint64_t message_id_ = 0;
    std::size_t scan_ = 0;
};

class test_locality
{
public:
    test_locality() = default;
    explicit test_locality(std::int32_t rank) noexcept
      : rank_(rank)
    {
    }

    std::int32_t rank() const noexcept
    {
        return rank_;
    }
    static constexpr char const* type() noexcept
    {
        return "test";
    }
    explicit operator bool() const noexcept
    {
        return rank_ != -1;
    }

    void save(hpx::serialization::output_archive& ar) const
    {
        ar << rank_;
    }
    void load(hpx::serialization::input_archive& ar)
    {
        ar >> rank_;
    }

private:
    friend bool operator==(
        test_locality const& lhs, test_locality const& rhs) noexcept
    {
        return lhs.rank_ == rhs.rank_;
    }
    friend bool operator<(
        test_locality const& lhs, test_locality const& rhs) noexcept
    {
        return lhs.rank_ < rhs.rank_;
    }
    friend std::ostream& operator<<(
        std::ostream& os, test_locality const& loc) noexcept
    {
        return os << loc.rank_;
    }

    std::int32_t rank_ = -1;
};

// The two parcelports use one of the two policies each.
template <bool Drain>
struct test_policy
{
    using mailbox_type = test_mailbox;
    using locality_type = test_locality;

    static constexpr char const* name = "test";
    static constexpr char const* verbose_variable = "HPX_TEST_PP_VERBOSE";
    static constexpr bool drain_all_pages = Drain;
    static constexpr bool deferred_dispatch = Drain;
    static constexpr bool needs_poll = !Drain;

    static void poll() noexcept
    {
        ++num_polls;
    }
    inline static int num_polls = 0;

    // There is no runtime that could run parcels: the messages are received
    // and then dropped.
    inline static std::atomic<bool> discard_received{true};
};

struct test_parcelport
{
    test_mailbox& get_mailboxes() noexcept
    {
        return mailboxes;
    }

    // what decoding parcels needs
    static constexpr bool allow_zero_copy_receive_optimizations() noexcept
    {
        return true;
    }
    static constexpr bool receives_device_memory() noexcept
    {
        return false;
    }
    template <typename... Ts>
    void add_received_data(Ts&&...) noexcept
    {
    }

    test_mailbox& mailboxes;
};

////////////////////////////////////////////////////////////////////////////////
using buffer_type = hpx::parcelset::parcel_buffer<>;

std::vector<char> zero_copy_data(10000, 'z');

// A message of size bytes, plus zero-copy chunks of the given sizes.
buffer_type make_message(
    std::size_t size, std::vector<std::size_t> const& chunks = {})
{
    buffer_type buffer(std::vector<char>(size, 'd'));
    for (std::size_t const chunk : chunks)
    {
        buffer.chunks_.push_back(hpx::serialization::create_pointer_chunk(
            zero_copy_data.data(), chunk));
        buffer.transmission_chunks_.emplace_back(0, chunk);
    }
    buffer.num_chunks_ = std::make_pair(
        static_cast<std::uint32_t>(chunks.size()), std::uint32_t(0));
    return buffer;
}

// the counts and the table of the chunks precede the data
std::size_t num_pages(std::size_t size, std::size_t mtu,
    std::vector<std::size_t> const& chunks = {})
{
    std::size_t bytes = size + 3 * sizeof(std::uint32_t);
    for (std::size_t const chunk : chunks)
        bytes += chunk + sizeof(buffer_type::transmission_chunk_type);
    std::size_t const payload = mtu - mailbox::header_size;
    return (bytes + payload - 1) / payload;
}

// Two localities, locality 0 sends to locality 1.
template <typename Policy>
struct fixture
{
    using sender_type = mailbox::sender<Policy>;
    using receiver_connection_type =
        mailbox::receiver_connection<Policy, test_parcelport>;

    fixture(std::size_t slots, std::size_t mtu, int delay)
      : net(2, slots, mtu)
      , mailboxes0(net, 0, delay)
      , mailboxes1(net, 1, delay)
      , pp{mailboxes1}
      , sender(&mailboxes0)
    {
    }

    void send(buffer_type buffer)
    {
        auto connection = sender.create_connection(1);
        connection->buffer_ = std::move(buffer);
        connection->async_write(
            [this](
                hpx::error_code const& ec) { ++(ec ? num_failed : num_sent); },
            nullptr);
        sender.add(connection);
    }

    // Receive one message, returns whether it has arrived.
    bool receive()
    {
        receiver_connection_type connection(0, mailboxes1, &pp);
        for (int i = 0; i != 10000; ++i)
        {
            sender.background_work();
            if (connection.receive())
            {
                connection.dispatch_received();
                return !connection.failed();
            }
        }
        HPX_TEST_MSG(false, "the message was never completed");
        return false;
    }

    // Send what fits into the mailbox.
    void fill()
    {
        for (int i = 0; i != 100; ++i)
            sender.background_work();
    }

    // everything was received, and the sender knows about that
    void check_idle()
    {
        fill();
        HPX_TEST(!sender.has_pending());
        HPX_TEST(!sender.busy(1));
        HPX_TEST(!mailboxes1.page_ready(0));
        HPX_TEST_EQ(net.produced[1], net.consumed[1]);
    }

    network net;
    test_mailbox mailboxes0;
    test_mailbox mailboxes1;
    test_parcelport pp;
    sender_type sender;
    int num_sent = 0;
    int num_failed = 0;
};

constexpr std::size_t mtu = 256;
constexpr std::size_t payload = mtu - mailbox::header_size;

////////////////////////////////////////////////////////////////////////////////
template <typename Policy>
void test_sizes(std::size_t slots, int delay)
{
    fixture<Policy> f(slots, mtu, delay);

    int messages = 0;
    std::size_t pages = 0;
    auto check = [&](std::size_t size, std::vector<std::size_t> chunks = {}) {
        f.send(make_message(size, chunks));
        HPX_TEST(f.receive());
        f.check_idle();
        pages += num_pages(size, mtu, chunks);
        HPX_TEST_EQ(f.num_sent, ++messages);
        HPX_TEST_EQ(std::size_t(f.net.produced[1]), pages);
    };

    // the counts take 12 bytes
    for (std::size_t const size : {std::size_t(1), payload - 13, payload - 12,
             payload - 11, 2 * payload - 12, 2 * payload - 11, 50 * payload})
    {
        check(size);
    }

    check(1, {1});
    check(100, {payload, 0, 3 * payload + 1});
    check(5 * payload, {10000, 10, 0});
    check(100, std::vector<std::size_t>(100, 5));    // table of several pages

    HPX_TEST_EQ(f.num_failed, 0);
}

// The message with the damaged page is lost, the ones around it are not.
template <typename Policy, typename F>
void test_damaged(int delay, std::size_t page, F&& damage)
{
    constexpr std::size_t size = 4 * payload;    // 5 pages
    HPX_TEST_EQ(num_pages(size, mtu), std::size_t(5));

    fixture<Policy> f(8, mtu, delay);
    f.send(make_message(1));
    f.send(make_message(size));
    f.send(make_message(size));
    f.send(make_message(1));
    f.fill();

    unsigned char* p = f.net.page(0, 1, 1 + page);
    mailbox::message_header header;
    std::memcpy(&header, p, sizeof(header));
    HPX_TEST_EQ(std::size_t(header.chunk_index), page);
    damage(header, p + mailbox::header_size);
    std::memcpy(p, &header, sizeof(header));

    HPX_TEST(f.receive());
    HPX_TEST(!f.receive());
    HPX_TEST(f.receive());
    HPX_TEST(f.receive());
    f.check_idle();
    HPX_TEST_EQ(f.num_sent, 4);
}

template <typename Policy>
void test_damaged_pages(int delay)
{
    using header_type = mailbox::message_header;

    for (std::size_t page = 0; page != 5; ++page)
    {
        test_damaged<Policy>(delay, page,
            [](header_type&, unsigned char* data) { data[3] ^= 0x10; });
        test_damaged<Policy>(delay, page,
            [](header_type& h, unsigned char*) { h.checksum ^= 1; });
    }

    // The number of pages to skip must not depend on the damaged header. The
    // first page of a message is the only one that tells.
    for (std::size_t page = 1; page != 5; ++page)
    {
        test_damaged<Policy>(delay, page,
            [](header_type& h, unsigned char*) { h.num_chunks = 1000; });
        test_damaged<Policy>(
            delay, page, [](header_type& h, unsigned char*) { h = {}; });
        test_damaged<Policy>(delay, page, [](header_type& h, unsigned char*) {
            h.chunk_index = h.chunk_index == 4 ? 0 : 4;
        });
    }
}

// The counts at the beginning of a message don't fit its size.
template <typename Policy>
void test_bad_counts(int delay)
{
    using counts_type = std::array<std::uint32_t, 3>;
    for (counts_type const counts : {
             counts_type{{0, 0, 1000}},    // table longer than the message
             counts_type{{0, 0, 0xFFFFFFFF}},    // more than is allowed
             counts_type{{2, 0, 1}},             // more chunks than entries
             counts_type{{1, 0, 1}}    // chunk longer than the message
         })
    {
        test_damaged<Policy>(
            delay, 0, [&](mailbox::message_header& h, unsigned char* data) {
                std::memcpy(data, counts.data(), sizeof(counts));
                h.checksum = mailbox::page_checksum(data, payload);
            });
    }
}

// Messages that need too many pages aren't sent, the handler gets an error.
template <typename Policy>
void test_too_large()
{
    constexpr std::size_t small_mtu = mailbox::header_size + 16;
    fixture<Policy> f(8, small_mtu, 0);

    f.send(make_message(mailbox::max_message_chunks * 16));
    f.fill();
    HPX_TEST_EQ(f.num_failed, 1);
    HPX_TEST_EQ(f.num_sent, 0);
    HPX_TEST_EQ(f.net.produced[1], std::uint32_t(0));

    f.send(make_message(1));
    HPX_TEST(f.receive());
    HPX_TEST_EQ(f.num_sent, 1);
    f.check_idle();
}

template <typename Policy>
void test_bad_destination()
{
    fixture<Policy> f(8, mtu, 0);
    for (int const dst : {-1, 2})
    {
        bool caught = false;
        try
        {
            f.sender.create_connection(dst);
        }
        catch (hpx::exception const& e)
        {
            caught = e.get_error() == hpx::error::bad_parameter;
        }
        HPX_TEST(caught);
    }
}

// All localities send to all, themselves included, with the queues.
template <typename Policy>
void test_queues(std::size_t slots, int delay)
{
    constexpr std::size_t num_pes = 3;
    constexpr int num_messages = 20;

    using sender_type = mailbox::sender<Policy>;
    using receiver_type = mailbox::receiver<Policy, test_parcelport>;

    network net(num_pes, slots, mtu);
    std::vector<std::unique_ptr<test_mailbox>> mailboxes;
    std::vector<std::unique_ptr<test_parcelport>> pps;
    std::vector<std::unique_ptr<sender_type>> senders;
    std::vector<std::unique_ptr<receiver_type>> receivers;
    for (std::size_t pe = 0; pe != num_pes; ++pe)
    {
        mailboxes.push_back(std::make_unique<test_mailbox>(net, pe, delay));
        pps.push_back(std::unique_ptr<test_parcelport>(
            new test_parcelport{*mailboxes.back()}));
        senders.push_back(
            std::make_unique<sender_type>(mailboxes.back().get()));
        receivers.push_back(std::make_unique<receiver_type>(*pps.back()));
    }

    // messages to the same destination complete in order
    std::size_t pages = 0;
    std::vector<std::vector<int>> completed(num_pes * num_pes);
    for (int i = 0; i != num_messages; ++i)
    {
        std::size_t const size = 1 + (i % 5) * payload;
        pages += num_pages(size, mtu);
        for (std::size_t src = 0; src != num_pes; ++src)
        {
            for (std::size_t dst = 0; dst != num_pes; ++dst)
            {
                senders[src]->send_immediate(
                    hpx::parcelset::locality(
                        test_locality(static_cast<std::int32_t>(dst))),
                    make_message(size), [&completed, src, dst, i](auto const&) {
                        completed[src * num_pes + dst].push_back(i);
                    });
            }
        }
    }

    bool pending = true;
    for (int i = 0; pending && i != 100000; ++i)
    {
        pending = false;
        for (std::size_t pe = 0; pe != num_pes; ++pe)
        {
            senders[pe]->background_work();
            receivers[pe]->background_work(0, 1);
            receivers[pe]->dispatch_received();
            for (std::size_t src = 0; src != num_pes; ++src)
                pending = pending || mailboxes[pe]->page_ready(src);
            pending = pending || senders[pe]->has_pending() ||
                receivers[pe]->has_pending();
        }
    }
    HPX_TEST(!pending);

    for (std::size_t w = 0; w != num_pes * num_pes; ++w)
    {
        HPX_TEST_EQ(completed[w].size(), std::size_t(num_messages));
        HPX_TEST(std::is_sorted(completed[w].begin(), completed[w].end()));
        HPX_TEST_EQ(std::size_t(net.produced[w]), pages);
        HPX_TEST_EQ(net.consumed[w], net.produced[w]);
    }
}

template <typename Policy>
void test_all()
{
    for (int const delay : {0, 1, 3})
    {
        for (std::size_t const slots : {1, 2, 8})
        {
            test_sizes<Policy>(slots, delay);
            test_queues<Policy>(slots, delay);
        }
        test_damaged_pages<Policy>(delay);
        test_bad_counts<Policy>(delay);
    }
    test_too_large<Policy>();
    test_bad_destination<Policy>();

    HPX_TEST_EQ(Policy::num_polls != 0, Policy::needs_poll);
}

int main()
{
    test_all<test_policy<false>>();
    test_all<test_policy<true>>();
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
