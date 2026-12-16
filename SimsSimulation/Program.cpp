#include <exception>
#include <iostream>
#include <string>
#include <vector>

#include "SimsSimulation/ServingEntry.hpp"

int main(int argc, char** argv) {
    try {
        return SimsSimulation::ServingEntry::Run(std::vector<std::string>(argv + 1, argv + argc));
    } catch (const std::exception& error) {
        std::cerr << "Unhandled exception: " << error.what() << '\n';
        return 1;
    }
}
