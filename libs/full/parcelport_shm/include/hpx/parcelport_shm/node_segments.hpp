//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_SHM)
#include <hpx/modules/parcelport_mailbox.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/parcelport_shm/locality.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::parcelset::policies::shm {

    // A run of a locality on this node, as the directory knows it: its slot,
    // the generation of the run, and the descriptor of its segment, on which
    // it holds an exclusive lock (flock) for as long as it runs.
    struct run_slot
    {
        std::uint64_t generation = 0;
        std::size_t slot = 0;
        int segment = -1;    // -1: no slot was free
    };

    // Whether the run that holds the lock of a segment has ended, asked
    // through a descriptor of this process for the segment: it can take a
    // shared lock then. It can't while the owner holds its exclusive one,
    // also while it is only stopped (SIGSTOP, a debugger), and it can once
    // the owner has ended, however it ended. Shared requests don't disturb
    // each other: two processes that ask at the same time both get the
    // answer. The lock is given back at once.
    HPX_EXPORT bool run_has_ended(int segment) noexcept;

    // The directory of the localities of one application on this node: a
    // POSIX shared-memory object, /hpx-shm-<uid>-<key>, with a header and a
    // table of slots. The user id keeps the applications of two users with
    // the same key apart. A slot holds the generation of the run in it (0:
    // free) and its process id. A process takes a slot under the lock
    // (flock) of the directory: a free one, or one whose run has ended. The
    // slot is the rank of the locality in the mailbox. The header holds the
    // number of slots and the node id (see node_id), a random number written
    // when the directory is made.
    //
    // A directory in which no run is alive anymore (e.g. all processes of
    // the application were killed) is made anew when it is opened, also with
    // another number of slots. One with a run that is alive and another
    // number of slots is refused.
    //
    // Each run has a segment of its own,
    // /hpx-shm-<uid>-<key>-<slot>-<generation>,
    // which holds its mailbox (see node_segments): a write of an earlier run
    // goes to the segment of that run, which nobody reads anymore. Whoever
    // finds a run that has ended removes its segment; a run that ends
    // normally removes its own.
    //
    // The last one to close the directory while no slot is taken removes it
    // as well. A process that opens it, or takes a slot in it, checks, once
    // it has the lock, that it has the one that has the name: it may have
    // opened it right before it was removed.
    class HPX_EXPORT slot_directory
    {
    public:
        // Opens the directory of the given key, creates it if there is none.
        // All processes have to use the same number of slots (peers).
        slot_directory(std::string const& key, std::size_t peers);
        ~slot_directory();

        slot_directory(slot_directory const&) = delete;
        slot_directory(slot_directory&&) = delete;
        slot_directory& operator=(slot_directory const&) = delete;
        slot_directory& operator=(slot_directory&&) = delete;

        [[nodiscard]] std::size_t peers() const noexcept
        {
            return peers_;
        }

        // the node id of the directory, as it was when this process opened
        // it or took a slot last
        [[nodiscard]] node_id node() const noexcept
        {
            return node_;
        }

        // the name of the segment of the given run
        [[nodiscard]] std::string segment_name(
            std::size_t slot, std::uint64_t generation) const;

        // The generation of the run in a slot, 0 if it is free. Read without
        // the lock: it may be changing.
        [[nodiscard]] std::uint64_t generation(std::size_t slot) const noexcept;

        // Takes a slot for a new run: the first one that is free, or whose
        // run has ended (its segment is removed then), with a new generation,
        // and creates and locks the segment of the run, still empty. Returns
        // a run without a segment if all slots are taken. A slot whose
        // segment can't be opened for another reason than that it is gone
        // (e.g. no descriptors are left) is taken for one that is alive.
        [[nodiscard]] run_slot take_slot();

        // Ends a run: removes its segment, frees its slot, and gives its lock
        // back.
        void release_slot(run_slot& run) noexcept;

        // Holds the lock of the directory.
        class scoped_lock
        {
        public:
            explicit scoped_lock(slot_directory const& directory) noexcept;
            ~scoped_lock();

            scoped_lock(scoped_lock const&) = delete;
            scoped_lock& operator=(scoped_lock const&) = delete;

        private:
            slot_directory const& directory_;
        };

    private:
        void open_locked();
        [[nodiscard]] bool has_the_name() const noexcept;
        [[nodiscard]] bool still_usable() const noexcept;

        // whether the run in a slot has ended, with the lock held
        [[nodiscard]] bool slot_has_ended(
            std::size_t slot, std::uint64_t generation) const;

        std::string prefix_;    // /hpx-shm-<uid>-<key>
        std::uint64_t* table_ = nullptr;
        std::size_t bytes_ = 0;
        std::size_t peers_ = 0;
        node_id node_;
        int fd_ = -1;
    };

    // The memory of the localities of an application on one node, and the
    // protocol by which they join and leave each other.
    //
    // Each run maps its own segment and the segments of the peers it
    // exchanges messages with. It writes into those (pages, counters,
    // control words) and reads only its own. The beginning of a segment is
    // its control area: a header with the settings of the owner, and a
    // control block for each peer, written by that peer only.
    //
    // Peers come and go: a locality may start after the others, leave or
    // die, while the others go on. Whether a run has ended tells the lock on
    // its segment (see run_has_ended), with no heartbeats and no time
    // limits. Each run keeps a thread (the control thread) that answers the
    // peers that join and watches the runs of the others, also while all
    // worker threads of HPX are busy.
    class node_segments
    {
    public:
        using membership_type = mailbox::membership<true>;

        // The control area, at the beginning of a segment: a header and one
        // control block of 64 bytes for each peer, up to the next 4 KB, so
        // that the pages of the mailbox start at a page of memory.
        static constexpr std::size_t control_size(
            std::size_t const num_pes) noexcept
        {
            constexpr std::size_t block = 64;
            constexpr std::size_t page = 4096;
            return ((num_pes + 1) * block + page - 1) / page * page;
        }

        // Takes a slot in the directory of the application on this node, and
        // creates the segment of the run, as large as the mailboxes of the
        // settings (hpx.parcel.shm.peers, mtu, slots, checksum), with its
        // memory reserved. Unless the parcelport isn't enabled
        // (hpx.parcel.shm.enable, or networking is off). A process that
        // can't use the parcelport (all slots are taken, /dev/shm is full,
        // the directory can't be used) goes on without it, with a warning:
        // this sets hpx.parcel.shm.enable to 0. TCP connects it with the
        // others then. This never ends the program.
        static void init(util::runtime_configuration& cfg);

        [[nodiscard]] static bool enabled() noexcept;
        // the slot of this run
        [[nodiscard]] static int rank() noexcept;
        // the number of slots
        [[nodiscard]] static int num_peers() noexcept;
        [[nodiscard]] static std::string get_processor_name();

        // Greets the peers that run, and waits until each has made this one
        // a member and has become one here (see the source). Starts the
        // control thread, which keeps 'members' up to date from then on.
        // Returns the segment of this run, made by init() for this layout.
        // The peers have to use the same settings (the layout and the
        // checksum): this throws if one of the peers that run has other
        // ones.
        [[nodiscard]] static unsigned char* connect(membership_type& members,
            mailbox::mailbox_layout const& layout, bool checksum);

        // Where the segment of each peer is mapped, nullptr for one that
        // isn't: the mailbox writes to a peer only while it is reachable,
        // and its segment is mapped before it becomes a member and unmapped
        // only once it is absent again. Valid from connect() to disconnect().
        [[nodiscard]] static std::atomic<unsigned char*> const*
        segments() noexcept;

        // Stops the control thread, before 'members' goes away, and ends this
        // run: its slot is free again, and its segment is removed.
        static void disconnect() noexcept;

        // The final barrier: tells the peers that this run has sent all it
        // will send. It doesn't wait for them (see the source).
        static void barrier() noexcept;

        // Whether a peer has entered its final barrier: it has published all
        // it will send.
        [[nodiscard]] static bool finished(std::size_t pe) noexcept;

        // Whether the run of a peer can't write into the segment of this one
        // anymore: it has finished, it has ended (its lock is free, or a new
        // run has its slot), or it has dropped this run (see the source).
        [[nodiscard]] static bool stopped(std::size_t pe) noexcept;

        // for the report written if the shutdown gives up waiting
        static void describe(
            std::size_t pe, char* buffer, std::size_t size) noexcept;

        // Ends the run if disconnect() hasn't (e.g. the parcelport wasn't
        // created), and closes the directory. Called when the parcelport's
        // factory is destroyed.
        static void finalize() noexcept;
    };
}    // namespace hpx::parcelset::policies::shm

#include <hpx/config/warnings_suffix.hpp>

#endif
