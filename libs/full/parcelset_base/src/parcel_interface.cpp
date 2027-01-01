//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2011 Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/threading_base.hpp>

#include <hpx/parcelset_base/detail/locality_interface_functions.hpp>
#include <hpx/parcelset_base/locality.hpp>
#include <hpx/parcelset_base/locality_interface.hpp>
#include <hpx/parcelset_base/locality_lost_error.hpp>
#include <hpx/parcelset_base/parcel_interface.hpp>
#include <hpx/parcelset_base/parcelset_base_fwd.hpp>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <memory>
#include <string>
#include <system_error>

namespace hpx::parcelset {

    parcel empty_parcel;

    bool parcel::is_valid() const
    {
        return data_ && data_->is_valid();
    }

    parcel::parcel() = default;

    parcel::parcel(detail::parcel_base* p)
      : data_(p)
    {
    }

    parcel::parcel(std::shared_ptr<detail::parcel_base> p) noexcept
      : data_(HPX_MOVE(p))
    {
    }

    parcel::~parcel() = default;

    parcel::parcel(parcel const&) = default;
    parcel::parcel(parcel&&) noexcept = default;
    parcel& parcel::operator=(parcel const&) = default;
    parcel& parcel::operator=(parcel&&) noexcept = default;

    void parcel::reset() const
    {
        data_->reset();
    }

    char const* parcel::get_action_name() const
    {
        return data_->get_action_name();
    }

    int parcel::get_component_type() const
    {
        return data_->get_component_type();
    }

    int parcel::get_action_type() const
    {
        return data_->get_action_type();
    }

    hpx::id_type parcel::source_id() const
    {
        return data_->source_id();
    }

    void parcel::set_source_id(hpx::id_type const& source_id) const
    {
        data_->set_source_id(source_id);
    }

    void parcel::set_destination_id(naming::gid_type&& dest) const
    {
        data_->set_destination_id(HPX_MOVE(dest));
    }

    naming::address const& parcel::addr() const
    {
        return data_->addr();
    }

    naming::address& parcel::addr()
    {
        return data_->addr();
    }

    std::uint32_t parcel::destination_locality_id() const
    {
        return data_->destination_locality_id();
    }

    naming::gid_type const& parcel::destination() const
    {
        return data_->destination();
    }

    naming::gid_type const& parcel::destination_locality() const
    {
        return data_->destination_locality();
    }

    double parcel::start_time() const
    {
        return data_->start_time();
    }

    void parcel::set_start_time(double time) const
    {
        data_->set_start_time(time);
    }

    double parcel::creation_time() const
    {
        return data_->creation_time();
    }

    threads::thread_priority parcel::get_thread_priority() const
    {
        return data_->get_thread_priority();
    }

    threads::thread_stacksize parcel::get_thread_stacksize() const
    {
        return data_->get_thread_stacksize();
    }

    std::uint32_t parcel::get_parent_locality_id() const
    {
        return data_->get_parent_locality_id();
    }

    threads::thread_id_type parcel::get_parent_thread_id() const
    {
        return data_->get_parent_thread_id();
    }

    std::uint64_t parcel::get_parent_thread_phase() const
    {
        return data_->get_parent_thread_phase();
    }

#if defined(HPX_HAVE_NETWORKING)
    serialization::binary_filter* parcel::get_serialization_filter() const
    {
        return data_ ? data_->get_serialization_filter() : nullptr;
    }

    std::shared_ptr<policies::message_handler> parcel::get_message_handler(
        locality const& loc) const
    {
        return data_ ? data_->get_message_handler(loc) : nullptr;
    }

    bool parcel::needs_preprocessing() const
    {
        return data_ && data_->needs_preprocessing();
    }
#endif

    bool parcel::does_termination_detection() const
    {
        return data_ ? data_->does_termination_detection() : false;
    }

    parcel::split_gids_type parcel::move_split_gids() const
    {
        return data_->move_split_gids();
    }

    void parcel::set_split_gids(split_gids_type&& split_gids) const
    {
        data_->set_split_gids(HPX_MOVE(split_gids));
    }

    parcel::keep_alive_type const& parcel::keep_alive() const
    {
        return data_->keep_alive();
    }

    void parcel::set_keep_alive(keep_alive_type&& keep_alive) const
    {
        data_->set_keep_alive(HPX_MOVE(keep_alive));
    }

    void parcel::on_receive_complete(hpx::move_only_function<void()> f) const
    {
        data_->on_receive_complete(HPX_MOVE(f));
    }

    std::size_t parcel::num_chunks() const
    {
        return data_->num_chunks();
    }

    std::size_t& parcel::num_chunks()
    {
        return data_->num_chunks();
    }

    std::size_t parcel::size() const
    {
        return data_->size();
    }

    std::size_t& parcel::size()
    {
        return data_->size();
    }

    std::size_t parcel::buffer_size() const
    {
        return data_->buffer_size();
    }

    std::size_t& parcel::buffer_size()
    {
        return data_->buffer_size();
    }

    bool parcel::schedule_action(std::size_t num_thread) const
    {
        return data_->schedule_action(num_thread);
    }

    std::uint32_t parcel::counted_by() const
    {
        return data_ ? data_->counted_by() : naming::invalid_locality_id;
    }

    void parcel::set_counted_by(std::uint32_t const locality_id) const
    {
        data_->set_counted_by(locality_id);
    }

    naming::gid_type parcel::continuation_id() const
    {
        return data_ ? data_->continuation_id() : naming::invalid_gid;
    }

    bool parcel::trigger_continuation_error(std::exception_ptr const& e)
    {
        return data_ && data_->trigger_continuation_error(e);
    }

    bool parcel::trigger_destination_error(std::exception_ptr const& e)
    {
        return data_ && data_->trigger_destination_error(e);
    }

    // returns true if parcel was migrated, false if scheduled locally
    bool parcel::load_schedule(serialization::input_archive& ar,
        std::size_t num_thread, bool& deferred_schedule,
        char const** action_name)
    {
        return detail::load_schedule_parcel(
            *this, ar, num_thread, deferred_schedule, action_name);
    }

#if defined(HPX_HAVE_PARCEL_PROFILING)
    naming::gid_type const& parcel::parcel_id() const
    {
        return data_->parcel_id();
    }

    naming::gid_type& parcel::parcel_id()
    {
        return data_->parcel_id();
    }

    // generate unique parcel id
    naming::gid_type parcel::generate_unique_id(std::uint32_t locality_id)
    {
        static hpx::util::atomic_count id(0);

        naming::gid_type result = naming::get_gid_from_locality_id(locality_id);
        result.set_lsb(++id);
        return result;
    }
#else
    naming::gid_type const& parcel::parcel_id() const
    {
        return naming::invalid_gid;
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    void parcel::serialize(serialization::input_archive& ar, unsigned)
    {
        *this = parcelset::create_parcel();
        data_->load(ar, 0);
    }

    void parcel::serialize(serialization::output_archive& ar, unsigned) const
    {
        data_->save(ar, 0);
    }

    ///////////////////////////////////////////////////////////////////////////
    std::ostream& operator<<(std::ostream& os, parcel const& p)
    {
        return hpx::util::format_to(
            os, "({}:{}:{})", p.destination(), p.addr(), p.get_action_name());
    }

    std::string dump_parcel(parcel const& p)
    {
        // a write handler may get an empty parcel (see parcel's operator bool)
        if (!p)
        {
            return "(empty parcel)";
        }
        return hpx::util::to_string(p);
    }

    std::exception_ptr make_send_error(std::error_code const& ec,
        parcel const& p, char const* function, bool const lost)
    {
        if (lost)
        {
            // The name of the destination isn't serialized: a caller on
            // another locality can tell that the error means a lost locality,
            // but not which one (see is_locality_lost_error). This error is
            // made for every parcel to a lost locality: it is lightweight, it
            // records neither the parcel nor a backtrace.
            return with_lost_locality(
                HPX_GET_EXCEPTION(
                    hpx::error_code(hpx::error::locality_was_disconnected,
                        hpx::throwmode::lightweight),
                    function, ""),
                p.destination_locality_id());
        }

        // The parcel goes into the auxinfo of the exception, not into its
        // message: the parcel should not become part of what().
        return hpx::detail::get_exception(
            hpx::exception(ec), function, __FILE__, __LINE__, dump_parcel(p));
    }
}    // namespace hpx::parcelset

#endif
