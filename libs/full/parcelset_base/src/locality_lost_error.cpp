//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/parcelset_base/locality_lost_error.hpp>

#include <exception>
#include <system_error>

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
}    // namespace hpx::parcelset
