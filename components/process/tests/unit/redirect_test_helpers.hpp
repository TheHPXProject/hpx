//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Stream buffers for the tests of the redirected standard streams.

#pragma once

#include <hpx/include/process.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <optional>
#include <streambuf>
#include <string>
#include <utility>

namespace redirect_test {

    // a stream buffer with nothing to read, ever: a read of it waits forever
    // (as one of a terminal nobody types into)
    class never_ready_buffer : public std::streambuf
    {
    protected:
        int_type underflow() override
        {
            std::unique_lock<std::mutex> l(mtx_);
            cv_.wait(l, [] { return false; });
            return traits_type::eof();
        }

    private:
        std::mutex mtx_;
        std::condition_variable cv_;
    };

    // a stream buffer with nothing to read until text is given to it: a read
    // waits until then, gets the text, and waits again after it, until the
    // buffer is closed (its end, once the text given is read)
    class gated_buffer : public std::streambuf
    {
    public:
        void release(std::string const& text)
        {
            {
                std::lock_guard<std::mutex> l(mtx_);
                pending_ += text;
            }
            cv_.notify_all();
        }

        void close()
        {
            {
                std::lock_guard<std::mutex> l(mtx_);
                closed_ = true;
            }
            cv_.notify_all();
        }

    protected:
        int_type underflow() override
        {
            std::unique_lock<std::mutex> l(mtx_);
            cv_.wait(l, [this] { return !pending_.empty() || closed_; });
            if (pending_.empty())
                return traits_type::eof();
            current_ = std::move(pending_);
            pending_.clear();
            setg(current_.data(), current_.data(),
                current_.data() + current_.size());
            return traits_type::to_int_type(current_.front());
        }

    private:
        std::mutex mtx_;
        std::condition_variable cv_;
        std::string pending_;
        std::string current_;
        bool closed_ = false;
    };

    // the child's exit code if it exits within the limit; otherwise it is
    // terminated (so that nothing waits for it any longer) and there is none.
    // After a termination its exit is waited for (a while) too, so that its
    // output has been forwarded before the caller restores its streams.
    inline std::optional<int> exit_code_within(
        hpx::components::process::child& c, std::chrono::seconds limit)
    {
        hpx::future<int> code = c.wait_for_exit();
        if (code.wait_for(limit) == hpx::future_status::timeout)
        {
            c.terminate(hpx::launch::sync);
            if (code.wait_for(std::chrono::seconds(10)) ==
                hpx::future_status::timeout)
            {
                // the forwarding still runs and may write into the
                // caller's buffers: the test ends here, without unwinding
                std::cerr << "a terminated child's output is still being "
                             "forwarded\n"
                          << std::flush;
                std::abort();
            }
            return std::nullopt;
        }
        return code.get();
    }

    // collects what is written to it; readable while it is written
    class collecting_buffer : public std::streambuf
    {
    public:
        std::string text()
        {
            std::lock_guard<std::mutex> l(mtx_);
            return text_;
        }

        bool contains(std::string const& what)
        {
            std::lock_guard<std::mutex> l(mtx_);
            return text_.find(what) != std::string::npos;
        }

        // while the gate is closed, a write waits (as an HPX thread) until it
        // is opened again
        void close_gate()
        {
            gate_closed_ = true;
        }

        void open_gate()
        {
            gate_closed_ = false;
        }

        // waits (at most a minute) until the text contains what
        bool wait_for(std::string const& what)
        {
            auto const start = std::chrono::steady_clock::now();
            while (!contains(what))
            {
                if (std::chrono::steady_clock::now() - start >
                    std::chrono::seconds(60))
                {
                    return false;
                }
                hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            return true;
        }

    protected:
        int_type overflow(int_type c) override
        {
            if (!traits_type::eq_int_type(c, traits_type::eof()))
            {
                pass_gate();
                std::lock_guard<std::mutex> l(mtx_);
                text_ += traits_type::to_char_type(c);
            }
            return traits_type::not_eof(c);
        }

        std::streamsize xsputn(char const* s, std::streamsize n) override
        {
            pass_gate();
            std::lock_guard<std::mutex> l(mtx_);
            text_.append(s, static_cast<std::size_t>(n));
            return n;
        }

    private:
        void pass_gate() const
        {
            while (gate_closed_)
                hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        std::mutex mtx_;
        std::string text_;
        std::atomic<bool> gate_closed_{false};
    };

    // swaps the buffer of a standard stream for the given one while alive
    class swap_buffer
    {
    public:
        swap_buffer(std::ios& stream, std::streambuf* buffer)
          : stream_(stream)
          , old_(stream.rdbuf(buffer))
        {
        }
        ~swap_buffer()
        {
            stream_.rdbuf(old_);
        }

        swap_buffer(swap_buffer const&) = delete;
        swap_buffer& operator=(swap_buffer const&) = delete;

    private:
        std::ios& stream_;
        std::streambuf* old_;
    };

    // the text without carriage returns (line ends are \r\n on Windows)
    inline std::string without_cr(std::string text)
    {
        std::string result;
        result.reserve(text.size());
        for (char const c : text)
        {
            if (c != '\r')
                result += c;
        }
        return result;
    }
}    // namespace redirect_test
