//  character_length_check implementation  ----------------------------------//

//  Copyright (c) 2015 Brandon Cordes
//  Based on the apple_macro_check checker by Marshall Clow
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0.
//  (See accompanying file LICENSE_1_0.txt or copy at
//  http://www.boost.org/LICENSE_1_0.txt)

#include "length_check.hpp"
#include "function_hyper.hpp"
#include "text_tools.hpp"

#include <boost/regex.hpp>

#include <cstddef>
#include <functional>
#include <iostream>
#include <string>

using namespace std;
namespace fs = std::filesystem;

namespace boost { namespace inspect {
    length_check::length_check(std::size_t setting)
      : m_files_with_errors(0)
      , limit(setting)
    {
        register_signature(".c");
        register_signature(".cpp");
        register_signature(".css");
        register_signature(".cu");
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

    struct pattern
    {
        boost::regex rx_;
        int pos_;
    };

    // lines to ignore
    static pattern const patterns[] = {
        {boost::regex("\\s*#\\s*error"), 0},      // #error
        {boost::regex("\\s*#\\s*include"), 0},    // #include
        {boost::regex("https?://"), -1},          // urls
        {boost::regex("///"), -1}                 // doc-strings
    };

    void length_check::inspect(const string& library_name,
        const path& full_path,     // ex: c:/foo/boost/filesystem/path.hpp
        const string& contents)    // contents of file to be inspected
    {
        if (contents.find("hpxinspect:"
                          "linelength") != string::npos)
            return;

        string pathname = full_path.string();
        if (pathname.find("CMakeLists.txt") != string::npos)
            return;

        // Temporary, until we are ready to format documentation files in
        // this limitation.
        if (library_name.find(".qbk") != string::npos)
            return;

        string total, linenum;
        long errors = 0, currline = 0;
        std::size_t p = 0;
        vector<string> someline, lineorder;

        someline = split_lines(contents);

        while (p < someline.size())
        {
            currline++;
            bool check_not = false;

            for (std::size_t i = 0; i != sizeof(patterns) / sizeof(patterns[0]);
                 ++i)
            {
                boost::smatch m;
                if (boost::regex_search(someline[p], m, patterns[i].rx_))
                {
                    // skip this line if either no position is specified
                    // or the pattern was found at the given position
                    if (patterns[i].pos_ == -1 ||
                        m.position() == patterns[i].pos_)
                        check_not = true;
                }
            }

            std::size_t size = someline[p].size();
            if (size > limit && !check_not)
            {
                errors++;
                linenum = to_string(currline);
                lineorder.push_back(linenum);
            }
            ++p;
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
            string errored = "*Line length limit*: " + total;
            error(library_name, full_path, errored);
            ++m_files_with_errors;
        }
    }
}}    // namespace boost::inspect
