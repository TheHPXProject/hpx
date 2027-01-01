//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/parallel/util/transfer.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#elif defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace hpx::parallel::util::detail {

    void copy_bytes_nt(
        void* dst, void const* src, std::size_t const bytes) noexcept
    {
#if defined(__SSE2__) ||                                                       \
    (defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86)))
        if (bytes < 64)
        {
            std::memcpy(dst, src, bytes);
            return;
        }
        auto* d = static_cast<unsigned char*>(dst);
        auto const* s = static_cast<unsigned char const*>(src);
        auto const addr = reinterpret_cast<std::uintptr_t>(d);
        std::size_t i = 0;
        std::size_t const head = (16 - (addr & 15)) & 15;
        if (head != 0)
        {
            std::memcpy(d, s, head);
            i = head;
        }
        for (; i + 16 <= bytes; i += 16)
        {
            __m128i const v =
                _mm_loadu_si128(reinterpret_cast<__m128i const*>(s + i));
            _mm_stream_si128(reinterpret_cast<__m128i*>(d + i), v);
        }
        _mm_sfence();
        if (i < bytes)
        {
            std::memcpy(d + i, s + i, bytes - i);
        }
#else
        std::memcpy(dst, src, bytes);
#endif
    }
}    // namespace hpx::parallel::util::detail
