
//  Copyright (c) 2011-2013 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#if !defined(JACOBI_SMP_NO_HPX)
#include <hpx/init.hpp>
#endif

#include <hpx/program_options.hpp>

#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

using hpx::program_options::options_description;
using hpx::program_options::parse_command_line;
using hpx::program_options::store;
using hpx::program_options::value;
using hpx::program_options::variables_map;

#include "jacobi_nonuniform.hpp"

namespace jacobi_smp {

    void jacobi_kernel_nonuniform(crs_matrix<double> const& A,
        std::vector<double>& dst, std::vector<double> const& src,
        std::vector<double> const& b, std::size_t row)
    {
        double result = b[row];
        double div = 1.0;
        std::size_t const begin = A.row_begin(row);
        std::size_t const end = A.row_end(row);

        for (std::size_t j = begin; j < end; ++j)
        {
            if (row == j)
                div = div / A.values[j];
            else
                result -= A.values[j] * src[A.indices[j]];
        }
        dst[row] = result * div;
    }
}    // namespace jacobi_smp

void init(
    jacobi_smp::crs_matrix<double>& M, std::size_t dim, std::size_t non_zeros)
{
    M.values.reserve(non_zeros);
    M.indices.reserve(non_zeros);
    M.rows.reserve(dim + 1);
    M.rows.push_back(0);
}

void add_entry(jacobi_smp::crs_matrix<double>& M, std::size_t& row,
    std::size_t& n, std::size_t j, std::size_t i, double v)
{
    M.values.push_back(v);
    M.indices.push_back(j);
    ++n;
    if (i != row)
    {
        row = i;
        M.rows.push_back(M.rows.back() + n);
        n = 0;
    }
}

namespace jacobi_smp {

    // unlike stream extraction, std::strtod also reads inf and nan
    bool read_double(std::istream& file, double& value)
    {
        std::string token;
        if (!(file >> token))
            return false;

        char* end = nullptr;
        value = std::strtod(token.c_str(), &end);
        return end == token.c_str() + token.size();
    }

    // read the next value, skipping white space and '%' comment lines
    template <typename T>
    bool read_value(std::istream& file, T& value)
    {
        while (file >> std::ws && file.peek() == '%')
        {
            // a comment ends at '\n' or '\r', as it did with Boost.Spirit
            while (file.good() && file.peek() != '\n' && file.peek() != '\r')
                file.ignore();
        }

        if constexpr (std::is_same_v<T, double>)
            return read_double(file, value);
        else
            return static_cast<bool>(file >> value);
    }

    void read_matrix(std::istream& file, crs_matrix<double>& A,
        std::size_t& dim, std::size_t& non_zero_entries)
    {
        std::size_t current_row = 0;
        std::size_t non_zero_row = 0;

        // header: rows, columns, number of non zero entries
        int rows = 0, columns = 0, non_zeros = 0;
        if (!read_value(file, rows))
            return;
        dim = rows;

        if (!read_value(file, columns) || !read_value(file, non_zeros))
            return;
        non_zero_entries = non_zeros;

        init(A, dim, non_zero_entries);

        // entries: column, row, value
        int j = 0, i = 0;
        double v = 0.0;
        while (
            read_value(file, j) && read_value(file, i) && read_value(file, v))
        {
            add_entry(A, current_row, non_zero_row, j, i, v);
        }
    }

    void read_vector(std::istream& file, std::vector<double>& b)
    {
        for (double v = 0.0; read_double(file, v); /**/)
        {
            b.push_back(v);
        }
    }
}    // namespace jacobi_smp

int hpx_main(variables_map& vm)
{
    {
        std::size_t iterations = vm["iterations"].as<std::size_t>();
        std::size_t block_size = vm["block-size"].as<std::size_t>();
        std::string matrix = vm["matrix"].as<std::string>();
        std::string mode = vm["mode"].as<std::string>();

        jacobi_smp::crs_matrix<double> A;
        std::vector<double> x;
        std::vector<double> b;

        {
            std::ifstream file(matrix.c_str());
            std::size_t dim = 0;
            std::size_t non_zero_entries = 0;

            jacobi_smp::read_matrix(file, A, dim, non_zero_entries);

            if (dim == 0)
            {
                std::cerr << "Parsed zero non zero values in matrix file "
                          << matrix << "\n";
#if !defined(JACOBI_SMP_NO_HPX)
                hpx::local::finalize();
#endif
                return 1;
            }

            std::cout << "A: " << dim << "x" << dim
                      << " number of non zeros: " << non_zero_entries << "\n";
        }
        if (vm.count("vector"))
        {
            std::string vector = vm["vector"].as<std::string>();
            std::ifstream file(vector.c_str());
            jacobi_smp::read_vector(file, b);
        }
        else
        {
            b = std::vector<double>(A.rows.size() - 1, 1.0);
        }
        std::cout << "b: " << b.size() << "\n";

        if (mode == "solve")
        {
            jacobi_smp::jacobi(A, b, iterations, block_size);
        }
        else if (mode == "statistics")
        {
            std::size_t min_per_row = (std::numeric_limits<std::size_t>::max)();
            std::size_t max_per_row = 0;
            double mean_per_row = 0.0;
            for (std::size_t r = 0; r < b.size(); ++r)
            {
                std::size_t const begin = A.row_begin(r);
                std::size_t const end = A.row_end(r);
                std::size_t n_row = end - begin;
                mean_per_row += double(n_row);
                if (n_row > max_per_row)
                {
                    max_per_row = n_row;
                }
                if (n_row < min_per_row)
                {
                    min_per_row = n_row;
                }
            }
            std::cout << "Matrix has " << A.values.size()
                      << " non zero entries\n";
            std::cout << "order: " << b.size() << "x" << b.size() << "\n";
            std::cout << "Entries per row:\n";
            std::cout << "\tmax " << max_per_row << "\n";
            std::cout << "\tmin " << min_per_row << "\n";
            std::cout << "\tmean " << mean_per_row / double(b.size()) << "\n";
            std::cout << "Density is: "
                      << double(A.values.size()) / double(b.size() * b.size())
                      << "\n";
        }
        else
        {
            std::cout << "Unknown mode " << mode << "\n";
#if !defined(JACOBI_SMP_NO_HPX)
            hpx::local::finalize();
#endif
            return 1;
        }
    }

#if defined(JACOBI_SMP_NO_HPX)
    return 0;
#else
    return hpx::local::finalize();
#endif
}

#if defined(JACOBI_SMP_NO_HPX)
#define HPX_APPLICATION_STRING "jacobi_omp_nonuniform_[static,dynamic]"
#endif

int main(int argc, char** argv)
{
    options_description desc_cmd("usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_cmd.add_options()
        ("iterations", value<std::size_t>()->default_value(1000),
         "Number of iterations")
        ("block-size", value<std::size_t>()->default_value(256),
         "Block size of the different chunks to calculate in parallel")
        ("matrix", value<std::string>(),
         "Filename of the input matrix (Matrix Market format)")
        ("vector", value<std::string>(), "Filename of the right hand side vector")
        ("mode", value<std::string>()->default_value("solve"),
        "Mode of the program, can be solve or statistics (default: solve)");
    // clang-format on

#if defined(JACOBI_SMP_NO_HPX)
    variables_map vm;
    desc_cmd.add_options()("help", "This help message");
    store(parse_command_line(argc, argv, desc_cmd), vm);
    if (vm.count("help"))
    {
        std::cout << desc_cmd;
        return 1;
    }
    return hpx_main(vm);
#else
    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_cmd;

    return hpx::local::init(hpx_main, argc, argv, init_args);
#endif
}
