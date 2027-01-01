// SPDX-License-Identifier: GPL-3.0-or-later
// usage: addon_library_test FIXTURES [addons.txt PROGRAM_ID]   (the long form lists what a real manifest yields)
#include "addon_library.h"
#include <iostream>
#include <random>
int main(int argc, char** argv) {
    try {
        namespace fs = std::filesystem;
        if (argc < 2) throw std::runtime_error("fixture directory required");
        if (argc == 4) {
            nx::AddOnLibrary real(std::stoull(argv[3], nullptr, 16), argv[2]);
            for (auto& p : real.problems()) std::cout << "problem " << p << '\n';
            for (auto& [i, e] : real.entries()) {
                std::cout << "index " << i << " count " << real.count() << " mount cache "
                          << e.data->image()->mount_cache_size() << '\n';
                for (auto& [name, f] : e.data->image()->entries())
                    if (!f.directory) std::cout << "  " << name << ' ' << f.size << '\n';
            }
            return 0;
        }
        constexpr uint64_t program = 0x0100ABCD00002000ull;  // authored, not a real title
        unsigned checks = 0;
        auto check = [&](bool ok) {
            ++checks;
            if (!ok) throw std::runtime_error("assertion " + std::to_string(checks));
        };
        const auto dir = fs::temp_directory_path() / ("addon-library-" + std::to_string(std::random_device{}()));
        fs::create_directories(dir);
        fs::copy_file(fs::path(argv[1]) / "valid.bin", dir / "a.romfs");
        const std::string size = std::to_string(fs::file_size(dir / "a.romfs"));
        const std::string good = "9ac056b20af5fb961ccf89de921573d4b4b87e0c7a4640f98fcc2fcc6436e3fc", bad(64, '0');
        auto load = [&](const std::string& text) {
            std::ofstream(dir / "addons.txt", std::ios::binary) << text;
            return nx::AddOnLibrary(program, dir / "addons.txt");
        };
        auto none = [&](const nx::AddOnLibrary& l) {
            check(l.count() == 0 && l.list(0, 16).empty() && !l.find(1) && l.entries().empty());
        };
        const std::string head = "mk8-addons 1\n", first = "0100abcd00003001 65536 ";
        const std::string tail = " 65536 " + size + ' ' + good + " a.romfs\n";
        none(nx::AddOnLibrary());
        none(nx::AddOnLibrary(program, dir / "absent.txt"));
        none(load("other 1\n0100abcd00003001" + tail));
        none(load(head));
        none(load(head + first + size + ' ' + bad + " a.romfs\n"));      // altered data
        none(load(head + first + "1 " + good + " a.romfs\n"));           // wrong size
        none(load(head + first + size + ' ' + good + " gone.romfs\n"));  // missing data
        none(load(head + first + size + ' ' + good + " sub/a.romfs\n"));
        none(load(head + first + "\n"));
        none(load(head + "0100abcd00005001" + tail));  // another program's content
        none(load(head + "0100abcd00003000" + tail));  // the base id itself
        none(load(head + "0100abcd00002000" + tail));  // the program itself
        {
            const auto l = load(head + "0100abcd00003003" + tail + "0100abcd00003001" + tail + "0100abcd00003001" + tail);
            check(l.problems().size() == 1 && l.count() == 2 && l.base_id() == program + 0x1000);
            check(l.list(0, 16) == std::vector<uint32_t>{1, 3} && l.list(1, 16) == std::vector<uint32_t>{3});
            check(l.list(0, 1) == std::vector<uint32_t>{1} && l.list(2, 16).empty() && l.list(-1, 16).empty());
            check(l.list(0, 0).empty() && l.find(1) && l.find(3) && !l.find(2) && !l.find(0) && !l.find(-1));
            check(l.find(1)->version == 65536 && l.find(1)->data->image()->entries().size() == 4);
        }
        fs::remove_all(dir);
        std::cout << "add-on library checks=" << checks << " PASS\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
