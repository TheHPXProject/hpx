//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_SHM)
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/parcelport_mailbox.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/modules/util.hpp>
#include <hpx/parcelport_shm/node_segments.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <iterator>
#include <memory>
#include <mutex>
#include <random>
#include <ranges>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace hpx::parcelset::policies::shm {

    namespace {

        // A word in shared memory that another process writes or reads.
        std::uint64_t get(std::uint64_t& word) noexcept
        {
            return hpx::atomic_ref<std::uint64_t>(word).load(
                std::memory_order_acquire);
        }

        // Everything written before is seen by whoever reads this word.
        void put(std::uint64_t& word, std::uint64_t const value) noexcept
        {
            hpx::atomic_ref<std::uint64_t>(word).store(
                value, std::memory_order_release);
        }

        std::string system_error() noexcept
        {
            return std::strerror(errno);
        }

        // Sizes a shared memory object of size 0 and reserves its memory.
        // ftruncate reserves nothing: a page that can't be had when it is
        // first touched, in a full /dev/shm, is a SIGBUS in whichever process
        // touches it. posix_fallocate sets the size only once all memory is
        // reserved, and leaves it at 0 if it can't (tmpfs): another process
        // sees an object of size 0 or one that is backed. 0 or the error.
        int reserve(int const fd, std::size_t const bytes) noexcept
        {
            int error = 0;
            do
            {
                error = ::posix_fallocate(fd, 0, static_cast<off_t>(bytes));
            } while (error == EINTR);
            return error;
        }

        // Whether an object is this user's alone. 0600 applies only to an
        // object that the call creates: one that another user has made under
        // the name keeps that user as its owner and its mode.
        bool is_private(int const fd) noexcept
        {
            struct stat st = {};
            return ::fstat(fd, &st) == 0 && st.st_uid == ::geteuid() &&
                (st.st_mode & (S_IRWXG | S_IRWXO)) == 0;
        }

        // The directory: a header of 8 words (what it is and its format,
        // the number of slots, and the node id in two words), then a slot of
        // two words for each peer (the generation of its run, 0: free, and
        // its process id).
        constexpr std::size_t header_words = 8;
        constexpr std::size_t slot_words = 2;
        constexpr std::size_t magic_word = 0;
        constexpr std::size_t peers_word = 1;
        constexpr std::size_t node_high_word = 2;
        constexpr std::size_t node_low_word = 3;

        // the first word of the directory: what it is, and its format
        constexpr std::uint64_t directory_magic = 0x6870782d64697202;

        constexpr std::size_t directory_bytes(std::size_t const peers) noexcept
        {
            return (header_words + slot_words * peers) * sizeof(std::uint64_t);
        }

        // Only letters, digits, '.', '-' and '_' in the names of the shared
        // memory objects: the key comes from an address, or from a setting.
        // The user id keeps apart the applications of users that use the
        // same key: the objects are this user's alone (0600, is_private).
        std::string name_of(std::string key)
        {
            std::ranges::replace_if(
                key,
                [](unsigned char const c) {
                    return !std::isalnum(c) && c != '.' && c != '-' && c != '_';
                },
                '_');
            return hpx::util::format("/hpx-shm-{}-{}", ::getuid(), key);
        }

        // A random number, odd so that it is never 0.
        std::uint64_t new_generation()
        {
            std::random_device random;
            return (static_cast<std::uint64_t>(random()) << 32 | random()) | 1;
        }

        std::size_t round_to_page(std::size_t const bytes) noexcept
        {
            auto const page = static_cast<std::size_t>(::sysconf(_SC_PAGESIZE));
            return (bytes + page - 1) / page * page;
        }

        auto all_slots(std::size_t const peers) noexcept
        {
            return std::views::iota(static_cast<std::size_t>(0), peers);
        }
    }    // namespace

    bool run_has_ended(int const segment) noexcept
    {
        if (::flock(segment, LOCK_SH | LOCK_NB) != 0)
        {
            return false;    // EWOULDBLOCK: its owner holds it
        }
        ::flock(segment, LOCK_UN);
        return true;
    }

    slot_directory::scoped_lock::scoped_lock(
        slot_directory const& directory) noexcept
      : directory_(directory)
    {
        while (::flock(directory_.fd_, LOCK_EX) != 0 && errno == EINTR)
        {
        }
    }

    // the directory may have been opened again meanwhile, see take_slot
    slot_directory::scoped_lock::~scoped_lock()
    {
        if (directory_.fd_ >= 0)
        {
            ::flock(directory_.fd_, LOCK_UN);
        }
    }

    slot_directory::slot_directory(std::string const& key, std::size_t peers)
      : prefix_(name_of(key))
      , bytes_(directory_bytes(peers))
      , peers_(peers)
    {
        // the names of the segments add up to 38 characters to this one
        if (prefix_.size() > 200)
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "shm::slot_directory::slot_directory",
                "the key of the application, '{}', is too long (hpx.parcel."
                "shm.key, or hpx.agas.address and hpx.agas.port)",
                key);
        }
        open_locked();
        ::flock(fd_, LOCK_UN);
    }

    // Whether the directory that this process has open is the one that has
    // the name: 0 if it is, ENOENT if the name is gone (the last process
    // that closed it may have removed it) or names another one, otherwise
    // the error that opening it gave (no descriptors left: EMFILE, ENFILE).
    int slot_directory::name_error() const noexcept
    {
        int const again = ::shm_open(prefix_.c_str(), O_RDWR, 0);
        if (again < 0)
        {
            return errno;
        }
        struct stat opened = {};
        struct stat named = {};
        int error = 0;
        if (::fstat(fd_, &opened) != 0 || ::fstat(again, &named) != 0)
        {
            error = errno;
        }
        else if (opened.st_ino != named.st_ino || opened.st_dev != named.st_dev)
        {
            error = ENOENT;
        }
        ::close(again);
        return error;
    }

    // Opens the directory, creates it if there is none, and returns with its
    // lock held.
    void slot_directory::open_locked()
    {
        for (;;)
        {
            fd_ = ::shm_open(prefix_.c_str(), O_RDWR | O_CREAT, 0600);
            if (fd_ < 0)
            {
                HPX_THROW_EXCEPTION(hpx::error::network_error,
                    "shm::slot_directory::open_locked",
                    "can't open the directory {}: {}", prefix_, system_error());
            }
            if (!is_private(fd_))
            {
                ::close(fd_);
                fd_ = -1;
                HPX_THROW_EXCEPTION(hpx::error::network_error,
                    "shm::slot_directory::open_locked",
                    "the directory {} belongs to another user or others can "
                    "open it: remove it if no program of this user runs",
                    prefix_);
            }
            while (::flock(fd_, LOCK_EX) != 0 && errno == EINTR)
            {
            }
            int const error = name_error();
            if (error == 0)
            {
                break;
            }
            ::close(fd_);    // gives the lock back
            fd_ = -1;
            if (error != ENOENT)
            {
                HPX_THROW_EXCEPTION(hpx::error::network_error,
                    "shm::slot_directory::open_locked",
                    "can't open the directory {} again: {}", prefix_,
                    std::strerror(error));
            }
        }

        auto const fail = [&](hpx::error const error, std::string const& what) {
            ::close(fd_);    // gives the lock back
            fd_ = -1;
            HPX_THROW_EXCEPTION(
                error, "shm::slot_directory::open_locked", "{}", what);
        };

        struct stat st = {};
        if (::fstat(fd_, &st) != 0)
        {
            fail(hpx::error::network_error,
                hpx::util::format("can't read the size of the directory {}: {}",
                    prefix_, system_error()));
        }
        auto const size = static_cast<std::size_t>(st.st_size);

        // What is there: nothing (it was just created), a directory to use,
        // or what runs that have ended have left.
        std::uint64_t* found = nullptr;
        if (size >= directory_bytes(0))
        {
            void* const mapped = ::mmap(
                nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
            if (mapped == MAP_FAILED)
            {
                fail(hpx::error::network_error,
                    hpx::util::format("can't map the directory {}: {}", prefix_,
                        system_error()));
            }
            found = static_cast<std::uint64_t*>(mapped);
        }

        std::uint64_t const magic = found ? get(found[magic_word]) : 0;
        std::uint64_t const peers = found ? get(found[peers_word]) : 0;
        if (magic == directory_magic && peers == peers_ && size == bytes_)
        {
            table_ = found;
            node_ =
                node_id{get(found[node_high_word]), get(found[node_low_word])};
            return;
        }

        // A directory of another format: whether a run in it is alive can't
        // be told.
        if (magic != directory_magic && magic != 0)
        {
            ::munmap(found, size);
            fail(hpx::error::bad_parameter,
                hpx::util::format(
                    "the directory {} was made by another version of HPX: "
                    "remove it if no program of that version runs",
                    prefix_));
        }

        // Another number of slots: refused if a run in it is alive, all
        // localities of an application on a node have to use the same. If
        // none is, the application that made it has ended (e.g. all its
        // processes were killed), and what its runs left is removed. A
        // directory without its header was left by a process that died
        // while it made it: no slot was taken in it.
        if (magic == directory_magic && size == directory_bytes(peers))
        {
            auto const slot_words_of = [&](std::size_t const slot) {
                return get(found[header_words + slot_words * slot]);
            };
            bool const alive =
                std::ranges::any_of(all_slots(peers), [&](std::size_t slot) {
                    std::uint64_t const g = slot_words_of(slot);
                    return g != 0 && !slot_has_ended(slot, g);
                });
            if (alive)
            {
                ::munmap(found, size);
                fail(hpx::error::bad_parameter,
                    hpx::util::format(
                        "the directory {} has {} slots, this locality uses "
                        "{}: all localities of an application on a node have "
                        "to use the same hpx.parcel.shm.peers",
                        prefix_, peers, peers_));
            }
            std::ranges::for_each(all_slots(peers), [&](std::size_t slot) {
                if (std::uint64_t const g = slot_words_of(slot); g != 0)
                {
                    ::shm_unlink(segment_name(slot, g).c_str());
                }
            });
        }
        if (found != nullptr)
        {
            ::munmap(found, size);
        }

        // Made anew: zeroed, all slots are free. The header is written last,
        // with a new node id.
        if (::ftruncate(fd_, 0) != 0)
        {
            fail(hpx::error::network_error,
                hpx::util::format("can't size the directory {}: {}", prefix_,
                    system_error()));
        }
        if (int const error = reserve(fd_, bytes_); error != 0)
        {
            fail(hpx::error::network_error,
                hpx::util::format("can't reserve the {} bytes of the directory "
                                  "{} in /dev/shm: {}",
                    bytes_, prefix_, std::strerror(error)));
        }
        void* const table =
            ::mmap(nullptr, bytes_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
        if (table == MAP_FAILED)
        {
            fail(hpx::error::network_error,
                hpx::util::format(
                    "can't map the directory {}: {}", prefix_, system_error()));
        }
        table_ = static_cast<std::uint64_t*>(table);
        node_ = node_id{new_generation(), new_generation()};
        put(table_[node_high_word], node_.high);
        put(table_[node_low_word], node_.low);
        put(table_[peers_word], peers_);
        put(table_[magic_word], directory_magic);
    }

    // Whether the directory that this process has open is still the one to
    // use: the one that has the name, in the format this process has opened
    // it with. The last process that closed it may have removed it, or one
    // that opened it with another number of slots, when no run was alive,
    // may have made it anew.
    bool slot_directory::still_usable() const noexcept
    {
        struct stat st = {};
        return name_error() == 0 && ::fstat(fd_, &st) == 0 &&
            static_cast<std::size_t>(st.st_size) == bytes_ &&
            get(table_[magic_word]) == directory_magic &&
            get(table_[peers_word]) == peers_ &&
            get(table_[node_high_word]) == node_.high &&
            get(table_[node_low_word]) == node_.low;
    }

    // The last one removes the directory, and the segments of the runs that
    // have ended without removing theirs.
    slot_directory::~slot_directory()
    {
        if (fd_ < 0)
        {
            return;
        }
        // One made anew, with another number of slots, belongs to others now.
        // Looked at under the lock: that is made anew under it (truncated
        // first, a read of the old mapping then would be a SIGBUS), and the
        // name is removed only under it.
        {
            scoped_lock const lock(*this);
            if (still_usable())
            {
                bool const taken = std::ranges::any_of(
                    all_slots(peers_), [&](std::size_t slot) {
                        std::uint64_t const g = generation(slot);
                        return g != 0 && !slot_has_ended(slot, g);
                    });
                if (!taken)
                {
                    std::ranges::for_each(
                        all_slots(peers_), [&](std::size_t const slot) {
                            if (std::uint64_t const g = generation(slot);
                                g != 0)
                            {
                                ::shm_unlink(segment_name(slot, g).c_str());
                            }
                        });
                    ::shm_unlink(prefix_.c_str());
                }
            }
        }    // the lock is given back before the descriptor is closed
        ::munmap(table_, bytes_);
        ::close(fd_);
    }

    std::string slot_directory::segment_name(
        std::size_t const slot, std::uint64_t const generation) const
    {
        return hpx::util::format("{}-{}-{:016x}", prefix_, slot, generation);
    }

    std::uint64_t slot_directory::generation(
        std::size_t const slot) const noexcept
    {
        HPX_ASSERT(slot < peers_);
        return get(table_[header_words + slot_words * slot]);
    }

    // A run whose segment is gone has ended as well: it takes its slot
    // before it creates its segment, and it removes it only when it ends.
    // Only that, ENOENT: a segment that can't be opened for another reason
    // (no descriptors left, EMFILE or ENFILE) may belong to a run that is
    // alive, whose slot mustn't be taken.
    bool slot_directory::slot_has_ended(
        std::size_t const slot, std::uint64_t const generation) const
    {
        int const fd =
            ::shm_open(segment_name(slot, generation).c_str(), O_RDWR, 0);
        if (fd < 0)
        {
            return errno == ENOENT;
        }
        bool const ended = run_has_ended(fd);
        ::close(fd);
        return ended;
    }

    run_slot slot_directory::take_slot()
    {
        scoped_lock const lock(*this);

        // The last process that closed the directory may have removed it
        // since this one has opened it, or one may have made it anew: a slot
        // is taken in the one that has the name, in its format now.
        if (!still_usable())
        {
            ::munmap(table_, bytes_);
            table_ = nullptr;
            ::close(fd_);
            fd_ = -1;
            open_locked();
        }

        auto const slots = all_slots(peers_);
        auto const it = std::ranges::find_if(slots, [&](std::size_t slot) {
            std::uint64_t const g = generation(slot);
            return g == 0 || slot_has_ended(slot, g);
        });
        if (it == slots.end())
        {
            return {};
        }

        std::size_t const slot = *it;
        std::uint64_t& generation_word =
            table_[header_words + slot_words * slot];
        std::uint64_t& pid_word = table_[header_words + slot_words * slot + 1];

        // what the run before has left
        std::uint64_t const earlier = get(generation_word);
        if (earlier != 0)
        {
            ::shm_unlink(segment_name(slot, earlier).c_str());
        }

        std::uint64_t generation = new_generation();
        while (generation == earlier)
        {
            generation = new_generation();
        }

        // The slot first, then the segment: if this process ends in between,
        // the segment isn't found, and the run has ended for the others.
        put(pid_word, static_cast<std::uint64_t>(::getpid()));
        put(generation_word, generation);

        std::string const name = segment_name(slot, generation);
        int const fd =
            ::shm_open(name.c_str(), O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd < 0 || ::flock(fd, LOCK_EX | LOCK_NB) != 0)
        {
            std::string const error = system_error();
            if (fd >= 0)
            {
                ::close(fd);
                ::shm_unlink(name.c_str());
            }
            put(generation_word, 0);
            put(pid_word, 0);
            HPX_THROW_EXCEPTION(hpx::error::network_error,
                "shm::slot_directory::take_slot",
                "can't create the segment {}: {}", name, error);
        }
        return {generation, slot, fd};
    }

    void slot_directory::release_slot(run_slot& run) noexcept
    {
        if (run.segment < 0)
        {
            return;
        }

        // The lock of the segment is given back last: until then, the others
        // take the run for one that still runs.
        scoped_lock const lock(*this);
        ::shm_unlink(segment_name(run.slot, run.generation).c_str());
        std::uint64_t& generation_word =
            table_[header_words + slot_words * run.slot];
        if (get(generation_word) == run.generation)
        {
            put(table_[header_words + slot_words * run.slot + 1], 0);
            put(generation_word, 0);
        }
        ::close(run.segment);
        run = run_slot{};
    }

    namespace {

        // At the beginning of a segment: what the segment holds and the
        // settings of its owner, which every peer has to share. Written once,
        // under the lock of the directory, before anybody can map it.
        struct segment_header
        {
            std::uint64_t magic;
            std::uint64_t num_pes;
            std::uint64_t slots;
            std::uint64_t mtu;
            std::uint64_t checksum;
            std::uint64_t bytes;
            std::uint64_t unused[2];
        };
        static_assert(sizeof(segment_header) == 64);

        // The tag changes with every change of what the peers write into the
        // control area, or of the locality's format: a program from before
        // it is refused as one with other settings is.
        constexpr std::uint64_t segment_magic = 0x6870782d73686d01;

        // One for each peer, after the header, written by that peer only.
        // Each word holds the generation of the run of the peer that wrote
        // it: the segment belongs to one run of this locality, so what was
        // written into it is meant for this run, and the generation says
        // which run of the peer it comes from.
        struct control
        {
            std::uint64_t greeting;    // it greets this run
            std::uint64_t echo;        // it has made this run a member
            std::uint64_t finished;    // it has entered its final barrier
            std::uint64_t dropped;     // it has dropped this run
            std::uint64_t unused[4];
        };
        static_assert(sizeof(control) == 64);

        segment_header& header_of(unsigned char* const segment) noexcept
        {
            void* const header = segment;
            return *static_cast<segment_header*>(header);
        }

        control& control_at(
            unsigned char* const segment, std::size_t const pe) noexcept
        {
            void* const controls = segment;
            return static_cast<control*>(controls)[pe + 1];
        }

        // What the control thread and connect() keep about the segment of a
        // peer they have mapped, and about the runs of the peer they have
        // seen. Set up by connect(), then used by the control thread alone.
        struct peer
        {
            unsigned char* base = nullptr;
            std::uint64_t generation = 0;      // the run that is mapped
            std::uint64_t greeted = 0;         // greeted by connect()
            std::uint64_t to_greet = 0;        // to be greeted, see greet
            std::uint64_t answered = 0;        // the run that joined last
            std::uint64_t refused = 0;         // a run not taken in
            std::uint64_t dropped_sent = 0;    // told that it was dropped
            int fd = -1;                       // for the test of its lock
        };

        enum class map_result : std::uint8_t
        {
            mapped,
            // its owner hasn't sized it or written its header yet, or this
            // process can't map it now (no descriptors or address space
            // left): tried again later
            not_ready,
            gone,    // its segment doesn't exist anymore
            other_settings,
        };

        // set by init(), cleared by disconnect()
        std::unique_ptr<slot_directory> directory;
        run_slot this_run;
        std::size_t num_pes = 0;
        unsigned char* mine = nullptr;    // the segment of this run
        std::size_t segment_bytes = 0;

        // the node id of the directory, see this_node(); kept after the run,
        // for the localities that are still around
        node_id this_node_id;
        std::chrono::milliseconds control_period{10};
        std::chrono::seconds connect_timeout{60};

        // set by connect(), cleared by disconnect()
        mailbox::mailbox_layout layout;
        node_segments::membership_type* members = nullptr;
        std::vector<peer> peers;

        // Per peer: where its segment is mapped (see node_segments::
        // segments), and whether the run that is mapped has ended (see
        // node_segments::stopped). Written by connect() and the control
        // thread, read by the HPX threads.
        std::unique_ptr<std::atomic<unsigned char*>[]> bases;
        std::unique_ptr<std::atomic<bool>[]> ended;

        // Held by barrier(), which runs on another thread, while it writes
        // into the segments of peers it has seen to be reachable, and by the
        // control thread while it unmaps a segment.
        std::mutex map_mtx;

        std::thread control_thread;
        std::atomic<bool> control_stop{false};

        // set once this run enters its final barrier, read by the control
        // thread: it takes in no new members then
        std::atomic<bool> leaving{false};

        // what this run writes into the header of its segment
        segment_header settings;

        map_result map_peer(
            std::size_t const pe, std::uint64_t const generation)
        {
            std::string const name = directory->segment_name(pe, generation);
            int const fd = ::shm_open(name.c_str(), O_RDWR, 0);
            if (fd < 0)
            {
                return errno == ENOENT ? map_result::gone :
                                         map_result::not_ready;
            }

            // Not sized yet: its lock may not be taken yet either (see
            // take_slot), so the lock tells nothing here.
            struct stat st = {};
            if (::fstat(fd, &st) != 0 || st.st_size == 0)
            {
                ::close(fd);
                return map_result::not_ready;
            }
            if (static_cast<std::size_t>(st.st_size) != segment_bytes)
            {
                ::close(fd);
                return map_result::other_settings;
            }

            void* const mapped = ::mmap(nullptr, segment_bytes,
                PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (mapped == MAP_FAILED)
            {
                ::close(fd);
                return map_result::not_ready;
            }
            auto* const base = static_cast<unsigned char*>(mapped);

            // the header is written last, under the lock of the directory
            segment_header& theirs = header_of(base);
            if (get(theirs.magic) == 0)
            {
                // or it died before it wrote the header: not looked at
                // again. A sized segment is locked (take_slot locks it before
                // init sizes it).
                bool const ended = run_has_ended(fd);
                ::munmap(mapped, segment_bytes);
                ::close(fd);
                return ended ? map_result::gone : map_result::not_ready;
            }
            if (get(theirs.magic) != settings.magic ||
                get(theirs.num_pes) != settings.num_pes ||
                get(theirs.slots) != settings.slots ||
                get(theirs.mtu) != settings.mtu ||
                get(theirs.checksum) != settings.checksum ||
                get(theirs.bytes) != settings.bytes)
            {
                ::munmap(mapped, segment_bytes);
                ::close(fd);
                return map_result::other_settings;
            }

            peer& p = peers[pe];
            p.base = base;
            p.generation = generation;
            p.fd = fd;
            // before the peer becomes a member (a release as well)
            bases[pe].store(base, std::memory_order_release);
            return map_result::mapped;
        }

        // Only for a peer that is absent (or not set up yet): the mailbox
        // doesn't write into its segment then, and barrier() writes only
        // into those of peers that are reachable. Removes the segment of a
        // run that has ended.
        void unmap_peer(std::size_t const pe, bool const remove) noexcept
        {
            peer& p = peers[pe];
            {
                std::lock_guard<std::mutex> const l(map_mtx);
                bases[pe].store(nullptr, std::memory_order_relaxed);
                ::munmap(p.base, segment_bytes);
            }
            if (remove)
            {
                ::shm_unlink(directory->segment_name(pe, p.generation).c_str());
            }
            ::close(p.fd);
            p.base = nullptr;
            p.generation = 0;
            p.fd = -1;
        }

        // Whether the run whose segment is mapped has ended: its lock is
        // free, or its slot holds another run (which took the slot only once
        // this one had ended).
        bool mapped_run_is_over(std::size_t const pe) noexcept
        {
            peer const& p = peers[pe];
            return directory->generation(pe) != p.generation ||
                run_has_ended(p.fd);
        }

        // Clears the two counters that the given peer writes into this
        // segment: the pages it has produced for this one, and those of this
        // one it has consumed. The mailbox has reset them when it started the
        // earlier run of the peer over (mailbox_array::reset_pair), but that
        // run may have returned a credit after it had finished (see
        // node_segments::stopped). Only before the new run is answered: it
        // writes nothing here before.
        void clear_received(std::size_t const pe) noexcept
        {
            std::size_t const n = layout.num_pes;
            std::size_t const me = layout.my_pe;
            void* const produced = mine + layout.produced_offset();
            void* const consumed = mine + layout.consumed_offset();
            hpx::atomic_ref<std::uint32_t>(
                static_cast<std::uint32_t*>(produced)[pe * n + me])
                .store(0, std::memory_order_relaxed);
            hpx::atomic_ref<std::uint32_t>(
                static_cast<std::uint32_t*>(consumed)[me * n + pe])
                .store(0, std::memory_order_relaxed);
        }

        // Greets the run of a peer that connect() has found in the directory:
        // maps its segment and writes the generation of this run into the
        // control block of this one there. Returns false if that is to be
        // tried again (see map_result::not_ready). A run with other settings
        // ends the start of this one if it is found by connect() (throw_if),
        // and is left alone otherwise.
        bool greet(std::size_t const pe, std::uint64_t const generation,
            bool const throw_if)
        {
            peer& p = peers[pe];
            switch (map_peer(pe, generation))
            {
            case map_result::mapped:
                break;
            case map_result::not_ready:
                return false;
            case map_result::gone:
                return true;
            case map_result::other_settings:
                p.refused = generation;
                if (throw_if)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "shm::node_segments::connect",
                        "the settings of the run in slot {} differ from "
                        "those of slot {} (mtu {}, slots {}, checksum {}, {} "
                        "peers): all localities on a node have to use the "
                        "same values of hpx.parcel.shm.mtu, slots, checksum "
                        "and peers",
                        pe, this_run.slot, settings.mtu, settings.slots,
                        settings.checksum, settings.num_pes);
                }
                hpx::util::format_to(std::cerr,
                    "shm: slot {}: the run in slot {} has other settings "
                    "(hpx.parcel.shm.mtu, slots, checksum, peers), it "
                    "doesn't take part\n",
                    this_run.slot, pe);
                return true;
            }
            if (run_has_ended(p.fd))
            {
                unmap_peer(pe, true);
                return true;
            }
            put(control_at(p.base, this_run.slot).greeting,
                this_run.generation);
            p.greeted = generation;
            return true;
        }

        // Takes the given run of an absent peer in: it has greeted this one,
        // or has answered its greeting. Its segment is mapped, it joins, it
        // becomes a member, and it is told so (the echo). A run that has
        // ended, or has other settings, isn't taken in, and not looked at
        // again.
        void admit(std::size_t const pe, std::uint64_t const generation)
        {
            using mailbox::member_state;

            peer& p = peers[pe];
            if (directory->generation(pe) != generation)
            {
                p.refused = generation;    // it has ended already
                return;
            }

            // the segment of an earlier run is still mapped
            if (p.fd >= 0 && p.generation != generation)
            {
                unmap_peer(pe, mapped_run_is_over(pe));
            }
            if (p.fd < 0)
            {
                switch (map_peer(pe, generation))
                {
                case map_result::mapped:
                    break;
                case map_result::not_ready:
                    return;    // it sizes its segment before it greets
                case map_result::gone:
                    p.refused = generation;
                    return;
                case map_result::other_settings:
                    p.refused = generation;
                    hpx::util::format_to(std::cerr,
                        "shm: slot {}: the run in slot {} has other settings "
                        "(hpx.parcel.shm.mtu, slots, checksum, peers), it "
                        "doesn't take part\n",
                        this_run.slot, pe);
                    return;
                }
            }
            if (run_has_ended(p.fd))
            {
                p.refused = generation;    // unmapped by the next step
                return;
            }

            if (p.answered != 0)
            {
                clear_received(pe);
            }
            ended[pe].store(false, std::memory_order_relaxed);

            // The generation of the run is its generation in the membership
            // (join), which the localities of the run carry. The join fails
            // if an HPX thread has changed the state meanwhile: the greeting
            // is looked at again next time.
            if (!members->join(pe, generation))
            {
                return;
            }
            p.answered = generation;
            p.to_greet = 0;

            // Answered only if it is a member: an HPX thread may have made it
            // gone meanwhile (it has disconnected it), and a peer that sees
            // its greeting answered takes this one for a member.
            if (members->change(
                    pe, member_state::joining, member_state::member))
            {
                put(control_at(p.base, this_run.slot).echo,
                    this_run.generation);
            }
        }

        // Answers the peers that greet this one, and watches the runs of the
        // others. Runs on the control thread only.
        void control_step()
        {
            using mailbox::member_state;

            bool const is_leaving = leaving.load(std::memory_order_relaxed);
            for (std::size_t const pe : all_slots(num_pes))
            {
                if (pe == this_run.slot)
                {
                    continue;
                }

                peer& p = peers[pe];
                control& c = control_at(mine, pe);
                member_state const state = members->state(pe);

                bool const over = p.fd >= 0 && mapped_run_is_over(pe);
                if (over)
                {
                    ended[pe].store(true, std::memory_order_relaxed);
                }

                // A run that is a member (or joins, or leaves) and has ended.
                // Without having entered its final barrier it has died, or its
                // start has failed after this one had made it a member: it is
                // gone at once. One that has entered it has published all it
                // will send: it leaves, and once the mailbox has read what it
                // sent, it is gone. HPX disconnects it as well, but may do so
                // much later, and it reads nothing anymore.
                bool const joined = p.answered != 0 &&
                    p.generation == p.answered && state != member_state::absent;
                if (over && joined)
                {
                    if (!node_segments::finished(pe))
                    {
                        if (members->make_gone(pe, p.answered))
                        {
                            hpx::util::format_to(std::cerr,
                                "shm: slot {}: the run in slot {} has ended "
                                "without leaving\n",
                                this_run.slot, pe);
                        }
                    }
                    else if (state == member_state::member)
                    {
                        members->make_leaving(pe, p.answered);
                    }
                }

                // A run that has dropped this one while this one still takes
                // it for a member: HPX has disconnected this one there (e.g.
                // hpx::force_disconnect), and it has started this one over.
                // It writes nothing into this segment anymore, and doesn't
                // take this run in again: the link between the two is down,
                // and the peer becomes gone here as well, so that the mailbox
                // fails the messages to it and the parcels take another
                // parcelport. Without this, the sends to it would wait for
                // credits that never come, as both runs go on. Not while this
                // one leaves: the peers drop it then once they have read all
                // it sent.
                if (!is_leaving && p.answered != 0 &&
                    state != member_state::absent &&
                    get(c.dropped) == p.answered)
                {
                    ended[pe].store(true, std::memory_order_relaxed);
                    if (members->make_gone(pe, p.answered))
                    {
                        hpx::util::format_to(std::cerr,
                            "shm: slot {}: the run in slot {} has dropped "
                            "this one, the two don't exchange messages "
                            "anymore\n",
                            this_run.slot, pe);
                    }
                }

                // A run that the mailbox has started over (it is absent
                // again), or that has ended before it was taken in: its
                // segment is unmapped, and removed if the run has ended. One
                // that still runs is told first that it was dropped, once
                // (see above: e.g. after hpx::force_disconnect, when both
                // runs go on). The state was loaded after the reset
                // (acquire), so the writes into its segment before are
                // ordered before this one.
                if (state == member_state::absent && p.fd >= 0 &&
                    (p.generation == p.answered || over))
                {
                    if (!over && p.dropped_sent != p.answered)
                    {
                        put(control_at(p.base, this_run.slot).dropped,
                            this_run.generation);
                        p.dropped_sent = p.answered;
                    }
                    unmap_peer(pe, over);
                }

                // This one leaves: it doesn't take part long enough for a new
                // member. A run that greets it waits until this one has ended
                // (see connect).
                if (is_leaving)
                {
                    continue;
                }

                // A run that connect() couldn't greet yet: its segment wasn't
                // ready, or this process couldn't map it then. Given up once
                // another run has its slot.
                if (p.to_greet != 0 && p.fd < 0 &&
                    state == member_state::absent)
                {
                    if (directory->generation(pe) != p.to_greet ||
                        greet(pe, p.to_greet, false))
                    {
                        p.to_greet = 0;
                    }
                }

                // A new run greets this one, or answers the greeting of
                // connect(). Greetings and echoes of runs seen before are
                // ignored.
                std::uint64_t const greeting = get(c.greeting);
                std::uint64_t const echo = get(c.echo);
                auto const is_new = [&](std::uint64_t const g) {
                    return g != 0 && g != p.answered && g != p.refused;
                };
                std::uint64_t const theirs = is_new(greeting) ? greeting :
                    (is_new(echo) && echo == p.greeted)       ? echo :
                                                                0;
                if (theirs == 0)
                {
                    continue;
                }

                // A new run of a peer whose earlier run this one still
                // exchanges messages with: the earlier run has ended (the new
                // one has its slot). Its messages stop, and once none is in
                // progress the mailbox starts the peer over and makes it
                // absent (reset_gone_peers() in parcelport_mailbox's
                // peer_reset.hpp). Until then the new run waits for its
                // answer, and this looks again next time.
                if (state != member_state::absent)
                {
                    // The earlier run may have ended only after the check
                    // above. As there, a member that has entered its final
                    // barrier leaves, and the mailbox makes it gone once what
                    // it sent is read; any other is gone at once. One that
                    // leaves already is left to the mailbox.
                    member_state const now = members->state(pe);
                    if (p.answered != 0 && now != member_state::leaving)
                    {
                        if (now == member_state::member &&
                            node_segments::finished(pe))
                        {
                            members->make_leaving(pe, p.answered);
                        }
                        else
                        {
                            members->make_gone(pe, p.answered);
                        }
                    }
                    continue;
                }

                admit(pe, theirs);
            }
        }

        // The control thread: once per control_period, until disconnect().
        void control_loop() noexcept
        {
            while (!control_stop.load(std::memory_order_acquire))
            {
                try
                {
                    control_step();
                }
                catch (std::exception const& e)
                {
                    // e.g. out of memory for the name of a segment: the next
                    // step tries again
                    hpx::util::format_to(std::cerr,
                        "shm: slot {}: the control thread: {}\n", this_run.slot,
                        e.what());
                }
                std::this_thread::sleep_for(control_period);
            }
        }

        void disable(util::runtime_configuration& cfg)
        {
            cfg.add_entry("hpx.parcel.shm.enable", "0");
        }
    }    // namespace

    // The segment of this run is made here rather than by connect(): it is
    // the largest piece of memory this run takes, and if /dev/shm can't give
    // it, the locality goes on without the parcelport.
    void node_segments::init(util::runtime_configuration& cfg)
    {
        auto const setting = [&](char const* name, auto const dflt) {
            return hpx::util::get_entry_as<std::decay_t<decltype(dflt)>>(
                cfg, std::string("hpx.parcel.shm.") + name, dflt);
        };
        if (cfg.mode_ == hpx::runtime_mode::local || setting("enable", 1) == 0)
        {
            disable(cfg);
            return;
        }
        if (enabled())
        {
            return;    // called twice
        }

        std::size_t const peers_setting =
            setting("peers", static_cast<std::size_t>(16));
        if (peers_setting < 2)
        {
            disable(cfg);
            return;
        }

        // The key tells the applications on a node apart: by default the
        // address of locality 0, which every locality of the application
        // knows, also one that connects later.
        std::string key = cfg.get_entry("hpx.parcel.shm.key", "");
        if (key.empty())
        {
            key = hpx::util::format("{}-{}",
                cfg.get_entry("hpx.agas.address", ""),
                cfg.get_entry("hpx.agas.port", ""));
        }

        control_period =
            std::chrono::milliseconds(setting("control_period", 10));
        connect_timeout = std::chrono::seconds(setting("connect_timeout", 60));

        // The mailbox that the parcelport makes with these settings (see
        // parcelport_shm.cpp): the layout of mailbox_array with a transport
        // that writes pages from their pieces (no staging pages).
        mailbox::mailbox_layout const planned{.num_pes = peers_setting,
            .my_pe = 0,
            .slots = setting("slots", static_cast<std::size_t>(8)),
            .mtu = setting("mtu", static_cast<std::size_t>(65536)),
            .scratch_bytes = control_size(peers_setting),
            .shared_tx = false};
        bool const checksum = setting("checksum", 1) != 0;

        std::unique_ptr<slot_directory> dir;
        run_slot run;
        unsigned char* segment = nullptr;
        std::size_t const bytes = round_to_page(planned.bytes());

        // No failure here ends the program: TCP connects this locality with
        // the others then.
        auto const give_up = [&](std::string const& why) {
            if (segment != nullptr)
            {
                ::munmap(segment, bytes);
            }
            if (dir)
            {
                dir->release_slot(run);
                dir.reset();
            }
            hpx::util::format_to(std::cerr,
                "shm: {}; this locality doesn't use the shared-memory "
                "parcelport\n",
                why);
            disable(cfg);
        };

        try
        {
            dir = std::make_unique<slot_directory>(key, peers_setting);
            run = dir->take_slot();
            if (run.segment < 0)
            {
                give_up(hpx::util::format(
                    "all {} slots of the application {} on this node are "
                    "taken (hpx.parcel.shm.peers)",
                    peers_setting, key));
                return;
            }

            // Sized, its memory reserved, and with its settings, under the
            // lock of the directory: a peer that finds the segment there
            // finds it complete (the header is written last).
            std::string const why = [&]() -> std::string {
                slot_directory::scoped_lock const lock(*dir);
                if (int const error = reserve(run.segment, bytes); error != 0)
                {
                    return hpx::util::format(
                        "can't reserve the {} bytes of the segment of slot {} "
                        "in /dev/shm: {} (fewer hpx.parcel.shm.peers or "
                        "slots, or a smaller mtu, need less)",
                        bytes, run.slot, std::strerror(error));
                }
                void* const mapped = ::mmap(nullptr, bytes,
                    PROT_READ | PROT_WRITE, MAP_SHARED, run.segment, 0);
                if (mapped == MAP_FAILED)
                {
                    return hpx::util::format(
                        "can't map the segment of slot {}: {}", run.slot,
                        system_error());
                }
                segment = static_cast<unsigned char*>(mapped);

                settings = segment_header{segment_magic, planned.num_pes,
                    planned.slots, planned.mtu, checksum ? 1u : 0u, bytes, {}};
                segment_header& header = header_of(segment);
                put(header.num_pes, settings.num_pes);
                put(header.slots, settings.slots);
                put(header.mtu, settings.mtu);
                put(header.checksum, settings.checksum);
                put(header.bytes, settings.bytes);
                put(header.magic, settings.magic);
                return {};
            }();
            if (!why.empty())
            {
                give_up(why);
                return;
            }
        }
        catch (std::exception const& e)
        {
            give_up(e.what());
            return;
        }

        // the node id of the directory that the slot was taken in
        this_node_id = dir->node();
        directory = HPX_MOVE(dir);
        this_run = run;
        num_pes = peers_setting;
        mine = segment;
        segment_bytes = bytes;
    }

    node_id this_node() noexcept
    {
        return this_node_id;
    }

    bool node_segments::enabled() noexcept
    {
        return this_run.segment >= 0;
    }

    int node_segments::rank() noexcept
    {
        return static_cast<int>(this_run.slot);
    }

    int node_segments::num_peers() noexcept
    {
        return static_cast<int>(num_pes);
    }

    std::string node_segments::get_processor_name()
    {
        char name[256] = "";
        if (::gethostname(name, sizeof(name) - 1) != 0)
        {
            return "localhost";
        }
        return name;
    }

    std::atomic<unsigned char*> const* node_segments::segments() noexcept
    {
        return bases.get();
    }

    // Generations tell the runs of a slot apart: a peer that answers with
    // its generation has seen this run, and has made it a member.
    //
    // A run that joins (at startup all localities on the node join at once):
    //  1. has created its segment in init(), as large as the mailbox,
    //     zeroed, with its memory reserved and its settings in its header,
    //     under the lock of the directory;
    //  2. maps the segments of the peers that run, as the directory says, and
    //     greets each (its generation in its control block there);
    //  3. starts its control thread, which from then on answers the peers
    //     that greet it and watches the runs of the others;
    //  4. waits until each peer it has greeted has made it a member (its
    //     control thread maps this segment, makes this run a member and
    //     answers, the echo) and has become one here as well (this control
    //     thread does that once it sees the echo).
    //
    // A peer whose segment isn't complete yet in step 2 is between taking
    // its slot and step 1: it finds this segment in its step 2, and greets
    // this run itself. The control thread greets it as well once its
    // segment is complete, as it does a peer whose segment this process
    // couldn't map in step 2 (no descriptors left). Two runs that start at
    // the same time so greet each other, or one greets the other; each
    // answers a greeting.
    //
    // So once connect() returns, every peer that runs has made this one a
    // member: the locality registers with AGAS only after this. A peer that
    // doesn't answer within connect_timeout (it is stopped, e.g. in a
    // debugger) is answered later by the control thread.
    unsigned char* node_segments::connect(membership_type& m,
        mailbox::mailbox_layout const& l, bool const checksum)
    {
        using mailbox::member_state;

        HPX_ASSERT(enabled() && mine != nullptr);
        HPX_ASSERT(l.num_pes == num_pes && l.my_pe == this_run.slot);

        // init() has read the same settings
        if (round_to_page(l.bytes()) != segment_bytes ||
            l.slots != settings.slots || l.mtu != settings.mtu ||
            (checksum ? 1u : 0u) != settings.checksum)
        {
            HPX_THROW_EXCEPTION(hpx::error::internal_server_error,
                "shm::node_segments::connect",
                "the settings of the parcelport (mtu {}, slots {}, checksum "
                "{}) differ from those its segment was made for (mtu {}, "
                "slots {}, checksum {})",
                l.mtu, l.slots, checksum ? 1 : 0, settings.mtu, settings.slots,
                settings.checksum);
        }

        layout = l;
        m.set_my_generation(this_run.generation);

        bases = std::make_unique<std::atomic<unsigned char*>[]>(num_pes);
        ended = std::make_unique<std::atomic<bool>[]>(num_pes);
        peers.assign(num_pes, peer{});
        leaving.store(false, std::memory_order_relaxed);

        std::vector<std::uint64_t> running(num_pes);
        {
            slot_directory::scoped_lock const lock(*directory);
            std::ranges::transform(
                all_slots(num_pes), running.begin(), [](std::size_t const pe) {
                    return pe == this_run.slot ? 0 : directory->generation(pe);
                });
        }
        bases[this_run.slot].store(mine, std::memory_order_release);
        members = &m;

        // Greet the peers that run. One with other settings stops this one:
        // all localities on the node have to use the same values.
        std::ranges::for_each(all_slots(num_pes), [&](std::size_t const pe) {
            if (running[pe] != 0 && !greet(pe, running[pe], true))
            {
                peers[pe].to_greet = running[pe];
            }
        });

        // The peers to wait for, collected before the control thread starts:
        // that thread writes greeted as well (see greet).
        std::vector<std::size_t> greeted;
        std::ranges::copy_if(all_slots(num_pes), std::back_inserter(greeted),
            [](std::size_t const pe) { return peers[pe].greeted != 0; });

        control_stop.store(false, std::memory_order_relaxed);
        control_thread = std::thread(&control_loop);

        // Wait for each peer greeted to answer, and to be a member here as
        // well. One that ends meanwhile (it was leaving when this one
        // greeted it, or it dies) isn't waited for.
        auto const start = std::chrono::steady_clock::now();
        auto const answered = [&](std::size_t const pe) {
            for (;;)
            {
                if (m.state(pe) == member_state::member ||
                    ended[pe].load(std::memory_order_relaxed))
                {
                    return true;
                }
                if (std::chrono::steady_clock::now() - start > connect_timeout)
                {
                    return false;
                }
                ::usleep(100);
            }
        };
        if (auto const it = std::ranges::find_if_not(greeted, answered);
            it != greeted.end())
        {
            hpx::util::format_to(std::cerr,
                "shm: slot {}: the run in slot {} hasn't answered within {} "
                "s, the two exchange messages once it has\n",
                this_run.slot, *it, connect_timeout.count());
        }
        return mine;
    }

    void node_segments::disconnect() noexcept
    {
        if (control_thread.joinable())
        {
            control_stop.store(true, std::memory_order_release);
            control_thread.join();
        }
        members = nullptr;

        // nothing writes into the segments anymore
        if (!peers.empty())
        {
            std::ranges::for_each(all_slots(num_pes), [](std::size_t const pe) {
                if (peers[pe].fd >= 0)
                {
                    unmap_peer(pe, mapped_run_is_over(pe));
                }
            });
        }
        if (mine != nullptr)
        {
            ::munmap(mine, segment_bytes);
            mine = nullptr;
        }
        peers.clear();
        bases.reset();
        ended.reset();

        // this run is over: its slot is free, its segment removed
        if (directory)
        {
            directory->release_slot(this_run);
            directory.reset();
        }
        this_run = run_slot{};
    }

    // The parcelport calls this barrier once, in do_stop: there is none at
    // start, peers join instead (see connect). So a peer that has entered it
    // has published all it will send.
    //
    // It doesn't wait for the peers, as the base class's barrier does for
    // transports whose memory goes away: a page is in the segment of the
    // receiver once put_words has returned, and that segment outlives this
    // run; a late write of a peer into the segment of this one goes to its
    // own mapping, which stays until it unmaps it. A peer that is in the
    // middle of a message to this one has it fail once this run has ended,
    // instead of having it discarded here.
    //
    // That this one has finished is told to the peers that leave as well:
    // they read it as finished, which is what makes this one gone for them
    // once they have read all it sent. The control thread may just be
    // admitting one more (it admits none once leaving is set), which doesn't
    // know that this one leaves: it sees this run end.
    void node_segments::barrier() noexcept
    {
        using mailbox::member_state;

        if (members == nullptr)
        {
            return;
        }

        leaving.store(true, std::memory_order_relaxed);
        std::lock_guard<std::mutex> const l(map_mtx);
        std::ranges::for_each(all_slots(num_pes), [](std::size_t const pe) {
            member_state const s = members->state(pe);
            unsigned char* const base =
                bases[pe].load(std::memory_order_relaxed);
            if (pe != this_run.slot && base != nullptr &&
                (s == member_state::member || s == member_state::leaving))
            {
                put(control_at(base, this_run.slot).finished,
                    this_run.generation);
            }
        });
    }

    bool node_segments::finished(std::size_t const pe) noexcept
    {
        if (members == nullptr)
        {
            return false;
        }
        std::uint64_t const generation = members->generation(pe);
        return generation != 0 &&
            get(control_at(mine, pe).finished) == generation;
    }

    // A peer that has finished publishes nothing anymore. Its other threads
    // may still return a credit until it has stopped its progress, which the
    // mailbox doesn't read once it has started the peer over; the counter is
    // cleared once more before its next run is taken in (see
    // clear_received). The flag is set by the control thread; relaxed is
    // enough: it publishes nothing.
    bool node_segments::stopped(std::size_t const pe) noexcept
    {
        return finished(pe) ||
            (ended && ended[pe].load(std::memory_order_relaxed));
    }

    void node_segments::describe(std::size_t const pe, char* const buffer,
        std::size_t const size) noexcept
    {
        if (!bases || pe >= num_pes)
        {
            std::snprintf(buffer, size, " | not connected");
            return;
        }
        std::snprintf(buffer, size, " | mapped=%d ended=%d finished=%d",
            bases[pe].load(std::memory_order_relaxed) != nullptr,
            ended[pe].load(std::memory_order_relaxed), finished(pe));
    }

    void node_segments::finalize() noexcept
    {
        disconnect();
    }
}    // namespace hpx::parcelset::policies::shm

#endif
