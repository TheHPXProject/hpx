//  extra_whitespace_check implementation  ----------------------------------//

//  Copyright (c) 2015 Brandon Cordes
//  Based on the apple_macro_check checker by Marshall Clow
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0.
//  (See accompanying file LICENSE_1_0.txt or copy at
//  http://www.boost.org/LICENSE_1_0.txt)

#include "endline_whitespace_check.hpp"
#include <functional>
#include <iostream>
#include <string>
#include "boost/regex.hpp"
#include "function_hyper.hpp"
#include "text_tools.hpp"

using namespace std;
namespace fs = std::filesystem;

namespace boost { namespace inspect {
    whitespace_check::whitespace_check()
      : m_files_with_errors(0)

    {
        register_signature(".c");
        register_signature(".cpp");
        register_signature(".cu");
        register_signature(".css");
        register_signature(".cxx");
        register_signature(".h");
        register_signature(".hpp");
        register_signature(".hxx");
        register_signature(".inc");
        register_signature(".ipp");
        register_signature(".txt");
        register_signature(".ixx");
        register_signature(".cppm");
    }

    void whitespace_check::inspect(const string& library_name,
        const path& full_path,     // ex: c:/foo/boost/filesystem/path.hpp
        const string& contents)    // contents of file to be inspected
    {
        if (contents.find("hpxinspect:"
                          "endlinewhitespace") != string::npos)
            return;

        string whitespace(" \t\f\v\r\n"), total, linenum;
        long errors = 0, currline = 0;
        size_t p = 0, extend = 0;
        vector<string> someline, lineorder;

        someline = split_lines(contents);
        while (p < someline.size())
        {
            currline++;
            size_t rend = someline[p].find_last_of("\r");
            size_t found = someline[p].find_last_not_of(whitespace);
            if (rend != string::npos)
            {
                extend = 2;
            }
            else
            {
                extend = 1;
            }
            size_t size = someline[p].size();
            if (found < size - extend ||
                (found == someline[p].npos && size > 1))
            {
                errors++;
                linenum = to_string(currline);
                lineorder.push_back(linenum);
            }
            p++;
        }
        p = 0;
        while (p < lineorder.size())
        {
            total += linelink(full_path, lineorder[p]);
            //linelink is located in function_hyper.hpp
            if (p < lineorder.size() - 1)
            {
                total += ", ";
            }
            p++;
        }
        if (errors > 0)
        {
            string errored = "*Endline Whitespace*: " + total;
            error(library_name, full_path, errored);
            ++m_files_with_errors;
        }
    }
}}    // namespace boost::inspect
