//  Copyright (c) 2023 Dimitra Karatza
//  Copyright (c) 2026 Divyanshi Talreja

//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This example is meant for inclusion in the documentation.

//[task_group_docs

#include <hpx/experimental/task_group.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/execution.hpp>

#include <iostream>
#include <utility>

void task1()
{
    std::cout << "Task 1 executed." << std::endl;
}

void task2()
{
    std::cout << "Task 2 executed." << std::endl;
}

int hpx_main()
{
    hpx::experimental::task_group tg;

    tg.run(task1);
    tg.run(task2);

    tg.wait();

    std::cout << "All tasks finished!" << std::endl;

    // A task group can also be joined through a sender pipeline.
    tg.run(task1);
    auto done = tg.wait_sender() | hpx::execution::experimental::then([] {
        std::cout << "Sender completion!" << std::endl;
    });
    hpx::execution::experimental::sync_wait(std::move(done));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    return hpx::local::init(hpx_main, argc, argv);
}

//]
