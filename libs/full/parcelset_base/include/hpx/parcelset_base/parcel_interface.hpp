//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2015-2016 Thomas Heller
//  Copyright (c) 2007 Richard D Guidry Jr
//  Copyright (c) 2007 Alexandre (aka Alex) TABBAL
//  Copyright (c) 2011 Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/threading_base.hpp>

#include <hpx/modules/naming_base.hpp>
#include <hpx/parcelset_base/locality.hpp>
#include <hpx/parcelset_base/policies/message_handler.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <iosfwd>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::parcelset::detail {

    // abstract base class for parcels
    HPX_CXX_EXPORT struct parcel_base
    {
        // the credits split during preprocessing with the gids they were
        // split from (see preprocess_gid_types)
        using split_gids_type =
            std::vector<std::pair<naming::gid_type, naming::gid_type>>;
        // the buffers zero-copy chunks refer to, in the order the objects
        // they were created for are serialized (see preprocess_keep_alive)
        using keep_alive_type = serialization::detail::keep_alive_list;

        parcel_base() = default;

        parcel_base(parcel_base const&) = delete;
        parcel_base(parcel_base&&) = delete;
        parcel_base& operator=(parcel_base const&) = delete;
        parcel_base& operator=(parcel_base&&) = delete;

        virtual ~parcel_base() = default;

        virtual bool is_valid() const = 0;
        virtual void reset() = 0;

        virtual char const* get_action_name() const = 0;
        virtual int get_component_type() const = 0;
        virtual int get_action_type() const = 0;

        virtual hpx::id_type source_id() const = 0;
        virtual void set_source_id(hpx::id_type const& source_id) = 0;

        virtual void set_destination_id(naming::gid_type&& dest) = 0;
        virtual naming::gid_type const& destination() const = 0;

        virtual naming::address const& addr() const = 0;
        virtual naming::address& addr() = 0;

        virtual std::uint32_t destination_locality_id() const = 0;
        virtual naming::gid_type const& destination_locality() const = 0;

        virtual double start_time() const = 0;
        virtual void set_start_time(double time) = 0;
        virtual double creation_time() const = 0;

        virtual threads::thread_priority get_thread_priority() const = 0;
        virtual threads::thread_stacksize get_thread_stacksize() const = 0;

        virtual std::uint32_t get_parent_locality_id() const = 0;
        virtual threads::thread_id_type get_parent_thread_id() const = 0;
        virtual std::uint64_t get_parent_thread_phase() const = 0;

        virtual serialization::binary_filter* get_serialization_filter()
            const = 0;
        virtual std::shared_ptr<policies::message_handler> get_message_handler(
            locality const& loc) const = 0;

        // whether saving the parcel's action may need the preprocessing pass
        virtual bool needs_preprocessing() const = 0;

        virtual bool does_termination_detection() const = 0;

        virtual split_gids_type move_split_gids() const = 0;
        virtual void set_split_gids(split_gids_type&& split_gids) = 0;

        // buffers referenced by zero-copy chunks of this parcel that the
        // parcel's arguments don't own; kept until the parcel is destroyed
        virtual keep_alive_type const& keep_alive() const = 0;
        virtual void set_keep_alive(keep_alive_type&& keep_alive) = 0;

        // see parcel::send_error
        virtual std::exception_ptr const& send_error() const = 0;
        virtual void set_send_error(std::exception_ptr const& e) = 0;

        // Calls f once the parcel is complete after a zero-copy receive:
        // right away, or when the steps that load() deferred until the
        // chunk data had arrived have finished (see post_receive_actions).
        virtual void on_receive_complete(hpx::move_only_function<void()> f) = 0;

        virtual std::size_t num_chunks() const = 0;
        virtual std::size_t& num_chunks() = 0;

        virtual std::size_t size() const = 0;
        virtual std::size_t& size() = 0;

        // The bytes the parcel itself writes into the message buffer if the
        // parcelport sends large chunks zero-copy: size() less the archive's
        // header and the data of those chunks (see
        // preprocess_zero_copy_chunks)
        virtual std::size_t buffer_size() const = 0;
        virtual std::size_t& buffer_size() = 0;

        virtual bool schedule_action(std::size_t num_thread) = 0;

        // see parcel::trigger_continuation_error
        virtual bool trigger_continuation_error(
            std::exception_ptr const& e) = 0;

        // see parcel::trigger_destination_error
        virtual bool trigger_destination_error(std::exception_ptr const& e) = 0;

        virtual void load(serialization::input_archive& ar, unsigned n) = 0;
        virtual void save(
            serialization::output_archive& ar, unsigned n) const = 0;

#if defined(HPX_HAVE_PARCEL_PROFILING)
        virtual naming::gid_type const& parcel_id() const = 0;
        virtual naming::gid_type& parcel_id() = 0;
#endif

        HPX_SERIALIZATION_SPLIT_MEMBER()
    };
}    // namespace hpx::parcelset::detail

namespace hpx::parcelset {

    HPX_CXX_EXPORT class HPX_EXPORT parcel
    {
        using split_gids_type = detail::parcel_base::split_gids_type;
        using keep_alive_type = detail::parcel_base::keep_alive_type;

        bool is_valid() const;

    public:
        parcel();
        explicit parcel(detail::parcel_base* p);

        // Takes a parcel created with std::make_shared: the parcel and the
        // count of its owners in one allocation.
        explicit parcel(std::shared_ptr<detail::parcel_base> p) noexcept;

        parcel(parcel const&);
        parcel(parcel&&) noexcept;
        parcel& operator=(parcel const&);
        parcel& operator=(parcel&&) noexcept;

        ~parcel();

        // Whether this parcel holds anything. A default-constructed parcel,
        // such as empty_parcel, doesn't. The callback of hpx::post_cb gets
        // empty_parcel for a call that stayed local, and for an error found
        // before a parcel was made. Unlike is_valid(), this doesn't check the
        // contents of the parcel.
        explicit operator bool() const noexcept
        {
            return data_ != nullptr;
        }

        void reset() const;

        [[nodiscard]] char const* get_action_name() const;
        [[nodiscard]] int get_component_type() const;
        [[nodiscard]] int get_action_type() const;

        [[nodiscard]] hpx::id_type source_id() const;
        void set_source_id(hpx::id_type const& source_id) const;
        void set_destination_id(naming::gid_type&& dest) const;

        naming::address const& addr() const;
        naming::address& addr();

        [[nodiscard]] std::uint32_t destination_locality_id() const;

        naming::gid_type const& destination() const;
        naming::gid_type const& destination_locality() const;

        [[nodiscard]] double start_time() const;
        void set_start_time(double time) const;
        [[nodiscard]] double creation_time() const;

        [[nodiscard]] threads::thread_priority get_thread_priority() const;
        [[nodiscard]] threads::thread_stacksize get_thread_stacksize() const;

        [[nodiscard]] std::uint32_t get_parent_locality_id() const;
        [[nodiscard]] threads::thread_id_type get_parent_thread_id() const;
        [[nodiscard]] std::uint64_t get_parent_thread_phase() const;

        naming::gid_type const& parcel_id() const;
#if defined(HPX_HAVE_PARCEL_PROFILING)
        naming::gid_type& parcel_id();
#endif

        serialization::binary_filter* get_serialization_filter() const;
        std::shared_ptr<policies::message_handler> get_message_handler(
            locality const& loc) const;

        // Whether saving the parcel may need the preprocessing pass of the
        // archive: a parcel that doesn't can be encoded in one pass (see
        // encode_parcel_optimistic).
        [[nodiscard]] bool needs_preprocessing() const;

        [[nodiscard]] bool does_termination_detection() const;

        split_gids_type move_split_gids() const;
        void set_split_gids(split_gids_type&& split_gids) const;

        keep_alive_type const& keep_alive() const;
        void set_keep_alive(keep_alive_type&& keep_alive) const;

        // The exception that kept the parcel from being sent (for instance,
        // one thrown while an argument was serialized). The parcel layer sets
        // it before it calls the write handler, whose std::error_code can't
        // hold the exception. Null if the parcel was sent, if it is empty, or
        // if the send failed without an exception (a network error).
        [[nodiscard]] std::exception_ptr send_error() const;
        void set_send_error(std::exception_ptr const& e) const;

        void on_receive_complete(hpx::move_only_function<void()> f) const;

        [[nodiscard]] std::size_t num_chunks() const;
        std::size_t& num_chunks();

        [[nodiscard]] std::size_t size() const;
        std::size_t& size();

        [[nodiscard]] std::size_t buffer_size() const;
        std::size_t& buffer_size();

        bool schedule_action(
            std::size_t num_thread = static_cast<std::size_t>(-1)) const;

        // Passes the error of a failed send to the continuation of the
        // parcel's action: the error is sent to the LCO the continuation
        // targets, as an action that fails sends its error. This is for the
        // one that completes the parcel after sending it failed, if nobody
        // else can tell the continuation: a locality that forwarded the
        // parcel (AGAS routes it), or one that sent it without a write
        // handler of its own (see parcelhandler::make_write_handler). The
        // write handler of a parcel is called once, so this is done at most
        // once for each send of the parcel.
        //
        // Returns false if the parcel's action has no continuation, or one
        // without an LCO (nothing is sent then), true once the error was sent.
        // Must not be called once the parcel's action was scheduled. Sending
        // the error moves the credits of the continuation's id into the
        // error's parcel (see hpx::set_lco_error), which changes the parcel
        // (all copies share its state, hence not const): the parcel mustn't
        // be sent again afterwards.
        bool trigger_continuation_error(std::exception_ptr const& e);

        // Passes the error of a failed send to the destination of the parcel,
        // if that is an LCO the parcel's action would have given its value
        // (see hpx::set_lco_value): it is waited for, and gets the error
        // instead. For the same caller as trigger_continuation_error, and only
        // if the destination's locality can still be reached.
        //
        // Returns false if the destination doesn't wait for the parcel
        // (nothing is sent then), true once the error was sent.
        bool trigger_destination_error(std::exception_ptr const& e);

        // Loads the next parcel from ar and schedules its action if it can.
        // The parcel holds what was loaded afterwards only if its action
        // wasn't scheduled: a parcel that is scheduled isn't allocated.
        // Returns true if the parcel's target was migrated. action_name, if
        // given, receives the name of the parcel's action.
        bool load_schedule(serialization::input_archive& ar,
            std::size_t num_thread, bool& deferred_schedule,
            char const** action_name = nullptr);

#if defined(HPX_HAVE_PARCEL_PROFILING)
        // generate unique parcel id
        static naming::gid_type generate_unique_id(std::uint32_t locality_id);
#endif

    private:
        // serialization support
        friend class hpx::serialization::access;

        void serialize(serialization::input_archive& ar, unsigned);
        void serialize(serialization::output_archive& ar, unsigned) const;

        std::shared_ptr<detail::parcel_base> data_;
    };

    HPX_CXX_EXPORT HPX_EXPORT std::ostream& operator<<(
        std::ostream& os, parcel const& p);
    HPX_CXX_EXPORT HPX_EXPORT std::string dump_parcel(parcel const& p);

    /// The exception that tells the one waiting for a parcel (the future of a
    /// call, the LCO of a continuation) that sending it failed with \a ec. A
    /// lost destination (\a lost) is reported as locality_was_disconnected,
    /// naming the destination (see with_lost_locality()). An exception that
    /// kept the parcel from being sent (see parcel::send_error) is returned
    /// unchanged, any other error as an exception made from \a ec.
    /// \a function names the code that reports the error.
    HPX_CXX_EXPORT HPX_EXPORT std::exception_ptr make_send_error(
        std::error_code const& ec, parcel const& p, char const* function,
        bool lost);
}    // namespace hpx::parcelset

#include <hpx/config/warnings_suffix.hpp>

#endif
