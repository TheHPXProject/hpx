//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/testing.hpp>

#if !defined(HPX_COLLECTIVES_HAVE_SHARED_MEMORY)

int main()
{
    return hpx::util::report_errors();
}

#else

#include <hpx/hpx_init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

using namespace hpx::collectives;

// Trivially copyable bitwise-serializable scalar larger than the 128 B SHM
// slot, so gather/all_gather/scatter/all_to_all/reduce enter the SHM path and
// deterministically trigger per-slot mailbox overflow.
struct oversized_pod
{
    std::array<std::uint64_t, 24> words{};

    bool operator==(oversized_pod const&) const noexcept = default;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & words;
    }
};

HPX_IS_BITWISE_SERIALIZABLE(oversized_pod)

static_assert(sizeof(oversized_pod) == 192);
static_assert(
    hpx::collectives::detail::engine::is_shm_bitwise_scalar_v<oversized_pod>);

struct oversized_pod_plus
{
    oversized_pod operator()(
        oversized_pod const& lhs, oversized_pod const& rhs) const noexcept
    {
        oversized_pod out{};
        for (std::size_t i = 0; i != out.words.size(); ++i)
        {
            out.words[i] = lhs.words[i] + rhs.words[i];
        }
        return out;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

// Commutative and associative ragged vector sum (zero-pads shorter vector).
struct vector_sum_max_size
{
    template <typename T>
    std::vector<T> operator()(
        std::vector<T> const& lhs, std::vector<T> const& rhs) const
    {
        std::size_t const n = (std::max) (lhs.size(), rhs.size());
        std::vector<T> out(n, T{0});
        for (std::size_t i = 0; i != lhs.size(); ++i)
        {
            out[i] += lhs[i];
        }
        for (std::size_t i = 0; i != rhs.size(); ++i)
        {
            out[i] += rhs[i];
        }
        return out;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

// Associative non-commutative concatenation to verify exact site order in
// inclusive_scan and exclusive_scan.
struct vector_concat
{
    template <typename T>
    std::vector<T> operator()(
        std::vector<T> lhs, std::vector<T> const& rhs) const
    {
        lhs.insert(lhs.end(), rhs.begin(), rhs.end());
        return lhs;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

// M1: Bitwise-serializable 2x2 integer matrix for non-commutative associative
// SHM all_reduce ordering verification.
struct mat2x2
{
    std::int64_t m00 = 1;
    std::int64_t m01 = 0;
    std::int64_t m10 = 0;
    std::int64_t m11 = 1;

    bool operator==(mat2x2 const&) const noexcept = default;

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & m00 & m01 & m10 & m11;
    }
};

HPX_IS_BITWISE_SERIALIZABLE(mat2x2)

static_assert(std::is_trivially_copyable_v<mat2x2>);
static_assert(
    hpx::collectives::detail::engine::is_shm_bitwise_scalar_v<mat2x2>);

struct mat2x2_mul
{
    mat2x2 operator()(mat2x2 const& a, mat2x2 const& b) const noexcept
    {
        return mat2x2{a.m00 * b.m00 + a.m01 * b.m10,
            a.m00 * b.m01 + a.m01 * b.m11, a.m10 * b.m00 + a.m11 * b.m10,
            a.m10 * b.m01 + a.m11 * b.m11};
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

// M8: Lvalue-taking operator for SHM all_reduce and scans.
struct lvalue_rhs_plus
{
    int operator()(int a, int& b) const noexcept
    {
        return a + b;
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

// M4/M5: Throwing int reducer to force leader failure before inter-node phase.
struct throwing_shm_plus
{
    int operator()(int, int) const
    {
        throw std::runtime_error("shm_leader_early_failure_marker");
    }

    template <typename Archive>
    void serialize(Archive&, unsigned)
    {
    }
};

namespace {

    std::shared_ptr<hpx::collectives::detail::collective_engine> ready_engine(
        communicator const& comm)
    {
        auto eng = hpx::collectives::detail::engine_of(comm);
        HPX_TEST(eng != nullptr);
        if (eng != nullptr)
        {
            eng->ensure_setup_async().get();
        }
        return eng;
    }

    mat2x2 make_site_matrix(std::uint32_t const site) noexcept
    {
        auto const s = static_cast<std::int64_t>(site);
        return mat2x2{1, s + 1, 2 * s + 1, 3};
    }

    template <typename T>
    void expect_invalid_status(hpx::future<T>&& fut)
    {
        try
        {
            fut.get();
            HPX_TEST(false);
        }
        catch (hpx::exception const& e)
        {
            HPX_TEST_EQ(e.get_error(), hpx::error::invalid_status);
        }
        catch (...)
        {
            HPX_TEST(false);
        }
    }

    template <typename T>
    void expect_error_containing(hpx::future<T>&& fut, char const* marker)
    {
        try
        {
            fut.get();
            HPX_TEST(false);
        }
        catch (std::exception const& e)
        {
            HPX_TEST_NEQ(std::string(e.what()).find(marker), std::string::npos);
        }
        catch (...)
        {
            HPX_TEST(false);
        }
    }

    template <typename T>
    void expect_any_failure(hpx::future<T>&& fut)
    {
        try
        {
            fut.get();
            HPX_TEST(false);
        }
        catch (std::exception const&)
        {
            HPX_TEST(true);
        }
        catch (...)
        {
            HPX_TEST(false);
        }
    }

    // M1: Non-commutative associative 2x2 matrix product across SHM ranks.
    void run_noncommutative_matrix_all_reduce(communicator const& comm,
        std::uint32_t const num_sites, std::uint32_t const site,
        std::uint64_t const gen)
    {
        mat2x2 const local = make_site_matrix(site);
        mat2x2 expected = make_site_matrix(0);
        for (std::uint32_t s = 1; s != num_sites; ++s)
        {
            expected = mat2x2_mul{}(expected, make_site_matrix(s));
        }

        mat2x2 const res = all_reduce(
            comm, local, mat2x2_mul{}, this_site_arg(site), generation_arg(gen))
                               .get();
        HPX_TEST_EQ(res.m00, expected.m00);
        HPX_TEST_EQ(res.m01, expected.m01);
        HPX_TEST_EQ(res.m10, expected.m10);
        HPX_TEST_EQ(res.m11, expected.m11);
    }

    // M8: SHM all_reduce and scans with an lvalue-taking operator.
    void run_lvalue_shm_checks(communicator const& comm,
        std::shared_ptr<hpx::collectives::detail::collective_engine> const& eng,
        std::uint32_t const num_sites, std::uint32_t const site,
        std::uint64_t& gen)
    {
        int const n_int = static_cast<int>(num_sites);
        int const s_int = static_cast<int>(site);
        int const local = s_int + 1;
        int const sum_all = n_int * (n_int + 1) / 2;
        int const inc_prefix = (s_int + 1) * (s_int + 2) / 2;
        int const exc_prefix = s_int * (s_int + 1) / 2;

        HPX_TEST_EQ(
            hpx::collectives::detail::engine::all_reduce(eng, local,
                lvalue_rhs_plus{}, this_site_arg(site), generation_arg(gen++))
                .get(),
            sum_all);

        HPX_TEST_EQ(inclusive_scan(comm, local, lvalue_rhs_plus{},
                        this_site_arg(site), generation_arg(gen++))
                        .get(),
            inc_prefix);

        HPX_TEST_EQ(exclusive_scan(comm, local, lvalue_rhs_plus{},
                        this_site_arg(site), generation_arg(gen++))
                        .get(),
            exc_prefix);

        HPX_TEST_EQ(exclusive_scan(comm, local, 50, lvalue_rhs_plus{},
                        this_site_arg(site), generation_arg(gen++))
                        .get(),
            50 + exc_prefix);
    }

    oversized_pod make_pod(std::uint64_t const seed) noexcept
    {
        oversized_pod pod{};
        for (std::size_t i = 0; i != pod.words.size(); ++i)
        {
            pod.words[i] = seed * 31 + i;
        }
        return pod;
    }

    template <typename T>
    void check_vec_eq(
        std::vector<T> const& actual, std::vector<T> const& expected)
    {
        HPX_TEST_EQ(actual.size(), expected.size());
        std::size_t const n = (std::min) (actual.size(), expected.size());
        for (std::size_t i = 0; i != n; ++i)
        {
            HPX_TEST_EQ(actual[i], expected[i]);
        }
    }

    void check_pod_eq(
        oversized_pod const& actual, oversized_pod const& expected)
    {
        for (std::size_t i = 0; i != expected.words.size(); ++i)
        {
            HPX_TEST_EQ(actual.words[i], expected.words[i]);
        }
    }

    void run_all_10_collectives(communicator const& comm,
        std::uint32_t const num_sites, std::uint32_t const site,
        std::uint32_t const root, bool const test_oversized,
        bool const test_ragged)
    {
        std::uint64_t gen = 1;

        // 1. all_reduce (inline int + inline std::vector<int>(8) <= 128 B)
        {
            int const local = static_cast<int>(site * 3 + 7);
            int expected = 0;
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                expected += static_cast<int>(s * 3 + 7);
            }
            int const res = all_reduce(comm, local, std::plus<int>{},
                this_site_arg(site), generation_arg(gen++))
                                .get();
            HPX_TEST_EQ(res, expected);
        }
        {
            std::vector<int> local(8);
            std::vector<int> expected(8, 0);
            for (std::size_t k = 0; k != 8; ++k)
            {
                local[k] = static_cast<int>(
                    static_cast<std::size_t>(site + 1) * 10 + k);
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    expected[k] += static_cast<int>(
                        static_cast<std::size_t>(s + 1) * 10 + k);
                }
            }
            auto const res =
                all_reduce(comm, std::move(local), vector_sum_max_size{},
                    this_site_arg(site), generation_arg(gen++))
                    .get();
            check_vec_eq(res, expected);
        }

        // 2. broadcast (inline int + inline std::vector<int>(8))
        {
            int const expected = static_cast<int>(root * 100 + 42);
            int const res = (site == root) ?
                broadcast_to(
                    comm, expected, this_site_arg(site), generation_arg(gen++))
                    .get() :
                broadcast_from<int>(
                    comm, this_site_arg(site), generation_arg(gen++))
                    .get();
            HPX_TEST_EQ(res, expected);
        }
        {
            std::vector<int> expected(8);
            for (std::size_t k = 0; k != 8; ++k)
            {
                expected[k] = static_cast<int>(
                    static_cast<std::size_t>(root) * 50 + k + 1);
            }
            auto const res = (site == root) ?
                broadcast_to(comm, std::vector<int>(expected),
                    this_site_arg(site), generation_arg(gen++))
                    .get() :
                broadcast_from<std::vector<int>>(
                    comm, this_site_arg(site), generation_arg(gen++))
                    .get();
            check_vec_eq(res, expected);
        }

        // 3. all_gather (inline int)
        {
            int const local = static_cast<int>(100 + site * 7);
            std::vector<int> expected(num_sites);
            for (std::uint32_t s = 0; s != num_sites; ++s)
            {
                expected[s] = static_cast<int>(100 + s * 7);
            }
            auto const res = all_gather(
                comm, local, this_site_arg(site), generation_arg(gen++))
                                 .get();
            check_vec_eq(res, expected);
        }

        // 4. gather (inline int)
        {
            int const local = static_cast<int>(200 + site * 11);
            if (site == root)
            {
                std::vector<int> expected(num_sites);
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    expected[s] = static_cast<int>(200 + s * 11);
                }
                auto const res = gather_here(
                    comm, local, this_site_arg(site), generation_arg(gen++))
                                     .get();
                check_vec_eq(res, expected);
            }
            else
            {
                gather_there(
                    comm, local, this_site_arg(site), generation_arg(gen++))
                    .get();
            }
        }

        // 5. scatter (inline int)
        {
            int const expected = static_cast<int>(300 + site * 13);
            if (site == root)
            {
                std::vector<int> vals(num_sites);
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    vals[s] = static_cast<int>(300 + s * 13);
                }
                int const res = scatter_to(comm, std::move(vals),
                    this_site_arg(site), generation_arg(gen++))
                                    .get();
                HPX_TEST_EQ(res, expected);
            }
            else
            {
                int const res = scatter_from<int>(
                    comm, this_site_arg(site), generation_arg(gen++))
                                    .get();
                HPX_TEST_EQ(res, expected);
            }
        }

        // 6. all_to_all (inline int)
        {
            std::vector<int> vals(num_sites);
            std::vector<int> expected(num_sites);
            for (std::uint32_t peer = 0; peer != num_sites; ++peer)
            {
                vals[peer] = static_cast<int>(site * 100 + peer + 1);
                expected[peer] = static_cast<int>(peer * 100 + site + 1);
            }
            auto const res = all_to_all(comm, std::move(vals),
                this_site_arg(site), generation_arg(gen++))
                                 .get();
            check_vec_eq(res, expected);
        }

        // 7. inclusive_scan (inline int + ordered vector_concat)
        {
            int const local = static_cast<int>(site + 1);
            int expected = 0;
            for (std::uint32_t s = 0; s <= site; ++s)
            {
                expected += static_cast<int>(s + 1);
            }
            int const res = inclusive_scan(comm, local, std::plus<int>{},
                this_site_arg(site), generation_arg(gen++))
                                .get();
            HPX_TEST_EQ(res, expected);
        }
        {
            std::vector<int> local = {static_cast<int>(site * 10 + 1)};
            std::vector<int> expected;
            for (std::uint32_t s = 0; s <= site; ++s)
            {
                expected.push_back(static_cast<int>(s * 10 + 1));
            }
            auto const res = inclusive_scan(comm, std::move(local),
                vector_concat{}, this_site_arg(site), generation_arg(gen++))
                                 .get();
            check_vec_eq(res, expected);
        }

        // 8. exclusive_scan (no-init and with-init; int + ordered concat)
        {
            int const local = static_cast<int>(site + 1);
            int expected = 0;
            for (std::uint32_t s = 0; s != site; ++s)
            {
                expected += static_cast<int>(s + 1);
            }
            int const res = exclusive_scan(comm, local, std::plus<int>{},
                this_site_arg(site), generation_arg(gen++))
                                .get();
            HPX_TEST_EQ(res, expected);
        }
        {
            int const local = static_cast<int>(site + 1);
            int const init = 100;
            int expected = init;
            for (std::uint32_t s = 0; s != site; ++s)
            {
                expected += static_cast<int>(s + 1);
            }
            int const res = exclusive_scan(comm, local, init, std::plus<int>{},
                this_site_arg(site), generation_arg(gen++))
                                .get();
            HPX_TEST_EQ(res, expected);
        }
        {
            std::vector<int> local = {static_cast<int>(site + 10)};
            std::vector<int> expected;
            for (std::uint32_t s = 0; s != site; ++s)
            {
                expected.push_back(static_cast<int>(s + 10));
            }
            auto const res = exclusive_scan(comm, std::move(local),
                vector_concat{}, this_site_arg(site), generation_arg(gen++))
                                 .get();
            check_vec_eq(res, expected);
        }
        {
            std::vector<int> local = {static_cast<int>(site + 10)};
            std::vector<int> init = {-1, -2};
            std::vector<int> expected = init;
            for (std::uint32_t s = 0; s != site; ++s)
            {
                expected.push_back(static_cast<int>(s + 10));
            }
            auto const res =
                exclusive_scan(comm, std::move(local), std::move(init),
                    vector_concat{}, this_site_arg(site), generation_arg(gen++))
                    .get();
            check_vec_eq(res, expected);
        }

        // 9. barrier
        barrier(comm, this_site_arg(site), generation_arg(gen++)).get();

        // 10. reduce (inline int)
        {
            int const local = static_cast<int>(site * 5 + 3);
            if (site == root)
            {
                int expected = 0;
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    expected += static_cast<int>(s * 5 + 3);
                }
                int const res = reduce_here(comm, local, std::plus<int>{},
                    this_site_arg(site), generation_arg(gen++))
                                    .get();
                HPX_TEST_EQ(res, expected);
            }
            else
            {
                reduce_there(
                    comm, local, this_site_arg(site), generation_arg(gen++))
                    .get();
            }
        }

        // Oversized payloads (> 128 B slot_size -> per-slot mailbox overflow)
        if (test_oversized)
        {
            constexpr std::size_t big_n = 64;    // 512 B + 8 B header > 128 B

            // Oversized all_reduce
            {
                std::vector<double> local(big_n);
                std::vector<double> expected(big_n, 0.0);
                for (std::size_t k = 0; k != big_n; ++k)
                {
                    local[k] = static_cast<double>(site + 1 + k);
                    for (std::uint32_t s = 0; s != num_sites; ++s)
                    {
                        expected[k] += static_cast<double>(s + 1 + k);
                    }
                }
                auto const res =
                    all_reduce(comm, std::move(local), vector_sum_max_size{},
                        this_site_arg(site), generation_arg(gen++))
                        .get();
                check_vec_eq(res, expected);
            }

            // Oversized broadcast
            {
                std::vector<double> expected(big_n);
                for (std::size_t k = 0; k != big_n; ++k)
                {
                    expected[k] = static_cast<double>(
                        static_cast<std::size_t>(root) * 100 + k + 1);
                }
                auto const res = (site == root) ?
                    broadcast_to(comm, std::vector<double>(expected),
                        this_site_arg(site), generation_arg(gen++))
                        .get() :
                    broadcast_from<std::vector<double>>(
                        comm, this_site_arg(site), generation_arg(gen++))
                        .get();
                check_vec_eq(res, expected);
            }

            // Oversized inclusive_scan
            {
                std::vector<double> local(big_n);
                std::vector<double> expected(big_n, 0.0);
                for (std::size_t k = 0; k != big_n; ++k)
                {
                    local[k] = static_cast<double>(site + 1 + k);
                    for (std::uint32_t s = 0; s <= site; ++s)
                    {
                        expected[k] += static_cast<double>(s + 1 + k);
                    }
                }
                auto const res = inclusive_scan(comm, std::move(local),
                    vector_sum_max_size{}, this_site_arg(site),
                    generation_arg(gen++))
                                     .get();
                check_vec_eq(res, expected);
            }

            // Oversized exclusive_scan (no-init and with-init)
            {
                std::vector<double> local(big_n);
                for (std::size_t k = 0; k != big_n; ++k)
                {
                    local[k] = static_cast<double>(site + 1 + k);
                }
                std::vector<double> expected;
                if (site > 0)
                {
                    expected.assign(big_n, 0.0);
                    for (std::size_t k = 0; k != big_n; ++k)
                    {
                        for (std::uint32_t s = 0; s != site; ++s)
                        {
                            expected[k] += static_cast<double>(s + 1 + k);
                        }
                    }
                }
                auto const res = exclusive_scan(comm, std::move(local),
                    vector_sum_max_size{}, this_site_arg(site),
                    generation_arg(gen++))
                                     .get();
                check_vec_eq(res, expected);
            }
            {
                std::vector<double> local(big_n);
                std::vector<double> init(big_n, 1000.0);
                std::vector<double> expected = init;
                for (std::size_t k = 0; k != big_n; ++k)
                {
                    local[k] = static_cast<double>(site + 1 + k);
                    for (std::uint32_t s = 0; s != site; ++s)
                    {
                        expected[k] += static_cast<double>(s + 1 + k);
                    }
                }
                auto const res = exclusive_scan(comm, std::move(local),
                    std::move(init), vector_sum_max_size{}, this_site_arg(site),
                    generation_arg(gen++))
                                     .get();
                check_vec_eq(res, expected);
            }

            // Oversized bitwise-scalar SHM ops (192 B > 128 B slot)
            {
                auto const local = make_pod(100 + site);
                if (site == root)
                {
                    auto const res = gather_here(
                        comm, local, this_site_arg(site), generation_arg(gen++))
                                         .get();
                    HPX_TEST_EQ(
                        res.size(), static_cast<std::size_t>(num_sites));
                    for (std::uint32_t s = 0; s != num_sites; ++s)
                    {
                        check_pod_eq(res[s], make_pod(100 + s));
                    }
                }
                else
                {
                    gather_there(
                        comm, local, this_site_arg(site), generation_arg(gen++))
                        .get();
                }
            }
            {
                auto const local = make_pod(200 + site);
                auto const res = all_gather(
                    comm, local, this_site_arg(site), generation_arg(gen++))
                                     .get();
                HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    check_pod_eq(res[s], make_pod(200 + s));
                }
            }
            {
                auto const expected = make_pod(300 + site);
                if (site == root)
                {
                    std::vector<oversized_pod> vals(num_sites);
                    for (std::uint32_t s = 0; s != num_sites; ++s)
                    {
                        vals[s] = make_pod(300 + s);
                    }
                    auto const res = scatter_to(comm, std::move(vals),
                        this_site_arg(site), generation_arg(gen++))
                                         .get();
                    check_pod_eq(res, expected);
                }
                else
                {
                    auto const res = scatter_from<oversized_pod>(
                        comm, this_site_arg(site), generation_arg(gen++))
                                         .get();
                    check_pod_eq(res, expected);
                }
            }
            {
                std::vector<oversized_pod> vals(num_sites);
                for (std::uint32_t peer = 0; peer != num_sites; ++peer)
                {
                    vals[peer] = make_pod(400 + site * 16 + peer);
                }
                auto const res = all_to_all(comm, std::move(vals),
                    this_site_arg(site), generation_arg(gen++))
                                     .get();
                HPX_TEST_EQ(res.size(), static_cast<std::size_t>(num_sites));
                for (std::uint32_t peer = 0; peer != num_sites; ++peer)
                {
                    check_pod_eq(res[peer], make_pod(400 + peer * 16 + site));
                }
            }
            {
                auto const local = make_pod(500 + site);
                if (site == root)
                {
                    oversized_pod expected{};
                    for (std::uint32_t s = 0; s != num_sites; ++s)
                    {
                        expected =
                            oversized_pod_plus{}(expected, make_pod(500 + s));
                    }
                    auto const res =
                        reduce_here(comm, local, oversized_pod_plus{},
                            this_site_arg(site), generation_arg(gen++))
                            .get();
                    check_pod_eq(res, expected);
                }
                else
                {
                    reduce_there(
                        comm, local, this_site_arg(site), generation_arg(gen++))
                        .get();
                }
            }
        }

        // Ragged sizes across ranks: inline (4 doubles = 40 B <= 128 B) mixed
        // with overflow (64 doubles = 520 B > 128 B) in the same collective.
        if (test_ragged)
        {
            constexpr std::size_t small_n = 4;
            constexpr std::size_t big_n = 64;

            // Even ranks send small (inline SHM), odd ranks send big (overflow)
            {
                std::size_t const my_n = (site % 2 == 0) ? small_n : big_n;
                std::vector<double> local(my_n);
                for (std::size_t k = 0; k != my_n; ++k)
                {
                    local[k] = static_cast<double>(
                        static_cast<std::size_t>(site + 1) * 10 + k);
                }
                std::vector<double> expected(big_n, 0.0);
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    std::size_t const sn = (s % 2 == 0) ? small_n : big_n;
                    for (std::size_t k = 0; k != sn; ++k)
                    {
                        expected[k] += static_cast<double>(
                            static_cast<std::size_t>(s + 1) * 10 + k);
                    }
                }
                auto const res =
                    all_reduce(comm, std::move(local), vector_sum_max_size{},
                        this_site_arg(site), generation_arg(gen++))
                        .get();
                check_vec_eq(res, expected);
            }

            // Reversed parity: even ranks send big, odd ranks send small
            {
                std::size_t const my_n = (site % 2 == 0) ? big_n : small_n;
                std::vector<double> local(my_n);
                for (std::size_t k = 0; k != my_n; ++k)
                {
                    local[k] = static_cast<double>(
                        static_cast<std::size_t>(site + 1) * 20 + k);
                }
                std::vector<double> expected(big_n, 0.0);
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    std::size_t const sn = (s % 2 == 0) ? big_n : small_n;
                    for (std::size_t k = 0; k != sn; ++k)
                    {
                        expected[k] += static_cast<double>(
                            static_cast<std::size_t>(s + 1) * 20 + k);
                    }
                }
                auto const res =
                    all_reduce(comm, std::move(local), vector_sum_max_size{},
                        this_site_arg(site), generation_arg(gen++))
                        .get();
                check_vec_eq(res, expected);
            }

            // Ragged inclusive_scan
            {
                std::size_t const my_n = (site % 2 == 0) ? small_n : big_n;
                std::vector<double> local(my_n);
                for (std::size_t k = 0; k != my_n; ++k)
                {
                    local[k] = static_cast<double>(site + 1 + k);
                }
                std::size_t const exp_n = (site == 0) ? small_n : big_n;
                std::vector<double> expected(exp_n, 0.0);
                for (std::uint32_t s = 0; s <= site; ++s)
                {
                    std::size_t const sn = (s % 2 == 0) ? small_n : big_n;
                    for (std::size_t k = 0; k != sn; ++k)
                    {
                        expected[k] += static_cast<double>(s + 1 + k);
                    }
                }
                auto const res = inclusive_scan(comm, std::move(local),
                    vector_sum_max_size{}, this_site_arg(site),
                    generation_arg(gen++))
                                     .get();
                check_vec_eq(res, expected);
            }
        }

        barrier(comm, this_site_arg(site), generation_arg(gen++)).get();
    }

    // Launch 12 concurrent generations (> slot_depth = 4) without waiting
    // between launches to trigger deterministic slot-busy mailbox overflow.
    void run_concurrent_12_shm(communicator const& comm,
        std::uint32_t const num_sites, std::uint32_t const site,
        std::uint32_t const root)
    {
        struct int_expect
        {
            hpx::future<int> fut;
            int expected;
        };
        struct vec_int_expect
        {
            hpx::future<std::vector<int>> fut;
            std::vector<int> expected;
        };
        struct vec_dbl_expect
        {
            hpx::future<std::vector<double>> fut;
            std::vector<double> expected;
        };

        std::vector<int_expect> int_checks;
        std::vector<vec_int_expect> vec_int_checks;
        std::vector<vec_dbl_expect> vec_dbl_checks;
        std::vector<hpx::future<void>> void_checks;

        auto launch = [&](std::uint64_t const g) {
            switch (g)
            {
            case 1:
            {
                int const local = static_cast<int>(g * 10 + site);
                int expected = 0;
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    expected += static_cast<int>(g * 10 + s);
                }
                int_checks.push_back(
                    {all_reduce(comm, local, std::plus<int>{},
                         this_site_arg(site), generation_arg(g)),
                        expected});
                break;
            }
            case 2:
            {
                int const expected = 2026;
                int_checks.push_back({(site == root) ?
                        broadcast_to(comm, expected, this_site_arg(site),
                            generation_arg(g)) :
                        broadcast_from<int>(
                            comm, this_site_arg(site), generation_arg(g)),
                    expected});
                break;
            }
            case 3:
            {
                int const local = static_cast<int>(300 + site);
                std::vector<int> expected(num_sites);
                for (std::uint32_t s = 0; s != num_sites; ++s)
                {
                    expected[s] = static_cast<int>(300 + s);
                }
                vec_int_checks.push_back(
                    {all_gather(
                         comm, local, this_site_arg(site), generation_arg(g)),
                        std::move(expected)});
                break;
            }
            case 4:
            {
                int const local = static_cast<int>(400 + site);
                if (site == root)
                {
                    std::vector<int> expected(num_sites);
                    for (std::uint32_t s = 0; s != num_sites; ++s)
                    {
                        expected[s] = static_cast<int>(400 + s);
                    }
                    vec_int_checks.push_back(
                        {gather_here(comm, local, this_site_arg(site),
                             generation_arg(g)),
                            std::move(expected)});
                }
                else
                {
                    void_checks.push_back(gather_there(
                        comm, local, this_site_arg(site), generation_arg(g)));
                }
                break;
            }
            case 5:
            {
                int const expected = static_cast<int>(500 + site);
                if (site == root)
                {
                    std::vector<int> vals(num_sites);
                    for (std::uint32_t s = 0; s != num_sites; ++s)
                    {
                        vals[s] = static_cast<int>(500 + s);
                    }
                    int_checks.push_back(
                        {scatter_to(comm, std::move(vals), this_site_arg(site),
                             generation_arg(g)),
                            expected});
                }
                else
                {
                    int_checks.push_back(
                        {scatter_from<int>(
                             comm, this_site_arg(site), generation_arg(g)),
                            expected});
                }
                break;
            }
            case 6:
            {
                std::vector<int> vals(num_sites);
                std::vector<int> expected(num_sites);
                for (std::uint32_t p = 0; p != num_sites; ++p)
                {
                    vals[p] = static_cast<int>(600 + site * 10 + p);
                    expected[p] = static_cast<int>(600 + p * 10 + site);
                }
                vec_int_checks.push_back(
                    {all_to_all(comm, std::move(vals), this_site_arg(site),
                         generation_arg(g)),
                        std::move(expected)});
                break;
            }
            case 7:
            {
                int const local = static_cast<int>(site + 1);
                int expected = 0;
                for (std::uint32_t s = 0; s <= site; ++s)
                {
                    expected += static_cast<int>(s + 1);
                }
                int_checks.push_back(
                    {inclusive_scan(comm, local, std::plus<int>{},
                         this_site_arg(site), generation_arg(g)),
                        expected});
                break;
            }
            case 8:
            {
                int const local = static_cast<int>(site + 2);
                int expected = 0;
                for (std::uint32_t s = 0; s != site; ++s)
                {
                    expected += static_cast<int>(s + 2);
                }
                int_checks.push_back(
                    {exclusive_scan(comm, local, std::plus<int>{},
                         this_site_arg(site), generation_arg(g)),
                        expected});
                break;
            }
            case 9:
            {
                void_checks.push_back(
                    barrier(comm, this_site_arg(site), generation_arg(g)));
                break;
            }
            case 10:
            {
                int const local = static_cast<int>(1000 + site);
                if (site == root)
                {
                    int expected = 0;
                    for (std::uint32_t s = 0; s != num_sites; ++s)
                    {
                        expected += static_cast<int>(1000 + s);
                    }
                    int_checks.push_back(
                        {reduce_here(comm, local, std::plus<int>{},
                             this_site_arg(site), generation_arg(g)),
                            expected});
                }
                else
                {
                    void_checks.push_back(reduce_there(
                        comm, local, this_site_arg(site), generation_arg(g)));
                }
                break;
            }
            case 11:
            {
                constexpr std::size_t big_n = 64;
                std::vector<double> local(big_n);
                std::vector<double> expected(big_n, 0.0);
                for (std::size_t k = 0; k != big_n; ++k)
                {
                    local[k] = static_cast<double>(site + k + 1);
                    for (std::uint32_t s = 0; s != num_sites; ++s)
                    {
                        expected[k] += static_cast<double>(s + k + 1);
                    }
                }
                vec_dbl_checks.push_back(
                    {all_reduce(comm, std::move(local), vector_sum_max_size{},
                         this_site_arg(site), generation_arg(g)),
                        std::move(expected)});
                break;
            }
            case 12:
            {
                constexpr std::size_t big_n = 64;
                std::vector<double> expected(big_n);
                for (std::size_t k = 0; k != big_n; ++k)
                {
                    expected[k] = static_cast<double>(1200 + k);
                }
                if (site == root)
                {
                    vec_dbl_checks.push_back(
                        {broadcast_to(comm, std::vector<double>(expected),
                             this_site_arg(site), generation_arg(g)),
                            std::move(expected)});
                }
                else
                {
                    vec_dbl_checks.push_back(
                        {broadcast_from<std::vector<double>>(
                             comm, this_site_arg(site), generation_arg(g)),
                            std::move(expected)});
                }
                break;
            }
            default:
                HPX_TEST(false);
                break;
            }
        };

        if (site % 2 == 0)
        {
            for (std::uint64_t g = 1; g <= 12; ++g)
            {
                launch(g);
            }
        }
        else
        {
            for (std::uint64_t g = 12; g >= 1; --g)
            {
                launch(g);
            }
        }

        HPX_TEST_EQ(int_checks.size() + vec_int_checks.size() +
                vec_dbl_checks.size() + void_checks.size(),
            std::size_t{12});

        for (auto& c : int_checks)
        {
            HPX_TEST_EQ(c.fut.get(), c.expected);
        }
        for (auto& c : vec_int_checks)
        {
            check_vec_eq(c.fut.get(), c.expected);
        }
        for (auto& c : vec_dbl_checks)
        {
            check_vec_eq(c.fut.get(), c.expected);
        }
        for (auto& f : void_checks)
        {
            f.get();
        }

        barrier(comm, this_site_arg(site), generation_arg(13)).get();
    }

    // Test 1: Same-node SHM (all ranks on 1 node)
    void test_same_node_shm(
        std::uint32_t const num_localities, std::uint32_t const here)
    {
        hpx::set_config_entry("hpx.lcos.collectives.shared_memory", "1");
        hpx::set_config_entry("hpx.lcos.collectives.shared_memory_group", "");

        // 1a: root_site = 0
        {
            auto comm = create_communicator(hpx::launch::sync,
                "/test/engine_shm/same_node_r0/", num_sites_arg(num_localities),
                this_site_arg(here), generation_arg(), root_site_arg(0));
            auto const eng = ready_engine(comm);
            HPX_TEST(eng->has_shm());
            HPX_TEST_EQ(eng->num_nodes(), std::uint32_t{1});
            HPX_TEST(eng->shm_nodes_contiguous());

            run_all_10_collectives(comm, num_localities, here, 0, true, true);

            // M1 + M8 on single-node SHM
            run_noncommutative_matrix_all_reduce(
                comm, num_localities, here, 500);
            std::uint64_t lv_gen = 510;
            run_lvalue_shm_checks(comm, eng, num_localities, here, lv_gen);
            barrier(comm, this_site_arg(here), generation_arg(lv_gen++)).get();
        }

        // 1b: non-leader root (root_site = 1)
        {
            auto comm = create_communicator(hpx::launch::sync,
                "/test/engine_shm/same_node_r1/", num_sites_arg(num_localities),
                this_site_arg(here), generation_arg(), root_site_arg(1));
            auto const eng = ready_engine(comm);
            HPX_TEST(eng->has_shm());
            HPX_TEST_EQ(eng->num_nodes(), std::uint32_t{1});
            HPX_TEST_EQ(eng->root_site(), std::uint32_t{1});

            run_all_10_collectives(comm, num_localities, here, 1, true, true);
        }

        // 1c: 12 concurrent generations (> slot_depth = 4)
        {
            auto comm = create_communicator(hpx::launch::sync,
                "/test/engine_shm/same_node_concurrent/",
                num_sites_arg(num_localities), this_site_arg(here),
                generation_arg(), root_site_arg(0));
            auto const eng = ready_engine(comm);
            HPX_TEST(eng->has_shm());

            run_concurrent_12_shm(comm, num_localities, here, 0);
        }
    }

    // Test 2a: Simulated 2 nodes x 2 ranks ({0,1} in "nodeA", {2,3} in "nodeB")
    void test_simulated_two_nodes(
        std::uint32_t const num_localities, std::uint32_t const here)
    {
        std::uint32_t const half = num_localities / 2;
        std::string const group = (here < half) ? "nodeA" : "nodeB";
        hpx::set_config_entry("hpx.lcos.collectives.shared_memory", "1");
        hpx::set_config_entry(
            "hpx.lcos.collectives.shared_memory_group", group);

        // Test leader root (0), non-leader on nodeA (1), and non-leader on
        // nodeB (num_localities - 1, i.e. 3 on 4 localities).
        std::array<std::uint32_t, 3> const roots = {{0, 1, num_localities - 1}};
        for (std::uint32_t const root : roots)
        {
            std::string const name =
                "/test/engine_shm/two_nodes_r" + std::to_string(root) + "/";
            auto comm = create_communicator(hpx::launch::sync, name.c_str(),
                num_sites_arg(num_localities), this_site_arg(here),
                generation_arg(), root_site_arg(root));
            auto const eng = ready_engine(comm);
            HPX_TEST(eng->has_shm());
            HPX_TEST_EQ(eng->num_nodes(), std::uint32_t{2});
            HPX_TEST(eng->shm_nodes_contiguous());
            HPX_TEST_EQ(eng->root_site(), root);
            HPX_TEST_EQ(eng->root_node(),
                root < half ? std::uint32_t{0} : std::uint32_t{1});

            run_all_10_collectives(
                comm, num_localities, here, root, true, true);

            if (root == 0)
            {
                // M1 + M8 across 2 contiguous SHM nodes
                run_noncommutative_matrix_all_reduce(
                    comm, num_localities, here, 500);
                std::uint64_t lv_gen = 510;
                run_lvalue_shm_checks(comm, eng, num_localities, here, lv_gen);
                barrier(comm, this_site_arg(here), generation_arg(lv_gen++))
                    .get();
            }
        }

        // Also stress 12 concurrent generations across 2 simulated nodes with
        // non-leader root 1.
        {
            auto comm = create_communicator(hpx::launch::sync,
                "/test/engine_shm/two_nodes_concurrent/",
                num_sites_arg(num_localities), this_site_arg(here),
                generation_arg(), root_site_arg(1));
            auto const eng = ready_engine(comm);
            HPX_TEST(eng->has_shm());
            HPX_TEST_EQ(eng->num_nodes(), std::uint32_t{2});

            run_concurrent_12_shm(comm, num_localities, here, 1);
        }
    }

    // Test 2b: Uneven 2+1+1 nodes ({0,1} in "g0", {2} in "g1", {3} in "g2")
    void test_simulated_uneven_singleton_nodes(
        std::uint32_t const num_localities, std::uint32_t const here)
    {
        std::string const group =
            (here < 2) ? "g0" : ("g" + std::to_string(here - 1));
        hpx::set_config_entry("hpx.lcos.collectives.shared_memory", "1");
        hpx::set_config_entry(
            "hpx.lcos.collectives.shared_memory_group", group);

        // Test root on 2-rank leader (0), 2-rank follower (1), and singleton
        // node (2).
        std::array<std::uint32_t, 3> const roots = {{0, 1, 2}};
        for (std::uint32_t const root : roots)
        {
            std::string const name =
                "/test/engine_shm/uneven_r" + std::to_string(root) + "/";
            auto comm = create_communicator(hpx::launch::sync, name.c_str(),
                num_sites_arg(num_localities), this_site_arg(here),
                generation_arg(), root_site_arg(root));
            auto const eng = ready_engine(comm);
            HPX_TEST(eng->has_shm());
            HPX_TEST_EQ(eng->num_nodes(), num_localities - 1);
            HPX_TEST(eng->shm_nodes_contiguous());
            HPX_TEST(eng->shm() != nullptr);
            HPX_TEST_EQ(eng->shm()->topo.local_size,
                here < 2 ? std::uint32_t{2} : std::uint32_t{1});

            run_all_10_collectives(
                comm, num_localities, here, root, true, true);
        }
    }

    // Test 2c: Non-contiguous placement ({0,2} in "even", {1,3} in "odd")
    void test_simulated_noncontiguous_nodes(
        std::uint32_t const num_localities, std::uint32_t const here)
    {
        std::string const group = (here % 2 == 0) ? "even" : "odd";
        hpx::set_config_entry("hpx.lcos.collectives.shared_memory", "1");
        hpx::set_config_entry(
            "hpx.lcos.collectives.shared_memory_group", group);

        std::array<std::uint32_t, 2> const roots = {{0, num_localities - 1}};
        for (std::uint32_t const root : roots)
        {
            std::string const name =
                "/test/engine_shm/noncontig_r" + std::to_string(root) + "/";
            auto comm = create_communicator(hpx::launch::sync, name.c_str(),
                num_sites_arg(num_localities), this_site_arg(here),
                generation_arg(), root_site_arg(root));
            auto const eng = ready_engine(comm);
            HPX_TEST(eng->has_shm());
            HPX_TEST_EQ(eng->num_nodes(), std::uint32_t{2});
            HPX_TEST(!eng->shm_nodes_contiguous());

            run_all_10_collectives(
                comm, num_localities, here, root, true, true);
        }
    }

    // M3: Duplicate explicit SHM generation on the same site while the first
    // call is still pending must fail with invalid_status without corrupting
    // the pending operation or later generations.
    void test_duplicate_shm_generation(
        std::uint32_t const num_localities, std::uint32_t const here)
    {
        hpx::set_config_entry("hpx.lcos.collectives.shared_memory", "1");
        hpx::set_config_entry("hpx.lcos.collectives.shared_memory_group", "");

        auto comm = create_communicator(hpx::launch::sync,
            "/test/engine_shm/dup_gen/", num_sites_arg(num_localities),
            this_site_arg(here), generation_arg(), root_site_arg(0));
        auto const eng = ready_engine(comm);
        HPX_TEST(eng->has_shm());

        int const n_int = static_cast<int>(num_localities);
        int const expected_sum = n_int * 100 + n_int * (n_int - 1) / 2;

        // 1. Duplicate broadcast_from on follower site 1 (gen 10; gate gen 11).
        if (here == 1)
        {
            auto first =
                broadcast_from<int>(comm, this_site_arg(1), generation_arg(10));
            auto dup =
                broadcast_from<int>(comm, this_site_arg(1), generation_arg(10));
            expect_invalid_status(HPX_MOVE(dup));

            barrier(comm, this_site_arg(1), generation_arg(11)).get();
            HPX_TEST_EQ(first.get(), 4242);
        }
        else
        {
            barrier(comm, this_site_arg(here), generation_arg(11)).get();
            int const res = (here == 0) ?
                broadcast_to(comm, 4242, this_site_arg(0), generation_arg(10))
                    .get() :
                broadcast_from<int>(
                    comm, this_site_arg(here), generation_arg(10))
                    .get();
            HPX_TEST_EQ(res, 4242);
        }

        // 2. Duplicate all_reduce on follower site 1 (gen 20; gate gen 21).
        if (here == 1)
        {
            auto first = all_reduce(comm, 101, std::plus<int>{},
                this_site_arg(1), generation_arg(20));
            auto dup = all_reduce(comm, 999, std::plus<int>{}, this_site_arg(1),
                generation_arg(20));
            expect_invalid_status(HPX_MOVE(dup));

            barrier(comm, this_site_arg(1), generation_arg(21)).get();
            HPX_TEST_EQ(first.get(), expected_sum);
        }
        else
        {
            barrier(comm, this_site_arg(here), generation_arg(21)).get();
            int const res = all_reduce(comm, 100 + static_cast<int>(here),
                std::plus<int>{}, this_site_arg(here), generation_arg(20))
                                .get();
            HPX_TEST_EQ(res, expected_sum);
        }

        // 3. Duplicate all_reduce on leader site 0 (gen 30; gate gen 31).
        if (here == 0)
        {
            auto first = all_reduce(comm, 100, std::plus<int>{},
                this_site_arg(0), generation_arg(30));
            auto dup = all_reduce(comm, 888, std::plus<int>{}, this_site_arg(0),
                generation_arg(30));
            expect_invalid_status(HPX_MOVE(dup));

            barrier(comm, this_site_arg(0), generation_arg(31)).get();
            HPX_TEST_EQ(first.get(), expected_sum);
        }
        else
        {
            barrier(comm, this_site_arg(here), generation_arg(31)).get();
            int const res = all_reduce(comm, 100 + static_cast<int>(here),
                std::plus<int>{}, this_site_arg(here), generation_arg(30))
                                .get();
            HPX_TEST_EQ(res, expected_sum);
        }

        // 4. Subsequent generations succeed cleanly.
        HPX_TEST_EQ(
            all_reduce(comm, 100 + static_cast<int>(here), std::plus<int>{},
                this_site_arg(here), generation_arg(40))
                .get(),
            expected_sum);
        int const bcast = (here == 0) ?
            broadcast_to(comm, 5150, this_site_arg(0), generation_arg(41))
                .get() :
            broadcast_from<int>(comm, this_site_arg(here), generation_arg(41))
                .get();
        HPX_TEST_EQ(bcast, 5150);
        barrier(comm, this_site_arg(here), generation_arg(42)).get();
    }

    // M4 & M5: Repeated failing SHM generations (> slot_depth = 4) across
    // multi-node topologies (2x2 and 3+1 sibling followers), verifying early
    // inter-node cancellation and full local slot draining, followed by healthy
    // generations.
    void test_repeated_failing_shm_generations(
        std::uint32_t const num_localities, std::uint32_t const here)
    {
        constexpr std::uint64_t fail_iters = 10;    // > slot_depth (4)

        // Part A: 2 nodes x 2 ranks ({0,1} in "failA", {2,3} in "failB")
        {
            std::uint32_t const half = num_localities / 2;
            std::string const group = (here < half) ? "failA" : "failB";
            hpx::set_config_entry("hpx.lcos.collectives.shared_memory", "1");
            hpx::set_config_entry(
                "hpx.lcos.collectives.shared_memory_group", group);

            auto comm = create_communicator(hpx::launch::sync,
                "/test/engine_shm/repeated_fail_2x2/",
                num_sites_arg(num_localities), this_site_arg(here),
                generation_arg(), root_site_arg(0));
            auto const eng = ready_engine(comm);
            HPX_TEST(eng->has_shm());
            HPX_TEST_EQ(eng->num_nodes(), std::uint32_t{2});

            // 10 failing all_reduce generations: leader 0 throws before
            // inter-node phase (verifies M4 cancel_inter_node + leader poison).
            for (std::uint64_t g = 1; g <= fail_iters; ++g)
            {
                auto fut = (here == 0) ?
                    all_reduce(comm, static_cast<int>(here + 1),
                        throwing_shm_plus{}, this_site_arg(here),
                        generation_arg(g)) :
                    all_reduce(comm, static_cast<int>(here + 1),
                        std::plus<int>{}, this_site_arg(here),
                        generation_arg(g));
                expect_error_containing(
                    HPX_MOVE(fut), "shm_leader_early_failure_marker");
            }

            // 10 failing all_to_all generations: follower 1 passes undersized
            // row -> leader fails before inter-node phase and all ranks fail.
            for (std::uint64_t i = 0; i != fail_iters; ++i)
            {
                std::uint64_t const g = 20 + i;
                std::vector<int> vals(
                    here == 1 ? num_localities - 1 : num_localities,
                    static_cast<int>(here + 1));
                expect_any_failure(all_to_all(comm, HPX_MOVE(vals),
                    this_site_arg(here), generation_arg(g)));
            }

            // 10 failing inclusive_scan generations: leader 0 throws before
            // inter-node phase.
            for (std::uint64_t i = 0; i != fail_iters; ++i)
            {
                std::uint64_t const g = 40 + i;
                auto fut = (here == 0) ?
                    inclusive_scan(comm, static_cast<int>(here + 1),
                        throwing_shm_plus{}, this_site_arg(here),
                        generation_arg(g)) :
                    inclusive_scan(comm, static_cast<int>(here + 1),
                        std::plus<int>{}, this_site_arg(here),
                        generation_arg(g));
                expect_error_containing(
                    HPX_MOVE(fut), "shm_leader_early_failure_marker");
            }

            // Healthy follow-up generations across collectives.
            int const n_int = static_cast<int>(num_localities);
            int const sum = n_int * (n_int + 1) / 2;
            for (std::uint64_t i = 0; i != 6; ++i)
            {
                std::uint64_t const base = 100 + i * 10;
                HPX_TEST_EQ(all_reduce(comm, static_cast<int>(here + 1),
                                std::plus<int>{}, this_site_arg(here),
                                generation_arg(base))
                                .get(),
                    sum);

                std::vector<int> send(num_localities);
                for (std::uint32_t p = 0; p != num_localities; ++p)
                {
                    send[p] = static_cast<int>(here * 10 + p);
                }
                auto a2a = all_to_all(comm, HPX_MOVE(send), this_site_arg(here),
                    generation_arg(base + 1))
                               .get();
                HPX_TEST_EQ(
                    a2a.size(), static_cast<std::size_t>(num_localities));
                for (std::uint32_t p = 0; p != num_localities; ++p)
                {
                    HPX_TEST_EQ(a2a[p], static_cast<int>(p * 10 + here));
                }

                int const s_int = static_cast<int>(here);
                HPX_TEST_EQ(inclusive_scan(comm, s_int + 1, std::plus<int>{},
                                this_site_arg(here), generation_arg(base + 2))
                                .get(),
                    (s_int + 1) * (s_int + 2) / 2);
            }
            barrier(comm, this_site_arg(here), generation_arg(200)).get();
        }

        // Part B: 3+1 multi-node ({0,1,2} in "m5_node0", {3..} in "m5_node1")
        // so node 0 has TWO sibling followers (site 1 failing, site 2 healthy)
        // verifying M5: leader drains all sibling up_slots before failing.
        {
            std::string const group = (here < 3) ? "m5_node0" : "m5_node1";
            hpx::set_config_entry("hpx.lcos.collectives.shared_memory", "1");
            hpx::set_config_entry(
                "hpx.lcos.collectives.shared_memory_group", group);

            auto comm = create_communicator(hpx::launch::sync,
                "/test/engine_shm/repeated_fail_3plus1/",
                num_sites_arg(num_localities), this_site_arg(here),
                generation_arg(), root_site_arg(0));
            auto const eng = ready_engine(comm);
            HPX_TEST(eng->has_shm());
            HPX_TEST_EQ(eng->num_nodes(), std::uint32_t{2});

            // 10 failing all_to_all generations: follower 1 fails with bad size
            // while sibling follower 2 publishes valid payload to up_slot(2,g).
            for (std::uint64_t g = 1; g <= fail_iters; ++g)
            {
                std::vector<int> vals(
                    here == 1 ? num_localities - 1 : num_localities,
                    static_cast<int>(here + 1));
                expect_any_failure(all_to_all(comm, HPX_MOVE(vals),
                    this_site_arg(here), generation_arg(g)));
            }

            // 10 failing gather generations: follower 1 injects error into
            // up_slot(1, g) while sibling follower 2 publishes a valid payload
            // via gather_there. Leader 0 must drain up_slot(2, g) before
            // failing gather_here so ring slots never leak.
            namespace det = hpx::collectives::detail;
            for (std::uint64_t i = 0; i != fail_iters; ++i)
            {
                std::uint64_t const g = 20 + i;
                if (here == 0)
                {
                    expect_error_containing(
                        gather_here(
                            comm, 10, this_site_arg(0), generation_arg(g)),
                        "m5_gather_follower_error");
                }
                else if (here == 1)
                {
                    if (!det::try_publish_error(eng->shm()->up_slot(1, g), g,
                            det::engine::op_kind::gather,
                            "m5_gather_follower_error", 1))
                    {
                        det::engine::send_overflow_error(*eng, 0, g,
                            det::engine::op_kind::gather,
                            det::engine::msg_phase::shm_up_overflow,
                            "m5_gather_follower_error");
                    }
                }
                else if (here == 2)
                {
                    gather_there(comm, 20, this_site_arg(2), generation_arg(g))
                        .get();
                }
                else
                {
                    try
                    {
                        gather_there(comm, static_cast<int>(here * 10),
                            this_site_arg(here), generation_arg(g))
                            .get();
                    }
                    catch (std::exception const&)
                    {
                        HPX_TEST(true);
                    }
                }
                barrier(comm, this_site_arg(here), generation_arg(200 + i))
                    .get();
            }

            // 10 failing reduce generations with the same sibling-follower
            // drain check on up_slot(2, g).
            for (std::uint64_t i = 0; i != fail_iters; ++i)
            {
                std::uint64_t const g = 40 + i;
                if (here == 0)
                {
                    expect_error_containing(
                        reduce_here(comm, 10, std::plus<int>{},
                            this_site_arg(0), generation_arg(g)),
                        "m5_reduce_follower_error");
                }
                else if (here == 1)
                {
                    if (!det::try_publish_error(eng->shm()->up_slot(1, g), g,
                            det::engine::op_kind::reduce,
                            "m5_reduce_follower_error", 1))
                    {
                        det::engine::send_overflow_error(*eng, 0, g,
                            det::engine::op_kind::reduce,
                            det::engine::msg_phase::shm_up_overflow,
                            "m5_reduce_follower_error");
                    }
                }
                else if (here == 2)
                {
                    reduce_there(comm, 20, this_site_arg(2), generation_arg(g))
                        .get();
                }
                else
                {
                    try
                    {
                        reduce_there(comm, static_cast<int>(here * 10),
                            this_site_arg(here), generation_arg(g))
                            .get();
                    }
                    catch (std::exception const&)
                    {
                        HPX_TEST(true);
                    }
                }
                barrier(comm, this_site_arg(here), generation_arg(250 + i))
                    .get();
            }

            // Healthy follow-up generations across > slot_depth wraps proving
            // zero leaked slots on node 0 (including sibling follower 2).
            int const n_int = static_cast<int>(num_localities);
            int const expected_sum = n_int * (n_int + 1) / 2;
            for (std::uint64_t i = 0; i != 6; ++i)
            {
                std::uint64_t const base = 300 + i * 10;
                if (here == 0)
                {
                    auto gathered = gather_here(
                        comm, 100, this_site_arg(0), generation_arg(base))
                                        .get();
                    HPX_TEST_EQ(gathered.size(),
                        static_cast<std::size_t>(num_localities));
                    for (std::uint32_t s = 0; s != num_localities; ++s)
                    {
                        HPX_TEST_EQ(gathered[s], 100 + static_cast<int>(s));
                    }

                    int const reduced = reduce_here(comm, 1, std::plus<int>{},
                        this_site_arg(0), generation_arg(base + 1))
                                            .get();
                    HPX_TEST_EQ(reduced, expected_sum);
                }
                else
                {
                    gather_there(comm, 100 + static_cast<int>(here),
                        this_site_arg(here), generation_arg(base))
                        .get();
                    reduce_there(comm, static_cast<int>(here + 1),
                        this_site_arg(here), generation_arg(base + 1))
                        .get();
                }

                HPX_TEST_EQ(all_reduce(comm, static_cast<int>(here + 1),
                                std::plus<int>{}, this_site_arg(here),
                                generation_arg(base + 2))
                                .get(),
                    expected_sum);
            }
            barrier(comm, this_site_arg(here), generation_arg(400)).get();
        }
    }

    // m6: Direct adversarial unit tests on shm_slot helpers using an in-memory
    // buffer.
    void test_shm_slot_unit()
    {
        namespace det = hpx::collectives::detail;
        namespace eng = hpx::collectives::detail::engine;

        struct alignas(64) local_slot_storage
        {
            det::shm_slot_header header{};
            std::byte payload[64]{};
        };
        static_assert(offsetof(local_slot_storage, payload) ==
            sizeof(det::shm_slot_header));

        // 1. UTF-8 truncation at 3-byte (U+20AC = E2 82 AC) and 4-byte
        //    (U+1F680 = F0 9F 9A 80) character boundaries.
        {
            local_slot_storage storage{};
            det::shm_slot slot{storage.header, 5};
            std::string const euro_msg = "abc\xE2\x82\xAC";    // 6 bytes
            HPX_TEST(det::try_publish_error(
                slot, 1, eng::op_kind::all_reduce, euro_msg, 1));

            eng::msg_flags flags = eng::msg_flags::none;
            std::size_t bytes = 0;
            std::string err_text;
            bool copy_called = false;
            HPX_TEST(det::try_consume(
                slot, 1, eng::op_kind::all_reduce, flags, bytes,
                [&](std::byte const*, std::size_t) { copy_called = true; },
                &err_text));
            HPX_TEST(!copy_called);
            HPX_TEST(flags == eng::msg_flags::error);
            HPX_TEST_EQ(bytes, std::size_t{3});
            HPX_TEST_EQ(err_text, std::string("abc"));
            HPX_TEST_EQ(storage.header.published_gen.load(),
                det::shm_slot_header::free_state);

            // Cut right after 3-byte lead byte (slot_size = 4).
            det::shm_slot slot4{storage.header, 4};
            HPX_TEST(det::try_publish_error(
                slot4, 2, eng::op_kind::all_reduce, euro_msg, 1));
            err_text.clear();
            HPX_TEST(det::try_consume(
                slot4, 2, eng::op_kind::all_reduce, flags, bytes,
                [&](std::byte const*, std::size_t) {}, &err_text));
            HPX_TEST_EQ(bytes, std::size_t{3});
            HPX_TEST_EQ(err_text, std::string("abc"));

            // 4-byte UTF-8 truncation (slot_size = 5 cuts mid-sequence).
            std::string const rocket_msg = "ab\xF0\x9F\x9A\x80";    // 6 bytes
            HPX_TEST(det::try_publish_error(
                slot, 3, eng::op_kind::all_reduce, rocket_msg, 1));
            err_text.clear();
            HPX_TEST(det::try_consume(
                slot, 3, eng::op_kind::all_reduce, flags, bytes,
                [&](std::byte const*, std::size_t) {}, &err_text));
            HPX_TEST_EQ(bytes, std::size_t{2});
            HPX_TEST_EQ(err_text, std::string("ab"));

            // Exact 4-byte boundary preserved (slot_size = 6 on 7-byte string).
            det::shm_slot slot6{storage.header, 6};
            std::string const rocket_bang = "ab\xF0\x9F\x9A\x80!";
            HPX_TEST(det::try_publish_error(
                slot6, 4, eng::op_kind::all_reduce, rocket_bang, 1));
            err_text.clear();
            HPX_TEST(det::try_consume(
                slot6, 4, eng::op_kind::all_reduce, flags, bytes,
                [&](std::byte const*, std::size_t) {}, &err_text));
            HPX_TEST_EQ(bytes, std::size_t{6});
            HPX_TEST_EQ(err_text, rocket_msg);
        }

        // 2. Mismatched op_kind, invalid header payload_bytes, and invalid
        //    shm_decode payload size rejected cleanly.
        {
            local_slot_storage storage{};
            det::shm_slot slot{storage.header, 32};

            // Mismatched op_kind
            HPX_TEST(det::try_publish_value(
                slot, 10, eng::op_kind::broadcast, 77, 1));
            eng::msg_flags flags = eng::msg_flags::none;
            std::size_t bytes = 99;
            std::string err_text;
            bool copy_called = false;
            HPX_TEST(det::try_consume(
                slot, 10, eng::op_kind::all_reduce, flags, bytes,
                [&](std::byte const*, std::size_t) { copy_called = true; },
                &err_text));
            HPX_TEST(!copy_called);
            HPX_TEST(flags == eng::msg_flags::error);
            HPX_TEST_EQ(bytes, std::size_t{0});
            HPX_TEST(!err_text.empty());
            HPX_TEST_EQ(storage.header.published_gen.load(),
                det::shm_slot_header::free_state);

            // Corrupted payload_bytes > slot.slot_size
            HPX_TEST(det::try_publish_value(
                slot, 11, eng::op_kind::all_reduce, 88, 1));
            storage.header.payload_bytes = 64u;
            err_text.clear();
            copy_called = false;
            HPX_TEST(det::try_consume(
                slot, 11, eng::op_kind::all_reduce, flags, bytes,
                [&](std::byte const*, std::size_t) { copy_called = true; },
                &err_text));
            HPX_TEST(!copy_called);
            HPX_TEST(flags == eng::msg_flags::error);
            HPX_TEST_EQ(bytes, std::size_t{0});
            HPX_TEST(!err_text.empty());
            HPX_TEST_EQ(storage.header.published_gen.load(),
                det::shm_slot_header::free_state);

            // Invalid payload byte count passed to shm_decode<int>
            std::array<std::uint8_t, 3> const raw3 = {{1, 2, 3}};
            HPX_TEST(det::try_publish(slot, 12, eng::op_kind::all_reduce,
                eng::msg_flags::none, raw3.data(), raw3.size(), 1));
            bool bad_decode_caught = false;
            try
            {
                HPX_UNUSED(det::try_consume(slot, 12, eng::op_kind::all_reduce,
                    flags, bytes, [](std::byte const* data, std::size_t sz) {
                        HPX_UNUSED(det::shm_decode<int>(data, sz));
                    }));
            }
            catch (hpx::exception const& e)
            {
                HPX_TEST_EQ(e.get_error(), hpx::error::bad_parameter);
                bad_decode_caught = true;
            }
            HPX_TEST(bad_decode_caught);
            HPX_TEST_EQ(storage.header.published_gen.load(),
                det::shm_slot_header::free_state);
        }

        // 3 & 5. Throwing decode callback reclaims the slot, and a subsequent
        //        generation publishes and consumes cleanly.
        {
            local_slot_storage storage{};
            det::shm_slot slot{storage.header, 32};

            HPX_TEST(det::try_publish_value(
                slot, 20, eng::op_kind::all_reduce, 123, 1));
            eng::msg_flags flags = eng::msg_flags::none;
            std::size_t bytes = 0;
            bool caught = false;
            try
            {
                HPX_UNUSED(det::try_consume(slot, 20, eng::op_kind::all_reduce,
                    flags, bytes, [](std::byte const*, std::size_t) {
                        throw std::runtime_error("decode_callback_boom");
                    }));
            }
            catch (std::runtime_error const& e)
            {
                HPX_TEST_EQ(
                    std::string(e.what()), std::string("decode_callback_boom"));
                caught = true;
            }
            HPX_TEST(caught);
            HPX_TEST(!det::is_published(slot, 20));
            HPX_TEST_EQ(storage.header.published_gen.load(),
                det::shm_slot_header::free_state);

            // Reuse same slot for gen 21 after exceptional completion.
            HPX_TEST(det::try_publish_value(
                slot, 21, eng::op_kind::all_reduce, 999, 1));
            int decoded = 0;
            HPX_TEST(det::try_consume(slot, 21, eng::op_kind::all_reduce, flags,
                bytes, [&](std::byte const* data, std::size_t sz) {
                    decoded = det::shm_decode<int>(data, sz);
                }));
            HPX_TEST_EQ(decoded, 999);
            HPX_TEST_EQ(storage.header.published_gen.load(),
                det::shm_slot_header::free_state);
        }

        // 4. Exact multi-reader reclamation (expected_readers == 3).
        {
            local_slot_storage storage{};
            det::shm_slot slot{storage.header, 32};

            HPX_TEST(det::try_publish_value(
                slot, 30, eng::op_kind::broadcast, 456, 3));
            eng::msg_flags flags = eng::msg_flags::none;
            std::size_t bytes = 0;

            for (int reader = 1; reader <= 2; ++reader)
            {
                int val = 0;
                HPX_TEST(det::try_consume(slot, 30, eng::op_kind::broadcast,
                    flags, bytes, [&](std::byte const* data, std::size_t sz) {
                        val = det::shm_decode<int>(data, sz);
                    }));
                HPX_TEST_EQ(val, 456);
                HPX_TEST(det::is_published(slot, 30));
                HPX_TEST(!det::try_publish_value(
                    slot, 31, eng::op_kind::broadcast, 789, 1));
            }

            // Third reader triggers final reclamation.
            int val = 0;
            HPX_TEST(det::try_consume(slot, 30, eng::op_kind::broadcast, flags,
                bytes, [&](std::byte const* data, std::size_t sz) {
                    val = det::shm_decode<int>(data, sz);
                }));
            HPX_TEST_EQ(val, 456);
            HPX_TEST(!det::is_published(slot, 30));
            HPX_TEST_EQ(storage.header.published_gen.load(),
                det::shm_slot_header::free_state);

            // Subsequent generation now claims and reads cleanly.
            HPX_TEST(det::try_publish_value(
                slot, 31, eng::op_kind::broadcast, 789, 1));
            int reused = 0;
            HPX_TEST(det::try_consume(slot, 31, eng::op_kind::broadcast, flags,
                bytes, [&](std::byte const* data, std::size_t sz) {
                    reused = det::shm_decode<int>(data, sz);
                }));
            HPX_TEST_EQ(reused, 789);
        }
    }

    // Test 2d: Mixed shared_memory agreement (rank 0 disables SHM, others
    // enable it -> all localities agree has_shm() == false and succeed via
    // mailbox).
    void test_mixed_shm_agreement(
        std::uint32_t const num_localities, std::uint32_t const here)
    {
        hpx::set_config_entry(
            "hpx.lcos.collectives.shared_memory", here == 0 ? "0" : "1");
        hpx::set_config_entry(
            "hpx.lcos.collectives.shared_memory_group", "mixed_agreement");

        {
            auto comm = create_communicator(hpx::launch::sync,
                "/test/engine_shm/mixed_agreement/",
                num_sites_arg(num_localities), this_site_arg(here),
                generation_arg(), root_site_arg(0));
            auto const eng = ready_engine(comm);
            HPX_TEST(!eng->has_shm());

            run_all_10_collectives(comm, num_localities, here, 0, true, true);
        }

        // Restore INI entries to defaults for clean shutdown.
        hpx::set_config_entry("hpx.lcos.collectives.shared_memory", "1");
        hpx::set_config_entry("hpx.lcos.collectives.shared_memory_group", "");
    }
}    // namespace

int hpx_main()
{
    std::uint32_t const here = hpx::get_locality_id();
    std::uint32_t const num_localities =
        hpx::get_num_localities(hpx::launch::sync);

    if (here == 0)
    {
        test_shm_slot_unit();
    }

    if (num_localities >= 2)
    {
        test_same_node_shm(num_localities, here);
        test_duplicate_shm_generation(num_localities, here);

        if (num_localities >= 4)
        {
            test_simulated_two_nodes(num_localities, here);
            test_simulated_uneven_singleton_nodes(num_localities, here);
            test_simulated_noncontiguous_nodes(num_localities, here);
            test_repeated_failing_shm_generations(num_localities, here);
        }

        test_mixed_shm_agreement(num_localities, here);
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {"hpx.lcos.collectives.engine!=direct",
        "hpx.lcos.collectives.shared_memory!=1",
        "hpx.lcos.collectives.shared_memory_slot_size!=128",
        "hpx.lcos.collectives.shared_memory_slot_depth!=4",
        "hpx.run_hpx_main!=1"};

    hpx::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}

#endif    // HPX_COLLECTIVES_HAVE_SHARED_MEMORY
#endif    // !HPX_COMPUTE_DEVICE_CODE
