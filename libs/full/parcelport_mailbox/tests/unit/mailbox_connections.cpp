//  Copyright (c) 2026 Hartmut Kaiser
//  Copyright (c) 2026 TheHPXProject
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
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

namespace mailbox = hpx::parcelset::policies::mailbox;

////////////////////////////////////////////////////////////////////////////////
// The memory of all localities. The counters written to another locality arrive
// there once that locality makes progress, the pages arrive at once. shared_tx:
// whether the pages are sent from this memory, see private_tx_transport.
struct network
{
    static constexpr std::size_t scratch_bytes = 64;

    network(
        std::size_t num_pes, std::size_t slots, std::size_t mtu, bool shared_tx)
      : layout{num_pes, 0, slots, mtu, scratch_bytes, shared_tx}
      , memory(num_pes, std::vector<unsigned char>(layout.bytes()))
      , inbound(num_pes)
    {
    }

    // the same place in the memory of another locality
    template <typename T>
    T* remote(std::size_t from, std::size_t to, T* p)
    {
        auto* const q = reinterpret_cast<unsigned char*>(p);
        HPX_TEST(q >= memory[from].data() + scratch_bytes &&
            q < memory[from].data() + layout.bytes());
        void* const r = memory[to].data() + (q - memory[from].data());
        return static_cast<T*>(r);
    }

    void deliver(std::size_t pe)
    {
        for (auto const& [counter, value] : inbound[pe])
            *counter = value;
        inbound[pe].clear();
    }

    // page n sent by src, in the memory of dst
    unsigned char* page(std::size_t src, std::size_t dst, std::size_t n)
    {
        return memory[dst].data() + layout.rx_offset() +
            (src * layout.slots + n % layout.slots) * layout.mtu;
    }

    // what dst knows about the pages sent by src, and what src knows about
    // those received by dst
    std::uint32_t produced(std::size_t src, std::size_t dst)
    {
        return counter(dst, layout.produced_offset(), src, dst);
    }
    std::uint32_t consumed(std::size_t src, std::size_t dst)
    {
        return counter(src, layout.consumed_offset(), src, dst);
    }

    mailbox::mailbox_layout layout;
    std::vector<std::vector<unsigned char>> memory;
    std::vector<std::vector<std::pair<std::uint32_t*, std::uint32_t>>> inbound;

private:
    std::uint32_t counter(
        std::size_t pe, std::size_t offset, std::size_t src, std::size_t dst)
    {
        deliver(pe);
        std::uint32_t value = 0;
        std::memcpy(&value,
            memory[pe].data() + offset +
                (src * layout.num_pes + dst) * sizeof(value),
            sizeof(value));
        return value;
    }
};

// Sends through the network above. delay: how many calls it takes until a batch
// or a returned credit is seen to have completed.
class test_transport
{
public:
    static constexpr char const* name = "test";
    static constexpr bool report_stalls = true;

    static constexpr std::size_t scratch_bytes(std::size_t) noexcept
    {
        return network::scratch_bytes;
    }

    // 0: the credits are returned by flush_credits only
    inline static std::size_t credits = 0;
    static std::size_t credit_batch(std::size_t slots) noexcept
    {
        return credits == 0 ? slots + 1 : credits;
    }

    test_transport(network& net, int delay)
      : net_(net)
      , delay_(delay)
      , sending_(net.layout.num_pes)
      , returning_(net.layout.num_pes)
    {
    }

    unsigned char* allocate(mailbox::mailbox_layout const& layout)
    {
        HPX_TEST_EQ(layout.bytes(), net_.layout.bytes());
        my_pe_ = layout.my_pe;
        return net_.memory[my_pe_].data();
    }

    void progress() const
    {
        net_.deliver(my_pe_);
    }
    static constexpr void progress_probe(std::size_t) noexcept {}
    void progress_to(std::size_t) const
    {
        net_.deliver(my_pe_);
    }

    bool send_ready(std::size_t dst) noexcept
    {
        return count_down(sending_[dst]);
    }

    class batch
    {
    public:
        static constexpr std::size_t max_pages = 5;

        batch(test_transport& transport, std::size_t dst)
          : transport_(transport)
          , dst_(dst)
        {
            HPX_TEST_EQ(transport_.sending_[dst_], 0);
        }

        void put_page(std::size_t k, unsigned char* to,
            unsigned char const* from, std::size_t count)
        {
            HPX_TEST_EQ(k, num_pages_++);
            HPX_TEST_LTE(count, transport_.net_.layout.mtu);

            // the page is staged in the mailbox, or in memory of the
            // mailbox_array if the transport has private_tx
            auto const& mine = transport_.net_.memory[transport_.my_pe_];
            std::less<unsigned char const*> const before;
            bool const in_mailbox = !before(from, mine.data()) &&
                before(from, mine.data() + mine.size());
            HPX_TEST_EQ(in_mailbox, transport_.net_.layout.shared_tx);

            std::memcpy(transport_.net_.remote(transport_.my_pe_, dst_, to),
                from, count);
        }

        void publish(std::size_t n, std::uint32_t* counter, std::uint32_t value)
        {
            HPX_TEST_EQ(n, num_pages_);
            HPX_TEST_LTE(n, max_pages);
            transport_.put(dst_, counter, value);
            transport_.sending_[dst_] = transport_.delay_;
        }

    protected:
        // the place of to in its page of the receiving ring: the pages
        // follow each other from rx_offset() on
        std::size_t offset_in_page(unsigned char const* to) const
        {
            auto const& layout = transport_.net_.layout;
            auto const& mine = transport_.net_.memory[transport_.my_pe_];
            return (static_cast<std::size_t>(to - mine.data()) -
                       layout.rx_offset()) %
                layout.mtu;
        }

        std::size_t mtu() const noexcept
        {
            return transport_.net_.layout.mtu;
        }

        // writes to the same place in the memory of the destination
        void write(unsigned char* to, void const* from, std::size_t count)
        {
            std::memcpy(transport_.net_.remote(transport_.my_pe_, dst_, to),
                from, count);
        }

        test_transport& transport_;
        std::size_t dst_;
        std::size_t num_pages_ = 0;
    };

    bool credit_ready(std::size_t src) noexcept
    {
        return count_down(returning_[src]);
    }

    void put_credit(
        std::size_t src, std::uint32_t* counter, std::uint32_t value)
    {
        HPX_TEST_EQ(returning_[src], 0);
        put(src, counter, value);
        returning_[src] = delay_;
    }

    // the last credit for src has not been seen to have completed yet
    bool credit_in_flight(std::size_t src) const noexcept
    {
        return returning_[src] != 0;
    }

    static constexpr void describe(std::size_t, char*, std::size_t) noexcept {}

private:
    // whether the operation has completed
    static bool count_down(int& remaining) noexcept
    {
        if (remaining != 0)
            --remaining;
        return remaining == 0;
    }

    void put(std::size_t pe, std::uint32_t* counter, std::uint32_t value)
    {
        net_.inbound[pe].emplace_back(net_.remote(my_pe_, pe, counter), value);
    }

    network& net_;
    std::size_t my_pe_ = 0;
    int delay_;
    std::vector<int> sending_;
    std::vector<int> returning_;
};

// A transport that can send from memory the other localities can't reach, the
// pages are staged outside the mailbox then. test_transport doesn't say, it
// gets the default: they are staged in the mailbox.
class private_tx_transport : public test_transport
{
public:
    static constexpr bool private_tx = true;

    using test_transport::test_transport;
};

// A transport that writes words into a page from any memory: the pages aren't
// staged at all, the mailbox array writes them from the pieces of a message.
class direct_tx_transport : public test_transport
{
public:
    static constexpr bool direct_tx = true;

    using test_transport::test_transport;

    class batch : public test_transport::batch
    {
    public:
        using test_transport::batch::batch;

        void put_words(std::size_t k, unsigned char* to,
            std::uint64_t const* words, std::size_t n)
        {
            // the pages one after the other, each in one or more calls
            HPX_TEST(k + 1 == num_pages_ || k == num_pages_);
            if (k == num_pages_)
                ++num_pages_;
            HPX_TEST_NEQ(n, std::size_t(0));
            HPX_TEST_EQ(
                reinterpret_cast<std::uintptr_t>(words) % 8, std::size_t(0));
            HPX_TEST_EQ(
                reinterpret_cast<std::uintptr_t>(to) % 8, std::size_t(0));

            // the words are within the page
            HPX_TEST_LTE(offset_in_page(to) + n * 8, mtu());

            write(to, words, n * 8);
        }
    };
};

// A transport that writes pages from their pieces, but whose memory starts 4
// bytes after an aligned address, so that its landing pages aren't aligned.
// The mailbox array refuses it before anything is written to that memory, so
// the 4 bytes it reaches past the end are never touched.
class misaligned_transport : public direct_tx_transport
{
public:
    using direct_tx_transport::direct_tx_transport;

    unsigned char* allocate(mailbox::mailbox_layout const& layout)
    {
        return direct_tx_transport::allocate(layout) + 4;
    }
};

// A transport whose peers come and go: the mailbox keeps their membership,
// which the tests change as such a transport would.
class dynamic_transport : public test_transport
{
public:
    static constexpr bool dynamic_membership = true;

    using test_transport::test_transport;

    unsigned char* allocate(
        mailbox::mailbox_layout const& layout, mailbox::membership<true>&)
    {
        return test_transport::allocate(layout);
    }

    // Whether a peer that leaves has sent all it will send, as the tests
    // say (the Blackhole parcelport: it has entered its final barrier).
    static bool finished(std::size_t const pe) noexcept
    {
        return pe < finished_pes.size() && finished_pes[pe];
    }
    inline static std::array<bool, 2> finished_pes{};

    // Whether the run of a peer can't write anymore, as the tests say (the
    // Blackhole parcelport: a new run of it has started, its heartbeat has
    // stood still, or it has finished). A peer is reset only then.
    static bool stopped(std::size_t const pe) noexcept
    {
        return pe < stopped_pes.size() && stopped_pes[pe];
    }
    inline static std::array<bool, 2> stopped_pes{{true, true}};
};

class test_locality
{
public:
    test_locality() = default;
    explicit test_locality(std::int32_t rank) noexcept
      : rank_(rank)
    {
    }

    // of a transport whose peers come and go: the run of the rank (0 for
    // whichever run is there, see membership::state_of_run)
    test_locality(std::int32_t rank, std::uint64_t generation) noexcept
      : rank_(rank)
      , generation_(generation)
    {
    }

    std::int32_t rank() const noexcept
    {
        return rank_;
    }
    std::uint64_t generation() const noexcept
    {
        return generation_;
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
        ar << rank_ << generation_;
    }
    void load(hpx::serialization::input_archive& ar)
    {
        ar >> rank_ >> generation_;
    }

private:
    friend bool operator==(
        test_locality const& lhs, test_locality const& rhs) noexcept
    {
        return lhs.rank_ == rhs.rank_ && lhs.generation_ == rhs.generation_;
    }
    friend bool operator<(
        test_locality const& lhs, test_locality const& rhs) noexcept
    {
        return lhs.rank_ < rhs.rank_ ||
            (lhs.rank_ == rhs.rank_ && lhs.generation_ < rhs.generation_);
    }
    friend std::ostream& operator<<(
        std::ostream& os, test_locality const& loc) noexcept
    {
        return os << loc.rank_;
    }

    std::int32_t rank_ = -1;
    std::uint64_t generation_ = 0;
};

// The gates for finish_leaving_peers and reset_gone_peers (see peer_reset.hpp):
// one that lets the transport be called, as for a library that allows every
// thread in, and one that finds another thread in the transport.
inline constexpr auto run_now = [](auto&& f) { f(); };
inline constexpr auto gate_taken = [](auto&&) {};

// the on_reset of reset_gone_peers for a test that doesn't look at it
inline constexpr auto ignore_reset = [](std::size_t, std::uint64_t) {};

// The two parcelports use one of the two policies each, with either transport.
template <bool Deferred, typename Transport = test_transport>
struct test_policy
{
    using mailbox_type = mailbox::mailbox_array<Transport>;
    using locality_type = test_locality;

    static constexpr char const* name = "test";
    static constexpr char const* verbose_variable = "HPX_TEST_PP_VERBOSE";
    static constexpr bool deferred_dispatch = Deferred;
    static constexpr bool needs_poll = !Deferred;

    // where the network expects the pages to be sent from
    static constexpr bool shared_tx =
        !mailbox::detail::private_tx<Transport>() &&
        !mailbox::detail::direct_tx<Transport>();

    static void poll() noexcept
    {
        ++num_polls;
    }
    inline static int num_polls = 0;

    // There is no runtime that could run parcels: the messages are received,
    // checked (see fixture), and then dropped.
    inline static std::atomic<bool> discard_received{true};
};

template <typename Mailbox>
struct test_parcelport
{
    Mailbox& get_mailboxes() noexcept
    {
        return mailboxes;
    }

    // what decoding parcels needs; the chunks are received into memory of the
    // connection, as there are no parcels
    static constexpr bool allow_zero_copy_receive_optimizations() noexcept
    {
        return false;
    }
    static constexpr bool receives_device_memory() noexcept
    {
        return false;
    }
    template <typename... Ts>
    void add_received_data(Ts&&...) noexcept
    {
    }

    Mailbox& mailboxes;
};

////////////////////////////////////////////////////////////////////////////////
using buffer_type = hpx::parcelset::parcel_buffer<>;

// Every byte depends on its position and on the message, so that bytes that end
// up in the wrong place are noticed.
hpx::parcelset::parcel_data_type make_data(
    std::size_t const size, std::uint32_t const message)
{
    hpx::parcelset::parcel_data_type data(size);
    for (std::size_t i = 0; i != size; ++i)
    {
        std::uint32_t const n = static_cast<std::uint32_t>(i) + message * 7919;
        data[i] = static_cast<char>((n * 2654435761u) >> 24);
    }
    return data;
}

hpx::parcelset::parcel_data_type zero_copy_data = make_data(11000, 0);

// A message of size bytes, plus zero-copy chunks of the given sizes.
buffer_type make_message(
    std::size_t size, std::vector<std::size_t> const& chunks = {})
{
    static std::uint32_t num_messages = 0;
    buffer_type buffer(make_data(size, ++num_messages));
    for (std::size_t i = 0; i != chunks.size(); ++i)
    {
        // each chunk starts at another place
        HPX_TEST_LTE(i + chunks[i], zero_copy_data.size());
        buffer.chunks_.push_back(hpx::serialization::create_pointer_chunk(
            zero_copy_data.data() + i, chunks[i]));
        buffer.transmission_chunks_.emplace_back(0, chunks[i]);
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

using mailbox::member_state;

template <typename Mailbox>
void make_member(Mailbox& mailboxes, std::size_t pe)
{
    auto& members = mailboxes.get_membership();
    HPX_TEST(members.change(pe, member_state::absent, member_state::joining));
    HPX_TEST(members.change(pe, member_state::joining, member_state::member));
}

// With a transport whose peers come and go, all other peers join: every
// test that runs with the other transports has to give the same results.
template <typename Mailbox>
void join_all(Mailbox& mailboxes)
{
    if constexpr (Mailbox::dynamic_membership)
    {
        for (std::size_t pe = 0; pe != mailboxes.num_pes(); ++pe)
        {
            if (pe != mailboxes.my_pe())
                make_member(mailboxes, pe);
        }
    }
}

// Two localities, locality 0 sends to locality 1.
template <typename Policy>
struct fixture
{
    using mailbox_type = typename Policy::mailbox_type;
    using parcelport_type = test_parcelport<mailbox_type>;
    using sender_type = mailbox::sender<Policy>;
    using receiver_connection_type =
        mailbox::receiver_connection<Policy, parcelport_type>;

    fixture(std::size_t slots, std::size_t mtu, int delay)
      : net(2, slots, mtu, Policy::shared_tx)
      , mailboxes0(2, 0, mtu, slots, true, 0, net, delay)
      , mailboxes1(2, 1, mtu, slots, true, 0, net, delay)
      , pp{mailboxes1}
      , sender(&mailboxes0)
    {
        join_all(mailboxes0);
        join_all(mailboxes1);
    }

    void send(buffer_type buffer, bool send_now = false)
    {
        expected.push_back({buffer.data_, buffer.chunks_});

        auto connection = sender.create_connection(1);
        connection->buffer_ = HPX_MOVE(buffer);
        connection->async_write(
            [this](
                hpx::error_code const& ec) { ++(ec ? num_failed : num_sent); },
            nullptr);
        sender.add(connection, send_now);
    }

    // Receive the next message, returns whether it has arrived.
    bool receive()
    {
        HPX_TEST(!expected.empty());
        message const sent = HPX_MOVE(expected.front());
        expected.pop_front();

        // the connection keeps the message for dispatch_received, which drops
        // it
        Policy::discard_received = false;
        bool const received = receive_and_check(sent);
        Policy::discard_received = true;
        return received;
    }

    struct message
    {
        hpx::parcelset::parcel_data_type data;
        std::vector<hpx::serialization::serialization_chunk> chunks;
    };

    bool receive_and_check(message const& sent)
    {
        receiver_connection_type connection(0, mailboxes1, &pp);
        for (int i = 0; i != 10000; ++i)
        {
            sender.background_work();
            if (connection.receive())
            {
                HPX_TEST(!mailboxes1.transport().credit_in_flight(0));
                if (!connection.failed())
                {
                    compare(sent, connection.message());
                }
                Policy::discard_received = true;
                connection.dispatch_received();
                return !connection.failed();
            }
        }
        HPX_TEST_MSG(false, "the message was never completed");
        return false;
    }

    static void compare(message const& sent, buffer_type const& received)
    {
        HPX_TEST(received.data_ == sent.data);
        HPX_TEST_EQ(received.chunks_.size(), sent.chunks.size());
        if (received.chunks_.size() != sent.chunks.size())
        {
            return;
        }
        for (std::size_t i = 0; i != sent.chunks.size(); ++i)
        {
            std::size_t const size = sent.chunks[i].size();
            HPX_TEST_EQ(received.chunks_[i].size(), size);
            HPX_TEST(received.chunks_[i].size() == size &&
                std::memcmp(received.chunks_[i].data(), sent.chunks[i].data(),
                    size) == 0);
        }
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
        HPX_TEST_EQ(net.produced(0, 1), net.consumed(0, 1));
    }

    network net;
    mailbox_type mailboxes0;
    mailbox_type mailboxes1;
    parcelport_type pp;
    sender_type sender;
    std::deque<message> expected;    // sent, but not received yet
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
    auto test_message = [&](std::size_t size,
                            std::vector<std::size_t> chunks = {}) {
        f.send(make_message(size, chunks));
        HPX_TEST(f.receive());
        f.check_idle();
        pages += num_pages(size, mtu, chunks);
        HPX_TEST_EQ(f.num_sent, ++messages);
        HPX_TEST_EQ(std::size_t(f.net.produced(0, 1)), pages);
    };

    // the counts take 12 bytes
    for (std::size_t const size : {std::size_t(1), payload - 13, payload - 12,
             payload - 11, 2 * payload - 12, 2 * payload - 11, 50 * payload})
    {
        test_message(size);
    }

    test_message(1, {1});
    test_message(100, {payload, 0, 3 * payload + 1});
    test_message(5 * payload, {10000, 10, 0});
    // table of several pages
    test_message(100, std::vector<std::size_t>(100, 5));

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
    HPX_TEST_EQ(f.net.produced(0, 1), std::uint32_t(0));
    f.expected.clear();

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

// A transport that writes pages from their pieces needs pages that end at a
// word, the others take any multiple of 4 bytes.
template <typename Policy>
void test_mtu_words()
{
    using mailbox_type = typename Policy::mailbox_type;
    constexpr std::size_t odd_mtu = mtu + 4;
    static_assert(odd_mtu % 8 == 4);

    network net(2, 1, odd_mtu, Policy::shared_tx);
    bool caught = false;
    try
    {
        mailbox_type mailboxes(2, 0, odd_mtu, 1, true, 0, net, 0);
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::bad_parameter;
    }
    HPX_TEST_EQ(caught, mailbox_type::direct_tx);

    // An mtu that isn't even a multiple of 4 gets the same exception, and not
    // the assertion the other transports have for it. It is checked only with
    // a transport that writes pages from their pieces: the others assert.
    if constexpr (mailbox_type::direct_tx)
    {
        constexpr std::size_t odd_byte_mtu = mtu + 1;

        network odd_net(2, 1, odd_byte_mtu, Policy::shared_tx);
        bool odd_caught = false;
        try
        {
            mailbox_type mailboxes(2, 0, odd_byte_mtu, 1, true, 0, odd_net, 0);
        }
        catch (hpx::exception const& e)
        {
            odd_caught = e.get_error() == hpx::error::bad_parameter;
        }
        HPX_TEST(odd_caught);
    }
}

// The landing pages of a transport that writes pages from their pieces have to
// be aligned, wherever its memory is: a misaligned one is refused at once.
void test_misaligned_pages()
{
    // no staging pages in the mailbox, as for every direct_tx transport
    network net(2, 1, mtu, false);
    bool caught = false;
    try
    {
        mailbox::mailbox_array<misaligned_transport> mailboxes(
            2, 0, mtu, 1, true, 0, net, 0);
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::internal_server_error;
    }
    HPX_TEST(caught);
}

// The calling thread sends what fits into the mailbox, if nothing else is being
// sent to the destination. It doesn't call the handlers.
template <typename Policy>
void test_send_now(std::size_t slots, int delay)
{
    fixture<Policy> f(slots, mtu, delay);

    constexpr std::size_t size = 3 * payload;
    std::size_t const pages = num_pages(size, mtu);
    f.send(make_message(size), true);
    HPX_TEST_LT(std::uint32_t(0), f.net.produced(0, 1));
    HPX_TEST_LTE(std::size_t(f.net.produced(0, 1)), (std::min) (slots, pages));
    HPX_TEST_EQ(f.num_sent, 0);
    HPX_TEST(f.sender.has_pending());
    HPX_TEST(f.sender.busy(1));

    // has to wait for the first one
    std::uint32_t const produced = f.net.produced(0, 1);
    f.send(make_message(size), true);
    HPX_TEST_EQ(f.net.produced(0, 1), produced);

    HPX_TEST(f.receive());
    HPX_TEST(f.receive());
    f.check_idle();
    HPX_TEST_EQ(f.num_sent, 2);
    HPX_TEST_EQ(f.num_failed, 0);
    HPX_TEST_EQ(std::size_t(f.net.produced(0, 1)), 2 * pages);
}

// The handler of a message runs once its destination is free again: it may take
// long, and others can send to the destination meanwhile. The message counts as
// pending until its handler has returned.
template <typename Policy>
void test_handler_without_reservation(std::size_t slots, int delay)
{
    fixture<Policy> f(slots, mtu, delay);

    int num_called = 0;
    buffer_type buffer = make_message(payload);
    f.expected.push_back({buffer.data_, buffer.chunks_});
    auto connection = f.sender.create_connection(1);
    connection->buffer_ = HPX_MOVE(buffer);
    connection->async_write(
        [&](hpx::error_code const& ec) {
            ++num_called;
            HPX_TEST(!ec);
            HPX_TEST(!f.sender.busy(1));
            HPX_TEST(f.sender.has_pending());

            // the next message doesn't wait for this handler
            f.send(make_message(payload));
            HPX_TEST(f.sender.busy(1));
        },
        nullptr);
    f.sender.add(connection);

    HPX_TEST(f.receive());
    f.fill();
    HPX_TEST_EQ(num_called, 1);
    HPX_TEST(f.receive());
    f.check_idle();
    HPX_TEST_EQ(num_called, 1);
    HPX_TEST_EQ(f.num_sent, 1);
    HPX_TEST_EQ(f.num_failed, 0);
}

// The parcelport stops while the peer doesn't receive: every message fails,
// once, also one that was sent partly and those waiting behind it.
template <typename Policy>
void test_abort(std::size_t slots, int delay)
{
    fixture<Policy> f(slots, mtu, delay);

    constexpr std::size_t num_messages = 3;
    for (std::size_t i = 0; i != num_messages; ++i)
    {
        f.send(make_message((slots + 2) * payload));
    }
    for (int i = 0; i != 100; ++i)
    {
        f.sender.background_work();
    }
    HPX_TEST_EQ(f.sender.pending(), num_messages);

    hpx::error_code const reason(
        hpx::error::network_error, hpx::throwmode::lightweight);
    f.sender.abort(reason);
    HPX_TEST_EQ(f.sender.pending(), std::size_t(0));
    HPX_TEST_EQ(f.num_failed, static_cast<int>(num_messages));

    // the destination is told, although its ring is full
    HPX_TEST(f.sender.has_pending());
    for (int i = 0; i != 100; ++i)
    {
        f.sender.background_work();
    }
    HPX_TEST(!f.sender.has_pending());

    // nothing may follow the part of the message that was sent
    auto const produced = f.net.produced(0, 1);
    f.send(make_message(payload), true);
    f.sender.background_work();
    HPX_TEST_EQ(f.net.produced(0, 1), produced);
    f.sender.abort(reason);
    HPX_TEST_EQ(f.num_failed, static_cast<int>(num_messages + 1));
    HPX_TEST_EQ(f.num_sent, 0);

    // the receiver reads what has arrived, and doesn't wait for the rest
    HPX_TEST(f.mailboxes1.page_ready(0));
    HPX_TEST(!f.receive());
    HPX_TEST(!f.mailboxes1.page_ready(0));
    HPX_TEST_EQ(f.mailboxes1.try_detect_pe_notification(), -1);
}

// The messages before the one that was given up arrive, whether the receiver
// reads them before or after it was told.
template <typename Policy>
void test_abort_second(std::size_t slots, int delay)
{
    fixture<Policy> f(slots, mtu, delay);

    f.send(make_message(payload));
    f.send(make_message((slots + 2) * payload));
    HPX_TEST(f.receive());
    for (int i = 0; i != 100; ++i)
    {
        f.sender.background_work();
    }
    HPX_TEST_EQ(f.num_sent, 1);

    f.sender.abort(hpx::error_code(
        hpx::error::network_error, hpx::throwmode::lightweight));
    HPX_TEST(!f.receive());
    for (int i = 0; i != 100; ++i)
    {
        f.sender.background_work();
    }
    HPX_TEST(!f.sender.has_pending());
    HPX_TEST(!f.mailboxes1.page_ready(0));
}

// A message that is given up after its archive was sent, but not all of its
// chunks: the receiver may own the credits of the ids in the archive. They stay
// with the sender if a part of the archive is missing.
template <typename Policy>
void test_abort_credits(std::size_t slots, int delay)
{
    auto const receiver_may_own = [&](buffer_type buffer, bool peer_lost) {
        fixture<Policy> f(slots, mtu, delay);
        auto const transferred = std::make_shared<std::atomic<bool>>(false);
        buffer.message_credits_transferred_ = transferred;

        f.send(HPX_MOVE(buffer));
        for (int i = 0; i != 100; ++i)
        {
            f.sender.background_work();
        }
        HPX_TEST_EQ(f.sender.pending(), std::size_t(1));
        HPX_TEST(!transferred->load());

        if constexpr (Policy::mailbox_type::dynamic_membership)
        {
            if (peer_lost)
            {
                HPX_TEST(f.mailboxes0.get_membership().make_gone(1));
                for (int i = 0; i != 100; ++i)
                {
                    f.sender.background_work();
                }
            }
        }
        if (!peer_lost)
        {
            f.sender.abort(hpx::error_code(
                hpx::error::network_error, hpx::throwmode::lightweight));
        }
        HPX_TEST_EQ(f.num_failed, 1);
        return transferred->load();
    };

    for (bool const peer_lost : {false, true})
    {
        if (peer_lost && !Policy::mailbox_type::dynamic_membership)
        {
            continue;
        }
        HPX_TEST(receiver_may_own(
            make_message(1, std::vector<std::size_t>(slots + 1, 2 * payload)),
            peer_lost));
        HPX_TEST(!receiver_may_own(
            make_message((slots + 2) * payload, {payload}), peer_lost));
    }
}

// All localities send to all, themselves included, with the queues.
template <typename Policy>
void test_queues(std::size_t slots, int delay, bool send_now)
{
    constexpr std::size_t num_pes = 3;
    constexpr int num_messages = 20;

    using sender_type = mailbox::sender<Policy>;
    using mailbox_type = typename Policy::mailbox_type;
    using parcelport_type = test_parcelport<mailbox_type>;
    using receiver_type = mailbox::receiver<Policy, parcelport_type>;

    network net(num_pes, slots, mtu, Policy::shared_tx);
    std::vector<std::unique_ptr<mailbox_type>> mailboxes;
    std::vector<std::unique_ptr<parcelport_type>> pps;
    std::vector<std::unique_ptr<sender_type>> senders;
    std::vector<std::unique_ptr<receiver_type>> receivers;
    for (std::size_t pe = 0; pe != num_pes; ++pe)
    {
        mailboxes.push_back(std::make_unique<mailbox_type>(
            num_pes, pe, mtu, slots, true, 0, net, delay));
        join_all(*mailboxes.back());
        pps.push_back(std::unique_ptr<parcelport_type>(
            new parcelport_type{*mailboxes.back()}));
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
                    make_message(size),
                    [&completed, src, dst, i](auto const&) {
                        completed[src * num_pes + dst].push_back(i);
                    },
                    send_now);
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
        std::size_t const src = w / num_pes;
        std::size_t const dst = w % num_pes;
        HPX_TEST_EQ(std::size_t(net.produced(src, dst)), pages);
        HPX_TEST_EQ(net.consumed(src, dst), net.produced(src, dst));
    }
}

////////////////////////////////////////////////////////////////////////////////
// Peers that start again, with a transport whose peers come and go. Without a
// delay: the transport keeps no state of its own for a peer that would have to
// be forgotten as well.
// What a new run of a locality finds: memory that its transport has cleared,
// and no counters on their way to it.
void clear_memory(network& net, std::size_t pe)
{
    std::fill(net.memory[pe].begin() + network::scratch_bytes,
        net.memory[pe].end(), static_cast<unsigned char>(0));
    net.inbound[pe].clear();
}

template <typename Policy>
struct restart_fixture
{
    using mailbox_type = typename Policy::mailbox_type;
    using parcelport_type = test_parcelport<mailbox_type>;
    using sender_type = mailbox::sender<Policy>;
    using receiver_type = mailbox::receiver<Policy, parcelport_type>;
    using receiver_connection_type =
        mailbox::receiver_connection<Policy, parcelport_type>;
    using message = typename fixture<Policy>::message;

    // the mailbox, sender and receiver of one run of a locality
    struct run
    {
        // delay: how many polls a batch or a credit takes to complete (see
        // test_transport)
        run(network& net, std::size_t pe, std::size_t slots, int delay = 0)
          : mailboxes(2, pe, mtu, slots, true, 0, net, delay)
          , pp{mailboxes}
          , sender(&mailboxes)
          , receiver(pp)
        {
        }

        // see mailbox::reset_gone_peers
        template <typename Gate = decltype(run_now),
            typename OnReset = decltype(ignore_reset)>
        bool reset_gone(
            Gate const& gate = run_now, OnReset const& on_reset = ignore_reset)
        {
            return mailbox::reset_gone_peers(
                mailboxes, sender, receiver, gate, on_reset);
        }

        // see mailbox::finish_leaving_peers
        template <typename Gate = decltype(run_now)>
        bool finish_leaving(Gate const& gate = run_now)
        {
            return mailbox::finish_leaving_peers(mailboxes, receiver, gate);
        }

        // Sends what is queued, as far as the peer lets it.
        void drain()
        {
            for (int i = 0; i != 100 && sender.has_pending(); ++i)
                sender.background_work();
        }

        mailbox_type mailboxes;
        parcelport_type pp;
        sender_type sender;
        receiver_type receiver;
    };

    explicit restart_fixture(std::size_t slots)
      : slots(slots)
      , net(2, slots, mtu, Policy::shared_tx)
    {
    }

    // Both runs are members for each other.
    static void connect(run& a, run& b)
    {
        make_member(a.mailboxes, b.mailboxes.my_pe());
        make_member(b.mailboxes, a.mailboxes.my_pe());
    }

    // A message from one run to the run of rank dst with the given
    // generation (0 for whichever run is there, see membership::state_of_run),
    // counted in num_sent or num_failed once it has completed; send queues
    // it.
    auto make_connection(run& from, int const dst, buffer_type buffer,
        std::uint64_t const generation = 0)
    {
        auto connection = from.sender.create_connection(
            hpx::parcelset::locality(test_locality(dst, generation)));
        connection->buffer_ = HPX_MOVE(buffer);
        connection->async_write(
            [this](
                hpx::error_code const& ec) { ++(ec ? num_failed : num_sent); },
            nullptr);
        return connection;
    }

    void send(run& from, int const dst, buffer_type buffer,
        std::uint64_t const generation = 0)
    {
        from.sender.add(
            make_connection(from, dst, HPX_MOVE(buffer), generation));
    }

    // Receives the next message from one run at the other, while the sender
    // of the first sends it, and checks that it arrived as it was sent.
    static void receive_and_compare(run& from, run& to, message const& sent)
    {
        receiver_connection_type connection(
            static_cast<int>(from.mailboxes.my_pe()), to.mailboxes, &to.pp);
        Policy::discard_received = false;
        bool done = false;
        for (int i = 0; !done && i != 10000; ++i)
        {
            from.sender.background_work();
            done = connection.receive();
        }
        HPX_TEST(done);
        HPX_TEST(done && !connection.failed());
        if (done && !connection.failed())
        {
            fixture<Policy>::compare(sent, connection.message());
        }
        Policy::discard_received = true;
        connection.dispatch_received();
    }

    // Sends a message from one run to the other and receives it.
    void send_and_receive(run& from, run& to, std::size_t size)
    {
        buffer_type buffer = make_message(size);
        message const sent{buffer.data_, buffer.chunks_};
        send(from, static_cast<int>(to.mailboxes.my_pe()), HPX_MOVE(buffer));
        receive_and_compare(from, to, sent);
    }

    std::size_t slots;
    network net;
    int num_sent = 0;
    int num_failed = 0;
};

// Locality 1 dies while locality 0 sends it a message, and starts again.
template <typename Policy>
void test_receiver_starts_again(std::size_t slots)
{
    using run = typename restart_fixture<Policy>::run;
    restart_fixture<Policy> f(slots);
    run run0(f.net, 0, slots);

    // The peers that locality 0 has started over (see reset_gone_peers). A
    // peer is absent already when this is told, so that its next run doesn't
    // wait for what is done here, and the run that ended is named.
    std::vector<std::size_t> reset_pes;
    auto const record_reset = [&](std::size_t pe, std::uint64_t generation) {
        auto const& members = run0.mailboxes.get_membership();
        HPX_TEST(members.state(pe) == member_state::absent);
        HPX_TEST_EQ(generation, members.generation(pe));
        reset_pes.push_back(pe);
    };

    // A locality that hasn't joined isn't reached: a message to it fails at
    // once, and nothing is written to it.
    f.send(run0, 1, make_message(10));
    for (int i = 0; i != 10; ++i)
        run0.sender.background_work();
    HPX_TEST_EQ(f.num_failed, 1);
    HPX_TEST_EQ(f.num_sent, 0);
    HPX_TEST_EQ(f.net.produced(0, 1), std::uint32_t(0));

    {
        run first_run1(f.net, 1, slots);
        f.connect(run0, first_run1);
        f.send_and_receive(run0, first_run1, 3 * payload);
        HPX_TEST_EQ(f.num_sent, 1);

        // a message that needs more pages than there are slots, which
        // locality 1 never receives: it stops when the slots are full
        f.send(run0, 1, make_message(3 * slots * payload));
        for (int i = 0; i != 100; ++i)
            run0.sender.background_work();
        HPX_TEST(run0.sender.busy(1));

        // Locality 1 dies, locality 0 learns that it is gone. The message
        // waits for its destination: its counters can't be reset yet.
        HPX_TEST(run0.mailboxes.get_membership().change(
            1, member_state::member, member_state::gone));
        HPX_TEST(!run0.reset_gone(run_now, record_reset));
        HPX_TEST(
            run0.mailboxes.get_membership().state(1) == member_state::gone);
        HPX_TEST(reset_pes.empty());

        // the message fails at its next step
        run0.sender.background_work();
        HPX_TEST_EQ(f.num_failed, 2);
        HPX_TEST(!run0.sender.busy(1));
        HPX_TEST(!run0.sender.has_pending());

        // what the first run wrote has arrived before it ended
        f.net.deliver(0);

        // While the transport doesn't say that the run can't write here
        // anymore (e.g. HPX has disconnected it, but its process still
        // runs), the pair isn't started over: a late write of it would
        // change the counters the next run starts from.
        dynamic_transport::stopped_pes[1] = false;
        HPX_TEST(!run0.reset_gone(run_now, record_reset));
        HPX_TEST(
            run0.mailboxes.get_membership().state(1) == member_state::gone);
        HPX_TEST(reset_pes.empty());
        dynamic_transport::stopped_pes[1] = true;
    }

    // locality 0 starts the pair over, and says so once
    HPX_TEST(run0.reset_gone(run_now, record_reset));
    HPX_TEST(run0.mailboxes.get_membership().state(1) == member_state::absent);
    HPX_TEST(reset_pes == std::vector<std::size_t>{1});
    HPX_TEST(run0.reset_gone(run_now, record_reset));
    HPX_TEST_EQ(reset_pes.size(), std::size_t(1));
    HPX_TEST_EQ(f.net.consumed(0, 1), std::uint32_t(0));

    // The new run of locality 1 joins. Its messages start at the beginning of
    // its ring, as if nothing had been sent to it before.
    clear_memory(f.net, 1);
    run run1(f.net, 1, slots);
    f.connect(run0, run1);
    for (std::size_t const size : {std::size_t(1), 3 * slots * payload})
    {
        std::uint32_t const produced = f.net.produced(0, 1);
        f.send_and_receive(run0, run1, size);
        HPX_TEST_EQ(
            std::size_t(f.net.produced(0, 1) - produced), num_pages(size, mtu));
    }
    HPX_TEST_EQ(f.net.produced(0, 1),
        static_cast<std::uint32_t>(
            num_pages(1, mtu) + num_pages(3 * slots * payload, mtu)));
    HPX_TEST_EQ(f.num_sent, 3);
    HPX_TEST_EQ(f.num_failed, 2);
}

// Locality 0 dies while it sends a message to locality 1, and starts again.
template <typename Policy>
void test_sender_starts_again(std::size_t slots)
{
    using run = typename restart_fixture<Policy>::run;
    using receiver_connection_type =
        typename restart_fixture<Policy>::receiver_connection_type;
    restart_fixture<Policy> f(slots);
    run run1(f.net, 1, slots);

    {
        run first_run0(f.net, 0, slots);
        f.connect(first_run0, run1);
        f.send_and_receive(first_run0, run1, 2 * payload);

        // A message that needs more pages than there are slots, of which
        // locality 1 receives the first ones.
        f.send(first_run0, 1, make_message(3 * slots * payload));
        receiver_connection_type connection(0, run1.mailboxes, &run1.pp);
        for (int i = 0; i != 2; ++i)
        {
            first_run0.sender.background_work();
            HPX_TEST(!connection.receive());
        }

        // Locality 0 dies, locality 1 learns that it is gone: the message is
        // lost, and nothing more is received from it.
        HPX_TEST(run1.mailboxes.get_membership().change(
            0, member_state::member, member_state::gone));
        HPX_TEST(connection.receive());
        HPX_TEST(connection.failed());
        connection.dispatch_received();
        HPX_TEST_EQ(run1.mailboxes.try_detect_pe_notification(), -1);

        // what the first run wrote has arrived before it ended
        f.net.deliver(1);
    }

    // locality 1 starts the pair over, the counters the first run wrote into
    // its memory are forgotten
    HPX_TEST(run1.reset_gone());
    HPX_TEST(run1.mailboxes.get_membership().state(0) == member_state::absent);
    HPX_TEST_EQ(f.net.produced(0, 1), std::uint32_t(0));

    // the new run of locality 0 joins, and its messages arrive
    clear_memory(f.net, 0);
    run run0(f.net, 0, slots);
    f.connect(run0, run1);
    for (std::size_t const size : {std::size_t(1), 3 * slots * payload})
    {
        f.send_and_receive(run0, run1, size);
    }
    HPX_TEST_EQ(f.net.produced(0, 1),
        static_cast<std::uint32_t>(
            num_pages(1, mtu) + num_pages(3 * slots * payload, mtu)));
    HPX_TEST_EQ(f.num_failed, 0);
}

// Locality 1 leaves (hpx::disconnect): locality 0 learns it from HPX, still
// receives what it sends until it has finished, and only then drops it.
template <typename Policy>
void test_peer_leaves(std::size_t slots)
{
    using run = typename restart_fixture<Policy>::run;
    using message = typename restart_fixture<Policy>::message;
    restart_fixture<Policy> f(slots);
    dynamic_transport::finished_pes = {};
    run run0(f.net, 0, slots);
    auto& members = run0.mailboxes.get_membership();

    {
        run run1(f.net, 1, slots);
        f.connect(run0, run1);
        f.send_and_receive(run1, run0, 2 * payload);

        // HPX tells locality 0 that locality 1 has been disconnected: it
        // leaves, no new message goes to it, its messages are still read
        HPX_TEST(members.make_leaving(1));
        HPX_TEST(!members.is_member(1));
        HPX_TEST(members.reachable(1));

        // What it still sends (e.g. an answer), in as many pages as there
        // are slots: published without waiting for locality 0, once it has
        // the credit for the earlier message back.
        run0.mailboxes.flush_credits(1);
        f.net.deliver(1);
        std::size_t const size = slots * payload - 3 * sizeof(std::uint32_t);
        HPX_TEST_EQ(num_pages(size, mtu), slots);
        buffer_type buffer = make_message(size);
        message const sent{buffer.data_, buffer.chunks_};
        f.send(run1, 0, HPX_MOVE(buffer));
        run1.drain();
        HPX_TEST(!run1.sender.has_pending());
        f.net.deliver(0);

        // it hasn't finished, and then nothing it sent has been read: it
        // still leaves
        HPX_TEST(!run0.finish_leaving());
        dynamic_transport::finished_pes[1] = true;
        HPX_TEST(!run0.finish_leaving());
        HPX_TEST(members.state(1) == member_state::leaving);

        // its last message arrives as it was sent
        f.receive_and_compare(run1, run0, sent);
    }

    // While another thread is in a transport that allows one at a time, the
    // peer isn't looked at: it is to be looked at again.
    HPX_TEST(!run0.finish_leaving(gate_taken));
    HPX_TEST(members.state(1) == member_state::leaving);

    // now it is dropped and started over, not while the gate is taken
    HPX_TEST(run0.finish_leaving());
    HPX_TEST(members.state(1) == member_state::gone);
    HPX_TEST(!run0.reset_gone(
        gate_taken, [](std::size_t, std::uint64_t) { HPX_TEST(false); }));
    HPX_TEST(members.state(1) == member_state::gone);
    HPX_TEST(run0.reset_gone());
    HPX_TEST(members.state(1) == member_state::absent);
    HPX_TEST_EQ(f.net.produced(1, 0), std::uint32_t(0));
    HPX_TEST_EQ(f.num_failed, 0);
}

// What is done for a run that ended (its parcels are completed, whose handlers
// run any code) comes after the pass over the peers: while it goes on the next
// run of the same peer joins, and another pass starts the peer over again.
template <typename Policy>
void test_reset_pass(std::size_t slots)
{
    using run = typename restart_fixture<Policy>::run;
    restart_fixture<Policy> f(slots);
    dynamic_transport::finished_pes = {};
    run run0(f.net, 0, slots);
    auto& members = run0.mailboxes.get_membership();
    mailbox::peer_reset<true> pass;

    HPX_TEST(members.join(1, 7));
    HPX_TEST(members.change(1, member_state::joining, member_state::member));
    HPX_TEST(members.make_gone(1));

    std::vector<std::uint64_t> ended;
    auto const run_pass = [&](auto&& on_reset) {
        pass.run(run0.mailboxes, run0.sender, run0.receiver, run_now, on_reset);
    };
    run_pass([&](std::size_t pe, std::uint64_t generation) {
        HPX_TEST_EQ(pe, std::size_t(1));
        ended.push_back(generation);

        // the next run joins, and ends as well
        HPX_TEST(members.join(1, 8));
        HPX_TEST(members.make_gone(1));
        run_pass([&](std::size_t, std::uint64_t next_generation) {
            ended.push_back(next_generation);
        });
        HPX_TEST(members.state(1) == member_state::absent);
    });
    HPX_TEST(ended == (std::vector<std::uint64_t>{7, 8}));

    // nothing has changed since
    run_pass([](std::size_t, std::uint64_t) { HPX_TEST(false); });
}

// A connection made for a run of locality 1 that has ended doesn't reach the
// next run of the rank: e.g. one that waited while locality 0 started the
// pair over (see reaches_run in membership.hpp).
template <typename Policy>
void test_old_run_connection(std::size_t slots)
{
    using run = typename restart_fixture<Policy>::run;
    restart_fixture<Policy> f(slots);
    run run0(f.net, 0, slots);
    auto& members = run0.mailboxes.get_membership();

    // the run 7 of locality 1 joins, a message to it is made
    HPX_TEST(members.join(1, 7));
    HPX_TEST(members.change(1, member_state::joining, member_state::member));
    auto old_run = f.make_connection(run0, 1, make_message(10), 7);

    // it ends, locality 0 starts the pair over, the run 8 joins
    HPX_TEST(members.make_gone(1));
    HPX_TEST(run0.reset_gone());
    HPX_TEST(members.join(1, 8));
    HPX_TEST(members.change(1, member_state::joining, member_state::member));

    // the message to the run 7 fails, nothing reaches the run 8
    run0.sender.add(old_run);
    run0.drain();
    HPX_TEST_EQ(f.num_failed, 1);
    HPX_TEST_EQ(f.num_sent, 0);
    HPX_TEST_EQ(f.net.produced(0, 1), std::uint32_t(0));

    // a message to the run 8 goes out
    f.send(run0, 1, make_message(10), 8);
    run0.drain();
    HPX_TEST_EQ(f.net.produced(0, 1), num_pages(10, mtu));

    // one to whichever run is there doesn't fail (it may wait for credit:
    // nobody receives here)
    f.send(run0, 1, make_message(10));
    for (int i = 0; i != 100; ++i)
        run0.sender.background_work();
    HPX_TEST_EQ(f.num_failed, 1);
}

// A peer that is gone while a batch of a message to it, or the credit for a
// page of it, is still in flight: the connection keeps the peer reserved
// until that has completed, so the pair isn't reset under it (see
// reset_gone_peers). The transfers complete without the peer.
template <typename Policy>
void test_gone_while_in_flight(std::size_t slots)
{
    using run = typename restart_fixture<Policy>::run;
    restart_fixture<Policy> f(slots);
    int const delay = 3;
    run run0(f.net, 0, slots, delay);
    run run1(f.net, 1, slots, delay);
    f.connect(run0, run1);

    // locality 0 publishes the first batch of a message to locality 1
    f.send(run0, 1, make_message(3 * slots * payload));
    run0.sender.background_work();
    HPX_TEST(run0.sender.busy(1));

    // Locality 1 receives the first pages through its receiver, which
    // reserves the source while it does, and returns their credit. The
    // credit is in flight.
    f.net.deliver(1);
    for (int i = 0; i != 100 && !run1.mailboxes.transport().credit_in_flight(0);
        ++i)
    {
        run1.receiver.background_work(0, 1);
    }
    HPX_TEST(run1.mailboxes.transport().credit_in_flight(0));
    HPX_TEST(run1.receiver.has_pending());

    // Each learns that the other is gone. The message fails, the receive
    // too, but neither lets go of its peer before its transfer is done:
    // neither pair can be reset yet.
    HPX_TEST(run0.mailboxes.get_membership().make_gone(1));
    HPX_TEST(run1.mailboxes.get_membership().make_gone(0));

    run0.sender.background_work();
    HPX_TEST(run0.sender.busy(1));
    HPX_TEST(!run0.reset_gone());
    run1.receiver.background_work(0, 1);
    HPX_TEST(run1.receiver.has_pending());
    HPX_TEST(!run1.reset_gone());

    int polls = 0;
    for (; polls != 100 && run0.sender.busy(1); ++polls)
        run0.sender.background_work();
    HPX_TEST(!run0.sender.busy(1));
    HPX_TEST_LT(polls, delay + 1);
    HPX_TEST_EQ(f.num_failed, 1);

    // the receive ends once the credit has arrived, and releases the source
    for (int i = 0; run1.receiver.has_pending() && i != 100; ++i)
        run1.receiver.background_work(0, 1);
    HPX_TEST(!run1.receiver.has_pending());
    HPX_TEST(!run1.mailboxes.transport().credit_in_flight(0));
    run1.receiver.dispatch_received();

    // the pairs are started over then
    HPX_TEST(run0.reset_gone());
    HPX_TEST(run1.reset_gone());
}

// The handler of a message that has failed, as its destination is gone, may
// take long (it may wait for what the dead locality would have to answer): the
// destination is started over meanwhile.
template <typename Policy>
void test_reset_while_handler_runs(std::size_t slots)
{
    using fixture_type = restart_fixture<Policy>;
    using run = typename fixture_type::run;
    fixture_type f(slots);

    run run0(f.net, 0, slots);
    run run1(f.net, 1, slots);
    f.connect(run0, run1);
    auto& members = run0.mailboxes.get_membership();

    int num_called = 0;
    auto connection = run0.sender.create_connection(
        hpx::parcelset::locality(test_locality(1, 0)));
    connection->buffer_ = make_message(3 * slots * payload);
    connection->async_write(
        [&](hpx::error_code const& ec) {
            ++num_called;
            HPX_TEST(ec);
            HPX_TEST(run0.reset_gone());
            HPX_TEST(members.state(1) == member_state::absent);
        },
        nullptr);
    run0.sender.add(connection);

    // it is never received: it stops when the slots are full
    for (int i = 0; i != 100; ++i)
        run0.sender.background_work();
    HPX_TEST_EQ(num_called, 0);

    HPX_TEST(members.make_gone(1));
    HPX_TEST(!run0.reset_gone());
    run0.sender.background_work();
    HPX_TEST_EQ(num_called, 1);
    HPX_TEST(!run0.sender.has_pending());
}

// A receive from a peer that is gone while the credit for one of its pages
// is in flight ends as failed once that credit has arrived, not before.
// test_gone_while_in_flight drives the receive through the receiver, which
// doesn't show how the receive ended; this checks that with the connection
// itself.
template <typename Policy>
void test_receive_fails_after_credit(std::size_t slots)
{
    using run = typename restart_fixture<Policy>::run;
    using receiver_connection_type =
        typename restart_fixture<Policy>::receiver_connection_type;
    restart_fixture<Policy> f(slots);
    int const delay = 3;
    run run0(f.net, 0, slots, delay);
    run run1(f.net, 1, slots, delay);
    f.connect(run0, run1);

    f.send(run0, 1, make_message(3 * slots * payload));
    run0.sender.background_work();
    f.net.deliver(1);

    receiver_connection_type connection(0, run1.mailboxes, &run1.pp);
    for (int i = 0; i != 100 && !run1.mailboxes.transport().credit_in_flight(0);
        ++i)
    {
        HPX_TEST(!connection.receive());
    }
    HPX_TEST(run1.mailboxes.transport().credit_in_flight(0));

    HPX_TEST(run1.mailboxes.get_membership().make_gone(0));
    HPX_TEST(!connection.receive());    // the credit is still in flight

    bool done = false;
    for (int i = 0; !done && i != 100; ++i)
        done = connection.receive();
    HPX_TEST(done && connection.failed());
    HPX_TEST(!run1.mailboxes.transport().credit_in_flight(0));
    connection.dispatch_received();
}

template <typename Policy>
void test_starting_again()
{
    test_transport::credits = 0;
    for (std::size_t const slots :
        {std::size_t(1), std::size_t(2), std::size_t(8)})
    {
        test_receiver_starts_again<Policy>(slots);
        test_sender_starts_again<Policy>(slots);
        test_peer_leaves<Policy>(slots);
        test_reset_pass<Policy>(slots);
        test_old_run_connection<Policy>(slots);
        test_gone_while_in_flight<Policy>(slots);
        test_reset_while_handler_runs<Policy>(slots);
        test_receive_fails_after_credit<Policy>(slots);
    }
}

template <typename Policy>
void test_all()
{
    for (int const delay : {0, 1, 3})
    {
        for (std::size_t const slots :
            {std::size_t(1), std::size_t(2), std::size_t(8)})
        {
            for (std::size_t const credits :
                {std::size_t(0), std::size_t(1), (slots + 1) / 2})
            {
                test_transport::credits = credits;
                test_sizes<Policy>(slots, delay);
                test_send_now<Policy>(slots, delay);
                test_handler_without_reservation<Policy>(slots, delay);
                test_abort<Policy>(slots, delay);
                test_abort_second<Policy>(slots, delay);
                test_abort_credits<Policy>(slots, delay);
                test_queues<Policy>(slots, delay, false);
                test_queues<Policy>(slots, delay, true);
            }
        }
        test_damaged_pages<Policy>(delay);
        test_bad_counts<Policy>(delay);
    }
    test_too_large<Policy>();
    test_bad_destination<Policy>();
    test_mtu_words<Policy>();

    HPX_TEST_EQ(Policy::num_polls != 0, Policy::needs_poll);
}

int main()
{
    test_all<test_policy<false>>();
    test_all<test_policy<true>>();
    test_all<test_policy<false, private_tx_transport>>();
    test_all<test_policy<true, private_tx_transport>>();
    test_all<test_policy<false, direct_tx_transport>>();
    test_all<test_policy<true, direct_tx_transport>>();
    test_misaligned_pages();

    // peers that come and go
    test_all<test_policy<false, dynamic_transport>>();
    test_starting_again<test_policy<false, dynamic_transport>>();
    test_starting_again<test_policy<true, dynamic_transport>>();
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
