#include <KMhsmodem/KMhsmodem.hpp>

#include <exception>
#include <iostream>

int main(int argc, char** argv)
{
    kmhsmodem::HsmodemInterface modem;
    try {
        if (argc == 2) {
            const auto guiPort = static_cast<std::uint16_t>(std::stoi(argv[1]));
            const auto port = modem.startUdpControl(guiPort, 0);
            std::cout << port << std::endl;
        } else {
            modem.startUdpControl();
            std::cout << "READY" << std::endl;
        }
        std::cin.get();
        modem.stop();
        return modem.isRunning() ? 1 : 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
