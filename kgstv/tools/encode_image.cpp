#include "transmitter.hpp"

#include <iostream>
#include <stdexcept>

int main(int argc, char* argv[])
{
    if (argc < 4 || argc > 6) {
        std::cerr << "Usage: kmkgstv-encode IMAGE OUTPUT.wav CALLSIGN [msk|4fsk [norm|conv]]\n";
        return 1;
    }
    try {
        const std::string_view modulation = argc >= 5 ? argv[4] : "msk";
        const std::string_view coding = argc == 6 ? argv[5] : "norm";
        if (modulation != "msk" && modulation != "4fsk") {
            throw std::runtime_error("Modulation must be msk or 4fsk");
        }
        if (coding != "norm" && coding != "conv") {
            throw std::runtime_error("Coding must be norm or conv");
        }
        const auto mode = modulation == "msk" ? kmkgstv::Mode::msk : kmkgstv::Mode::fsk4;
        const std::filesystem::path input(argv[1]), output(argv[2]);
        std::error_code error;
        if (std::filesystem::equivalent(input, output, error)) {
            throw std::runtime_error("Image input and WAV output must be different files");
        }
        kmkgstv::detail::writeImageWav(kmkgstv::detail::loadTxImage(input), argv[3], output,
                                      mode, coding == "conv");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
