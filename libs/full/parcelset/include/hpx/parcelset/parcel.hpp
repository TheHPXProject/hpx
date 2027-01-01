//  Copyright (c) 2021-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/threading_base.hpp>

#include <hpx/modules/actions.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <iosfwd>
#include <map>
#include <memory>
#include <utility>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::parcelset::detail {

    HPX_CXX_EXPORT struct HPX_EXPORT parcel_data
    {
    public:
        inline parcel_data();
        inline parcel_data(naming::gid_type&& dest, naming::address&& addr,
            bool has_continuation);

        inline parcel_data(parcel_data&& rhs) noexcept;
        inline parcel_data& operator=(parcel_data&& rhs) noexcept;

        void serialize(serialization::input_archive& ar, unsigned);
        void serialize(serialization::output_archive& ar, unsigned) const;

        naming::gid_type source_id_;
        naming::gid_type dest_;
        naming::address addr_;

#if defined(HPX_HAVE_PARCEL_PROFILING)
        naming::gid_type parcel_id_;
        double start_time_;
        double creation_time_;
#endif

        bool has_continuation_;
        std::uint32_t counted_by_ = naming::invalid_locality_id;
    };

    // actual parcel implementation
    HPX_CXX_EXPORT class HPX_EXPORT parcel final : public parcel_base
    {
    private:
        parcel(parcel const&) = delete;

        // Takes over what rhs holds: load_schedule_into moves a parcel it
        // loaded on its stack into one of its own, created by
        // std::allocate_shared with received_parcel_allocator.
        parcel(parcel&& rhs) noexcept;

        parcel& operator=(parcel const&) = delete;
        parcel& operator=(parcel&&) = delete;

        friend class hpx::parcelset::parcel;

        // constructs parcels for std::allocate_shared (see parcel.cpp)
        template <typename T>
        friend struct received_parcel_allocator;

        bool is_valid() const override;

    public:
        parcel();
        ~parcel() override;

        // public for std::make_shared; parcels are created through
        // create_parcel
        parcel(naming::gid_type&& dest, naming::address&& addr,
            std::unique_ptr<actions::base_action> act);

        void reset() override;

        char const* get_action_name() const override;
        int get_component_type() const override;
        int get_action_type() const override;

        hpx::id_type source_id() const override;
        void set_source_id(hpx::id_type const& source_id) override;

        void set_destination_id(naming::gid_type&& dest) override;
        naming::gid_type const& destination() const override;

        naming::address const& addr() const override;
        naming::address& addr() override;

        std::uint32_t destination_locality_id() const override;
        naming::gid_type const& destination_locality() const override;

        double start_time() const override;
        void set_start_time(double time) override;
        double creation_time() const override;

        threads::thread_priority get_thread_priority() const override;
        threads::thread_stacksize get_thread_stacksize() const override;

        std::uint32_t get_parent_locality_id() const override;
        threads::thread_id_type get_parent_thread_id() const override;
        std::uint64_t get_parent_thread_phase() const override;

#if defined(HPX_HAVE_NETWORKING)
        serialization::binary_filter* get_serialization_filter() const override;
        std::shared_ptr<policies::message_handler> get_message_handler(
            locality const& loc) const override;
        bool needs_preprocessing() const override;
#endif

        bool does_termination_detection() const override;

        split_gids_type move_split_gids() const override;
        void set_split_gids(split_gids_type&& split_gids) override;

        keep_alive_type const& keep_alive() const override;
        void set_keep_alive(keep_alive_type&& keep_alive) override;

        void on_receive_complete(hpx::move_only_function<void()> f) override;

        std::size_t num_chunks() const override;
        std::size_t& num_chunks() override;

        std::size_t size() const override;
        std::size_t& size() override;

        std::size_t buffer_size() const override;
        std::size_t& buffer_size() override;

        bool schedule_action(std::size_t num_thread) override;

        std::uint32_t counted_by() const override;
        void set_counted_by(std::uint32_t locality_id) override;

        naming::gid_type continuation_id() const override;
        bool trigger_continuation_error(std::exception_ptr const& e) override;
        bool trigger_destination_error(std::exception_ptr const& e) override;

        // Loads the next parcel from ar into one on the stack and schedules
        // its action if it can; moves the parcel into p only if its action
        // wasn't scheduled (see parcelset::parcel::load_schedule).
        static bool load_schedule_into(parcelset::parcel& p,
            serialization::input_archive& ar, std::size_t num_thread,
            bool& deferred_schedule, char const** action_name);

#if defined(HPX_HAVE_PARCEL_PROFILING)
        // generate unique parcel id
        naming::gid_type const& parcel_id() const override;
        naming::gid_type& parcel_id() override;
#endif

    private:
        // serialization support
        friend class hpx::serialization::access;
        void load_data(serialization::input_archive& ar);
        void save_data(serialization::output_archive& ar) const;

        void load(serialization::input_archive& ar, unsigned) override;
        void save(serialization::output_archive& ar, unsigned) const override;

        std::pair<naming::address_type, naming::component_type> determine_lva()
            const;

        // what load_and_schedule did with the parcel
        enum class loaded
        {
            scheduled,    // its action is scheduled (or has run)
            kept,         // loaded only, the caller keeps the parcel
            migrated      // its target was migrated, the caller routes it
        };
        loaded load_and_schedule(serialization::input_archive& ar,
            std::size_t num_thread, bool& deferred_schedule);

        detail::parcel_data data_;
        std::unique_ptr<actions::base_action> action_;

        // steps load() deferred until the zero-copy chunk data has arrived
        void take_post_receive_actions(serialization::input_archive& ar);

        mutable split_gids_type split_gids_;
        keep_alive_type keep_alive_;
        serialization::detail::post_receive_actions::actions_type
            post_receive_actions_;
        // completes after these steps and those of the parcels de-serialized
        // before this one from the same archive
        std::shared_ptr<serialization::detail::receive_completion>
            receive_completion_;
        std::size_t size_;
        std::size_t buffer_size_;
        std::size_t num_chunks_;
    };

    HPX_CXX_EXPORT HPX_EXPORT std::ostream& operator<<(
        std::ostream& os, parcel const& p);
}    // namespace hpx::parcelset::detail

#include <hpx/config/warnings_suffix.hpp>

HPX_IS_BITWISE_SERIALIZABLE(hpx::parcelset::detail::parcel_data)

#endif
