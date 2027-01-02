//  Copyright (c) 2026 Arpit Khandelwal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#import <UIKit/UIKit.h>

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::string run_hpx_benchmark()
{
    std::string result_text;

    auto hpx_main = [&](int, char**) -> int {
        auto start = std::chrono::steady_clock::now();

        // 1. Run hpx::async
        auto f = hpx::async([]() { return 42; });
        int async_val = f.get();

        // 2. Run hpx::for_each in parallel
        constexpr std::size_t n = 100000;
        std::vector<int> data(n);
        std::iota(data.begin(), data.end(), 1);

        std::atomic<std::int64_t> sum{0};
        hpx::for_each(hpx::execution::par, data.begin(), data.end(),
            [&sum](int x) { sum.fetch_add(x, std::memory_order_relaxed); });

        auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - start)
                              .count();

        std::ostringstream oss;
        oss << "HPX on iOS Simulator (arm64)\n\n"
            << "OS threads: " << hpx::get_os_thread_count() << "\n"
            << "hpx::async() -> " << async_val << "\n"
            << "hpx::for_each(par, 1..100000) sum -> " << sum.load() << "\n"
            << "Elapsed: " << elapsed_us << " us\n\n"
            << "Status: SUCCESS";
        result_text = oss.str();
        return hpx::local::finalize();
    };

    int argc = 1;
    char app_name[] = "HPXiOSDemo";
    char* argv[] = {app_name, nullptr};
    int const rc = hpx::local::init(hpx_main, argc, argv);
    if (rc != 0)
    {
        return "Status: FAILED (hpx::local::init returned " + std::to_string(rc) + ")";
    }
    return result_text;
}

}    // namespace

@interface SceneDelegate : UIResponder <UIWindowSceneDelegate>
@property (strong, nonatomic) UIWindow* window;
@end

@implementation SceneDelegate

- (void)scene:(UIScene*)scene
    willConnectToSession:(UISceneSession*)session
                 options:(UISceneConnectionOptions*)connectionOptions
{
    UIWindowScene* windowScene = (UIWindowScene*) scene;
    self.window = [[UIWindow alloc] initWithWindowScene:windowScene];
    UIViewController* vc = [[UIViewController alloc] init];
    vc.view.backgroundColor = [UIColor systemBackgroundColor];

    UILabel* label = [[UILabel alloc] initWithFrame:CGRectInset(vc.view.bounds, 24, 60)];
    label.numberOfLines = 0;
    label.font = [UIFont monospacedSystemFontOfSize:15 weight:UIFontWeightMedium];
    label.textAlignment = NSTextAlignmentLeft;
    label.text = @"Running HPX on iOS Simulator...";
    [vc.view addSubview:label];

    self.window.rootViewController = vc;
    [self.window makeKeyAndVisible];

    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        std::string output = run_hpx_benchmark();
        NSString* nsOutput = [NSString stringWithUTF8String:output.c_str()];
        dispatch_async(dispatch_get_main_queue(), ^{
            label.text = nsOutput;
        });
    });
}

@end

@interface AppDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation AppDelegate

- (UISceneConfiguration*)application:(UIApplication*)application
    configurationForConnectingSceneSession:(UISceneSession*)connectingSceneSession
                                   options:(UISceneConnectionOptions*)options
{
    return [[UISceneConfiguration alloc] initWithName:@"Default Configuration"
                                          sessionRole:connectingSceneSession.role];
}

@end

int main(int argc, char* argv[])
{
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass([AppDelegate class]));
    }
}
