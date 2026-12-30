// Run in an empty temporary directory. No SDL device is needed.
#include "lb_frame_trace.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

int main() {
    namespace fs = std::filesystem;
    using namespace lb_trace;
    int calls = 0;
    for (auto flag : {"0", "10", ""}) {
        setenv("LB_FRAME_TRACE", flag, 1);
        frames.start();
        assert(!frames.enabled());
        present("main", [&] { ++calls; });
        frames.finish();
    }
    assert(calls == 3 && fs::is_empty("."));

    setenv("LB_FRAME_TRACE", "1", 1);
    frames.start(1001);
    auto write = [] {
        for (int n = 0; n < 500; ++n) frames.record("rows", n);
    };
    std::thread worker(write);
    write();
    worker.join();
    present("extra", [&] { ++calls; });
    present("main", [&] { ++calls; });
    assert(calls == 5 && fs::is_empty("."));
    frames.finish();
    assert(!frames.enabled());
    auto file = fs::directory_iterator(".");
    const auto path = file->path();
    assert(++file == fs::directory_iterator{});
    assert(path.extension() == ".csv");
    assert((fs::status(path).permissions() & (fs::perms::group_all | fs::perms::others_all)) ==
           fs::perms::none);
    std::ifstream input(path);
    std::string line;
    std::getline(input, line);
    assert(line == "time_us,event,a,b,c");
    int counts[500]{};
    for (int i = 0; i < 1000; ++i) {
        std::getline(input, line);
        int index = -1;
        assert(std::sscanf(line.c_str(), "%*d,rows,%d", &index) == 1);
        assert(index >= 0 && index < 500);
        ++counts[index];
    }
    for (int count : counts) assert(count == 2);
    std::getline(input, line);
    assert(line.find(",extra,") != std::string::npos);
    std::getline(input, line);
    assert(line.ends_with(",end,1001,1,0"));
    assert(!std::getline(input, line));
}
