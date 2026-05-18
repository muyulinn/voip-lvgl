#include "ui/app.hpp"
#include <iostream>
#include <string>
#include <cstdlib>
#include <SDL2/SDL.h>
#include <lvgl.h>
#ifndef IPCALL_VERSION
#define IPCALL_VERSION "dev"
#endif

static void printVersion() {
    std::cout << "ipcall_ui " << IPCALL_VERSION << "\n"
              << "pjsip     " << PJ_VERSION << "\n"
              << "sdl2      " << SDL_MAJOR_VERSION << "." << SDL_MINOR_VERSION
                              << "." << SDL_PATCHLEVEL << "\n"
              << "lvgl      " << LVGL_VERSION_MAJOR << "." << LVGL_VERSION_MINOR
                              << "." << LVGL_VERSION_PATCH << "\n";
}

static void printUsage(const char* prog) {
    std::cout <<
        "Usage: " << prog << " [options]\n"
        "  --user NAME   local SIP username  (default: user)\n"
        "  --host IP     local host/IP        (default: 127.0.0.1)\n"
        "  --port N      local SIP UDP port   (default: 5060)\n";
}

int main(int argc, char* argv[]) {
    std::string user = "user";
    std::string host = "127.0.0.1";
    int         port = 5060;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if ((a == "--user" || a == "-u") && i + 1 < argc) user = argv[++i];
        else if ((a == "--host" || a == "-H") && i + 1 < argc) host = argv[++i];
        else if ((a == "--port" || a == "-p") && i + 1 < argc) port = std::atoi(argv[++i]);
        else if (a == "--version" || a == "-v") { printVersion(); return 0; }
        else if (a == "--help" || a == "-h") { printUsage(argv[0]); return 0; }
    }

    std::string idUri = "sip:" + user + "@" + host;
    std::cout << "=== ipcall_ui — LVGL + SDL2 ===\n";
    printVersion();
    std::cout << "Local: " << idUri << ":" << port << "\n";

    App app(idUri, port);
    app.run();
    return 0;
}
