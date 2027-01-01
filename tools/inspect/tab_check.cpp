//  tab_check implementation  ------------------------------------------------//

//  Copyright Beman Dawes 2002.
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0.
//  (See accompanying file LICENSE_1_0.txt or copy at
//  http://www.boost.org/LICENSE_1_0.txt)

#include "tab_check.hpp"
#include <string>
#include "function_hyper.hpp"
#include "text_tools.hpp"

namespace boost { namespace inspect {
    tab_check::tab_check()
      : m_files_with_errors(0)
    {
        register_signature(".c");
        register_signature(".cpp");
        register_signature(".cu");
        register_signature(".cxx");
        register_signature(".h");
        register_signature(".hpp");
        register_signature(".hxx");
        register_signature(".ipp");
        register_signature("Jamfile");
        register_signature(".py");
        register_signature(".ixx");
        register_signature(".cppm");
    }

    void tab_check::inspect(const string& library_name,
        const path& full_path,     // example: c:/foo/boost/filesystem/path.hpp
        const string& contents)    // contents of file to be inspected
    {
        if (contents.find("hpxinspect:"
                          "notab") != string::npos)
            return;
        string total, linenum;
        long errors = 0, currline = 0;
        size_t p = 0;
        std::vector<std::string> someline, lineorder;

        someline = split_lines(contents);
        while (p < someline.size())
        {
            currline++;
            if (someline[p].find('\t') != string::npos)
            {
                errors++;
                linenum = std::to_string(currline);
                lineorder.push_back(linenum);
            }
            p++;
        }
        p = 0;
        while (p < lineorder.size())
        {
            total += linelink(full_path,
                lineorder[p]);    //linelink is located in function_hyper.hpp
            if (p < lineorder.size() - 1)
            {
                total += ", ";
            }
            p++;
        }
        if (errors > 0)
        {
            string errored = name() + total;
            error(library_name, full_path, errored);
            ++m_files_with_errors;
        }
    }
}}    // namespace boost::inspect
