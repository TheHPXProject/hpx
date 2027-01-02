//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/parcelset_base/locality_lost_error.hpp>

#include <cstdint>
#include <exception>
#include <system_error>
#include <utility>

namespace hpx::parcelset {

    bool is_locality_lost_error(std::error_code const& ec) noexcept
    {
        if (ec.value() !=
            static_cast<int>(hpx::error::locality_was_disconnected))
        {
            return false;
        }

        // The same value means something else in other categories (e.g. a
        // system error). HPX has four categories of its own, one for each
        // combination of throwmode::lightweight and throwmode::rethrow.
        std::error_category const& category = ec.category();
        return category == hpx::get_hpx_category() ||
            category == hpx::get_lightweight_hpx_category() ||
            category == hpx::get_hpx_rethrow_category() ||
            category == hpx::get_lightweight_hpx_rethrow_category();
    }

    bool is_locality_lost_error(hpx::exception const& e) noexcept
    {
        // Check the error code with its category: get_error() only looks at
        // the value, so an hpx::exception made from a system error with the
        // same value would count as well.
        //
        // The category doesn't survive the trip to another locality: the
        // exception is serialized as the value of its error only, and
        // deserialized as an hpx::exception in an HPX category (see
        // serialize_exception.cpp in runtime_local). The same exception is
        // therefore a lost locality on the receiving end if its value is
        // locality_was_disconnected, whatever its category was. Sending the
        // category as well would change the wire format; it hasn't been done
        // as such exceptions aren't made by HPX (it reports a lost locality
        // in an HPX category only).
        return is_locality_lost_error(e.code());
    }

    bool is_locality_lost_error(std::exception_ptr const& e) noexcept
    {
        if (!e)
        {
            return false;
        }

        // Rethrowing is the only portable way to look into an exception_ptr.
        // The exception can't escape: everything is caught here.
        try
        {
            std::rethrow_exception(e);
        }
        catch (hpx::exception const& he)
        {
            return is_locality_lost_error(he);
        }
        catch (...)
        {
            return false;
        }
    }

    std::exception_ptr with_lost_locality(
        std::exception_ptr const& e, std::uint32_t const locality_id) noexcept
    {
        // only the error of a lost locality names one
        if (!is_locality_lost_error(e))
        {
            return e;
        }

        // The information of an exception can't be changed once it is
        // thrown: make a new one with a copy of it, the locality added.
        try
        {
            std::rethrow_exception(e);
        }
        catch (hpx::exception const& he)
        {
            try
            {
                hpx::exception_info xi;
                if (hpx::exception_info const* info =
                        hpx::get_exception_info(he))
                {
                    xi = *info;
                }
                xi.set(detail::lost_locality(locality_id));

                hpx::throw_with_info(hpx::exception(he), HPX_MOVE(xi));
            }
            catch (...)
            {
                // the copy, or the error of making it (no memory)
                std::exception_ptr made = std::current_exception();
                return is_locality_lost_error(made) ? made : e;
            }
        }
        catch (...)
        {
            // is_locality_lost_error() accepts hpx::exception only
            return e;
        }
        return e;
    }

    bool is_locality_lost_error(
        hpx::exception const& e, std::uint32_t const locality_id) noexcept
    {
        if (!is_locality_lost_error(e))
        {
            return false;
        }

        hpx::exception_info const* xi = hpx::get_exception_info(e);
        std::uint32_t const* lost =
            xi != nullptr ? xi->get<detail::lost_locality>() : nullptr;
        return lost != nullptr && *lost == locality_id;
    }

    bool is_locality_lost_error(
        std::exception_ptr const& e, std::uint32_t const locality_id) noexcept
    {
        if (!e)
        {
            return false;
        }

        // as in is_locality_lost_error(std::exception_ptr const&)
        try
        {
            std::rethrow_exception(e);
        }
        catch (hpx::exception const& he)
        {
            return is_locality_lost_error(he, locality_id);
        }
        catch (...)
        {
            return false;
        }
    }
}    // namespace hpx::parcelset
