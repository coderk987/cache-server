#include <exception>
#include <iostream>
#include <string>
#include "models/Server.hpp"
#include "models/Store.hpp"

int main() {
    try {
        Store db;
        try {
            Server server("4567", 10, &db);
            server.eventLoop();
        } catch (const char* error) {
            std::cerr << "Server setup failed: " << error << '\n';
            return 1;
        } catch (const std::exception& error) {
            std::cerr << "Server setup failed: " << error.what() << '\n';
            return 1;
        } catch (...) {
            std::cerr << "Server setup failed: unknown error\n";
            return 1;
        }
    } catch (const std::string& error) {
        std::cerr << "Store setup failed: " << error << '\n';
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "Store setup failed: " << error.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << "Store setup failed: unknown error\n";
        return 1;
    }

    return 0;
}
