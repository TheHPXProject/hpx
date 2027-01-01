//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The directory of the shared-memory parcelport: slots are taken and given
// back, the slot of a run that has ended is taken again and its segment
// removed, and the lock of a segment tells whether its run has ended, also
// when the process was killed or is only stopped. The other runs are child
// processes of this one.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_SHM)
#include <hpx/modules/errors.hpp>
#include <hpx/modules/parcelport_shm.hpp>
#include <hpx/modules/testing.hpp>

#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace shm = hpx::parcelset::policies::shm;

namespace {

    // a key of its own for each test, no other program uses it
    std::string test_key(char const* name)
    {
        return std::string("slot-directory-test-") + name + "-" +
            std::to_string(::getpid());
    }

    // the user id is part of the name
    std::string directory_name(std::string const& key)
    {
        return "/hpx-shm-" + std::to_string(::getuid()) + "-" + key;
    }

    bool exists(std::string const& name)
    {
        int const fd = ::shm_open(name.c_str(), O_RDONLY, 0);
        if (fd < 0)
        {
            return false;
        }
        ::close(fd);
        return true;
    }

    // whether a shared-memory object exists, also if it can't be opened
    // (Linux keeps them in /dev/shm)
    bool is_there(std::string const& name)
    {
        struct stat st = {};
        return ::stat(("/dev/shm" + name).c_str(), &st) == 0;
    }

    // whether the run of a segment has ended, as another process asks
    bool has_ended(std::string const& name)
    {
        int const fd = ::shm_open(name.c_str(), O_RDWR, 0);
        if (fd < 0)
        {
            return true;
        }
        bool const ended = shm::run_has_ended(fd);
        ::close(fd);
        return ended;
    }

    // how a child ends once it has taken its slot
    enum class child_end
    {
        release,    // gives its slot back and ends
        exit,       // ends without giving its slot back
        killed,     // is killed (SIGKILL)
        waits,      // waits until the parent stops and kills it
        // makes its segment unreadable (mode 0), and ends without giving its
        // slot back: its segment can't be opened, but it is there
        unreadable,
    };

    // what a child tells the parent
    struct report_type
    {
        shm::run_slot run;
        shm::node_id node;
    };

    // In the child: takes a slot, tells the parent, and ends as told.
    [[noreturn]] void run_child(std::string const& key, std::size_t const peers,
        child_end const how, int const report)
    {
        int status = 0;
        {
            report_type r;
            try
            {
                shm::slot_directory directory(key, peers);
                r.run = directory.take_slot();
                r.node = directory.node();
                if (how == child_end::unreadable)
                {
                    ::fchmod(r.run.segment, 0);
                }
                if (::write(report, &r, sizeof(r)) !=
                    static_cast<ssize_t>(sizeof(r)))
                {
                    ::_exit(3);
                }
                switch (how)
                {
                case child_end::release:
                    directory.release_slot(r.run);
                    break;
                case child_end::exit:
                    [[fallthrough]];
                case child_end::unreadable:
                    ::_exit(0);
                case child_end::killed:
                    ::raise(SIGKILL);
                    break;
                case child_end::waits:
                    for (;;)
                    {
                        ::pause();
                    }
                }
            }
            catch (...)
            {
                status = 2;
            }
        }
        ::_exit(status);
    }

    struct child
    {
        shm::run_slot run;
        shm::node_id node;
        pid_t pid = -1;
    };

    // Forks a child that takes a slot in the directory of the key. The
    // child closes the descriptor of a segment that this process holds,
    // so that it doesn't hold the lock of that segment as well.
    child start_child(std::string const& key, std::size_t const peers,
        child_end const how, int const inherited = -1)
    {
        // a child that couldn't be started ends the test: its pid, -1, would
        // make kill signal all processes of this user
        int report[2];
        if (::pipe(report) != 0)
        {
            std::perror("pipe");
            std::exit(1);
        }
        pid_t const pid = ::fork();
        if (pid < 0)
        {
            std::perror("fork");
            std::exit(1);
        }
        if (pid == 0)
        {
            ::close(report[0]);
            if (inherited >= 0)
            {
                ::close(inherited);
            }
            run_child(key, peers, how, report[1]);
        }
        ::close(report[1]);

        report_type r;
        HPX_TEST_EQ(
            ::read(report[0], &r, sizeof(r)), static_cast<ssize_t>(sizeof(r)));
        ::close(report[0]);
        return {r.run, r.node, pid};
    }

    int wait_for(pid_t const pid)
    {
        int status = 0;
        ::waitpid(pid, &status, 0);
        return status;
    }

    void test_take_and_release()
    {
        std::string const key = test_key("take");
        {
            shm::slot_directory directory(key, 4);
            HPX_TEST(exists(directory_name(key)));

            shm::run_slot first = directory.take_slot();
            HPX_TEST(first.segment >= 0);
            HPX_TEST_EQ(first.slot, static_cast<std::size_t>(0));
            HPX_TEST_EQ(first.generation & 1, static_cast<std::uint64_t>(1));
            HPX_TEST_EQ(directory.generation(0), first.generation);

            // this process holds the lock on another descriptor
            std::string const name =
                directory.segment_name(first.slot, first.generation);
            HPX_TEST(exists(name));
            HPX_TEST(!has_ended(name));

            shm::run_slot second = directory.take_slot();
            HPX_TEST_EQ(second.slot, static_cast<std::size_t>(1));
            HPX_TEST_NEQ(second.generation, first.generation);

            directory.release_slot(first);
            HPX_TEST_EQ(first.segment, -1);
            HPX_TEST_EQ(directory.generation(0), static_cast<std::uint64_t>(0));
            HPX_TEST(!exists(name));

            // the free slot is taken again
            shm::run_slot third = directory.take_slot();
            HPX_TEST_EQ(third.slot, static_cast<std::size_t>(0));

            directory.release_slot(second);
            directory.release_slot(third);
        }

        // the last one removes the directory
        HPX_TEST(!exists(directory_name(key)));
    }

    void test_all_slots_taken()
    {
        std::string const key = test_key("full");
        shm::slot_directory directory(key, 2);
        shm::run_slot first = directory.take_slot();
        shm::run_slot second = directory.take_slot();
        shm::run_slot none = directory.take_slot();
        HPX_TEST(first.segment >= 0);
        HPX_TEST(second.segment >= 0);
        HPX_TEST_EQ(none.segment, -1);
        directory.release_slot(first);
        directory.release_slot(second);
    }

    // all localities have to use the same number of slots
    void test_other_peers()
    {
        std::string const key = test_key("peers");
        shm::slot_directory directory(key, 4);
        shm::run_slot run = directory.take_slot();
        bool caught = false;
        try
        {
            shm::slot_directory other(key, 8);
        }
        catch (hpx::exception const& e)
        {
            caught = e.get_error() == hpx::error::bad_parameter;
        }
        HPX_TEST(caught);
        directory.release_slot(run);
    }

    // What an application that was killed has left doesn't block the next
    // one, also with another number of slots: the directory is made anew,
    // with another node id, and the segments of the ended runs are removed.
    void test_made_anew()
    {
        std::string const key = test_key("anew");
        child const c = start_child(key, 4, child_end::exit);
        wait_for(c.pid);
        HPX_TEST(exists(directory_name(key)));

        std::string old_segment;
        {
            shm::slot_directory directory(key, 8);
            HPX_TEST_EQ(directory.peers(), static_cast<std::size_t>(8));
            HPX_TEST(!(directory.node() == c.node));
            old_segment = directory.segment_name(c.run.slot, c.run.generation);
            HPX_TEST(!exists(old_segment));

            shm::run_slot run = directory.take_slot();
            HPX_TEST_EQ(run.slot, static_cast<std::size_t>(0));
            directory.release_slot(run);
        }
        HPX_TEST(!exists(directory_name(key)));
    }

    // Only a segment that is gone (ENOENT) says that its run has ended. One
    // that can't be opened for another reason (here: its mode is 0, as if
    // this process had no descriptors left) may belong to a run that is
    // alive: its slot isn't taken, and its segment isn't removed.
    void test_unopenable_segment()
    {
        if (::geteuid() == 0)
        {
            return;    // root opens it in any case
        }
        std::string const key = test_key("unopenable");
        std::string name;
        {
            shm::slot_directory directory(key, 4);
            child const c = start_child(key, 4, child_end::unreadable);
            wait_for(c.pid);
            name = directory.segment_name(c.run.slot, c.run.generation);
            HPX_TEST(is_there(name));

            shm::run_slot run = directory.take_slot();
            HPX_TEST_NEQ(run.slot, c.run.slot);
            HPX_TEST_EQ(directory.generation(c.run.slot), c.run.generation);
            directory.release_slot(run);
        }

        // the directory is kept for the run that may be alive: clean up
        HPX_TEST(exists(directory_name(key)));
        HPX_TEST(is_there(name));
        HPX_TEST_EQ(::shm_unlink(name.c_str()), 0);
        HPX_TEST_EQ(::shm_unlink(directory_name(key).c_str()), 0);
    }

    // All processes that use a directory have its node id, which isn't 0;
    // a directory made anew has another one.
    void test_node_id()
    {
        std::string const key = test_key("node");
        shm::node_id first;
        {
            shm::slot_directory directory(key, 4);
            first = directory.node();
            HPX_TEST(first.high != 0 || first.low != 0);

            child const c = start_child(key, 4, child_end::release);
            HPX_TEST_EQ(wait_for(c.pid), 0);
            HPX_TEST(c.node == first);
        }

        // removed with the last one, made anew
        shm::slot_directory directory(key, 4);
        HPX_TEST(!(directory.node() == first));
    }

    void test_child_releases()
    {
        std::string const key = test_key("release");
        shm::slot_directory directory(key, 4);
        child const c = start_child(key, 4, child_end::release);
        HPX_TEST_EQ(wait_for(c.pid), 0);
        HPX_TEST_EQ(c.run.slot, static_cast<std::size_t>(0));
        HPX_TEST_EQ(directory.generation(0), static_cast<std::uint64_t>(0));
        HPX_TEST(!exists(directory.segment_name(c.run.slot, c.run.generation)));
    }

    // A child that ends without giving its slot back, normally or killed:
    // its lock is free, and its slot is taken again, its segment removed.
    void test_child_ends(child_end const how)
    {
        std::string const key = test_key("ends");
        {
            shm::slot_directory directory(key, 4);
            child const c = start_child(key, 4, how);
            wait_for(c.pid);

            std::string const name =
                directory.segment_name(c.run.slot, c.run.generation);
            HPX_TEST_EQ(directory.generation(c.run.slot), c.run.generation);
            HPX_TEST(exists(name));
            HPX_TEST(has_ended(name));

            shm::run_slot run = directory.take_slot();
            HPX_TEST_EQ(run.slot, c.run.slot);
            HPX_TEST_NEQ(run.generation, c.run.generation);
            HPX_TEST(!exists(name));
            directory.release_slot(run);
        }
        HPX_TEST(!exists(directory_name(key)));
    }

    // A child that is only stopped still holds its lock: its slot isn't
    // taken. Once it is killed, its lock is free, and the last one to close
    // the directory removes its segment.
    void test_child_stopped()
    {
        std::string const key = test_key("stopped");
        std::string name;
        {
            shm::slot_directory directory(key, 4);
            shm::run_slot mine = directory.take_slot();
            child const c = start_child(key, 4, child_end::waits, mine.segment);
            HPX_TEST_EQ(c.run.slot, static_cast<std::size_t>(1));
            name = directory.segment_name(c.run.slot, c.run.generation);

            // stopped once waitpid says so, kill returns before
            HPX_TEST_EQ(::kill(c.pid, SIGSTOP), 0);
            int status = 0;
            HPX_TEST_EQ(::waitpid(c.pid, &status, WUNTRACED), c.pid);
            HPX_TEST(WIFSTOPPED(status));
            HPX_TEST(!has_ended(name));
            shm::run_slot run = directory.take_slot();
            HPX_TEST_EQ(run.slot, static_cast<std::size_t>(2));
            directory.release_slot(run);

            ::kill(c.pid, SIGKILL);
            wait_for(c.pid);
            HPX_TEST(has_ended(name));
            HPX_TEST(exists(name));

            // this process still runs
            HPX_TEST(
                !has_ended(directory.segment_name(mine.slot, mine.generation)));
            directory.release_slot(mine);
        }
        HPX_TEST(!exists(name));
        HPX_TEST(!exists(directory_name(key)));
    }
}    // namespace

int main()
{
    test_take_and_release();
    test_all_slots_taken();
    test_other_peers();
    test_made_anew();
    test_unopenable_segment();
    test_node_id();
    test_child_releases();
    test_child_ends(child_end::exit);
    test_child_ends(child_end::killed);
    test_child_stopped();

    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
