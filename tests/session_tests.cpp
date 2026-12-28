#include "ipc/session.hpp"
#include <iostream>
#include <string_view>

// Reuse this executable as an intentionally short-lived child. Neither a GPU
// nor a copy of the game is needed to exercise the actual Windows wait set.
int wmain(int argc, wchar_t** argv) {
    if (argc == 6 && std::wstring_view(argv[1]) == L"fixture")
        return 17;
    ipc::Session session;
    try {
        session.run(std::filesystem::absolute(argv[0]), nullptr, [](const wire::Packet&, uint32_t*) {
            throw std::logic_error("unexpected frame from dead child");
        });
    } catch (const std::runtime_error& e) {
        if (std::string_view(e.what()) == "host exited before reply") {
            std::cout << "Child exit interrupted the pending request\n";
            return 0;
        }
        std::cerr << e.what() << '\n';
    }
    return 1;
}
