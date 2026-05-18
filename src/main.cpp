#include "phone.hpp"
#include "ui/video/lvgl_vid_dev.h"
#include "tmp_path.hpp"
#ifndef IPCALL_VERSION
#define IPCALL_VERSION "dev"
#endif
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <cstdlib>
#include <atomic>
#include <thread>
#include <chrono>
#include <png.h>
#include <readline/readline.h>
#include <readline/history.h>

static void printVersion() {
    std::cout << "ipcall   " << IPCALL_VERSION << "\n"
              << "pjsip    " << PJ_VERSION << "\n"
              << "libpng   " << PNG_LIBPNG_VER_STRING << "\n"
              << "readline " << rl_library_version << "\n";
}

static void write_snapshot_png(const char* path, const uint8_t* bgra, int w, int h) {
    FILE* fp = fopen(path, "wb");
    if (!fp) return;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png) { fclose(fp); return; }
    png_infop info = png_create_info_struct(png);
    if (!info) { png_destroy_write_struct(&png, NULL); fclose(fp); return; }
    if (setjmp(png_jmpbuf(png))) { png_destroy_write_struct(&png, &info); fclose(fp); return; }
    png_init_io(png, fp);
    png_set_IHDR(png, info, (png_uint_32)w, (png_uint_32)h, 8,
                 PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    std::vector<uint8_t> row((size_t)w * 3);
    for (int y = 0; y < h; ++y) {
        const uint8_t* src = bgra + y * w * 4;
        for (int x = 0; x < w; ++x) {
            row[(size_t)x * 3 + 0] = src[x * 4 + 2]; /* R */
            row[(size_t)x * 3 + 1] = src[x * 4 + 1]; /* G */
            row[(size_t)x * 3 + 2] = src[x * 4 + 0]; /* B */
        }
        png_write_row(png, row.data());
    }
    png_write_end(png, NULL);
    png_destroy_write_struct(&png, &info);
    fclose(fp);
}

static void snapshot_loop(Phone& phone, int interval_sec, std::atomic<bool>& stop) {
    /* PJLIB requires every thread that calls pjlib functions to be registered. */
    pj_thread_desc td;
    pj_thread_t* self;
    pj_thread_register("ipcall-snap", td, &self);

    const std::string snapPath = ipcall_tmp_path("ipcall_snapshot.png");
    constexpr int MAX_PIXELS = 1920 * 1080;
    std::vector<uint8_t> buf((size_t)MAX_PIXELS * 4);
    while (!stop) {
        for (int i = 0; i < interval_sec * 10 && !stop; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (stop) break;
        if (!phone.isVideoActive()) continue;
        int w = 0, h = 0;
        if (lvgl_vid_dev_copy_frame(buf.data(), (int)buf.size(), &w, &h)) {
            write_snapshot_png(snapPath.c_str(), buf.data(), w, h);
            std::cout << "[snapshot] " << snapPath << " (" << w << "x" << h << ")\n";
        }
    }
}

static std::vector<std::string> tokenize(const std::string& s) {
    std::istringstream iss(s);
    std::vector<std::string> toks;
    std::string t;
    while (iss >> t) toks.push_back(t);
    return toks;
}

static void printHelp() {
    std::cout <<
        "\nCommands:\n"
        "  register <registrar> <user> <pass> [realm]  register to SIP PBX\n"
        "  unregister                                   de-register from PBX\n"
        "  call/c/dial/d <sip_uri> [video]  dial (audio by default; append 'video' for AV call)\n"
        "  answer/a [video]         answer pending incoming call\n"
        "  hangup/h                 hang up / reject\n"
        "  video add               add video to the active call\n"
        "  video remove            remove video from the active call\n"
        "  video accept/yes/y      accept remote video upgrade request\n"
        "  video reject/no/n       reject remote video upgrade request\n"
        "  video test [id]         preview local camera (Enter to stop)\n"
        "  volume                  show speaker/mic volume (0–100)\n"
        "  volume out <0-100>      set speaker volume\n"
        "  volume in  <0-100>      set mic volume\n"
        "  devices                 list audio/video devices (★ = in use)\n"
        "  status                  show current call state\n"
        "  help                    show this help\n"
        "  quit                    exit\n"
        "\nExamples:\n"
        "  register sip:192.168.1.1 1001 secret\n"
        "  register sip:pbx.example.com alice p@ss myrealm\n"
        "  call sip:bob@192.168.1.20:5060\n"
        "  call sip:bob@192.168.1.20 video\n"
        "  video add\n\n";
}

static void printUsage(const char* prog) {
    std::cout <<
        "Usage: " << prog << " [options]\n"
        "       " << prog << " devices\n"
        "\n"
        "Options:\n"
        "  --user NAME    local SIP username   (default: user)\n"
        "  --host IP      local host/IP         (default: 127.0.0.1)\n"
        "  --port N       local SIP UDP port    (default: 5060)\n"
        "  --null-audio           use null audio device (for testing/video-only)\n"
        "  --snapshot-interval N  save video snapshot to /tmp/ipcall_snapshot.png\n"
        "                         every N seconds (default: 5; 0 = off)\n"
        "  --help                 show this help\n"
        "\n"
        "Subcommands:\n"
        "  devices        list available audio/video devices and exit\n";
}

int main(int argc, char* argv[]) {
    std::string user = "user";
    std::string host = "127.0.0.1";
    int         port = 5060;

    // Handle "ipcall devices" subcommand: list devices without starting a SIP server.
    if (argc > 1 && (std::string(argv[1]) == "devices" || std::string(argv[1]) == "dev")) {
        Phone phone;
        try { phone.initLight(); } catch (pj::Error& e) {
            std::cerr << "Init error: " << e.info() << "\n"; return 1;
        }
        phone.listDevices();
        return 0;
    }

    bool nullAudio = false;
    int  snapshotInterval = 5;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if ((a == "--user" || a == "-u") && i + 1 < argc) user = argv[++i];
        else if ((a == "--host" || a == "-H") && i + 1 < argc) host = argv[++i];
        else if ((a == "--port" || a == "-p") && i + 1 < argc) port = std::atoi(argv[++i]);
        else if (a == "--null-audio") nullAudio = true;
        else if (a == "--snapshot-interval" && i + 1 < argc) snapshotInterval = std::atoi(argv[++i]);
        else if (a == "--version" || a == "-v") { printVersion(); return 0; }
        else if (a == "--help" || a == "-h") { printUsage(argv[0]); return 0; }
    }

    std::string idUri = "sip:" + user + "@" + host;

    std::cout << "=== ipcall — P2P SIP phone ===\n";
    printVersion();
    printHelp();

    Phone phone;
    try {
        phone.init(idUri, port, nullAudio);
    } catch (pj::Error& e) {
        std::cerr << "Init error: " << e.info() << "\n";
        return 1;
    }

    std::atomic<bool> snapStop{false};
    std::thread snapThread;
    if (snapshotInterval > 0) {
        std::cout << "[snapshot] interval=" << snapshotInterval
                  << "s  output=" << ipcall_tmp_path("ipcall_snapshot.png") << "\n";
        snapThread = std::thread(snapshot_loop, std::ref(phone),
                                 snapshotInterval, std::ref(snapStop));
    }

    char* rawLine;
    while ((rawLine = readline("> ")) != nullptr) {
        std::string line(rawLine);
        free(rawLine);

        auto toks = tokenize(line);
        if (toks.empty()) continue;

        if (!line.empty()) add_history(line.c_str());

        const std::string& cmd = toks[0];

        if (cmd == "quit" || cmd == "exit" || cmd == "q") {
            break;

        } else if (cmd == "help" || cmd == "?") {
            printHelp();

        } else if (cmd == "status" || cmd == "st") {
            std::cout << phone.status() << "\n";

        } else if (cmd == "call" || cmd == "c" || cmd == "dial" || cmd == "d") {
            if (toks.size() < 2) {
                std::cout << "Usage: call <sip_uri> [video]\n";
            } else {
                bool video = toks.size() >= 3 && toks[2] == "video";
                phone.call(toks[1], video);
            }

        } else if (cmd == "answer" || cmd == "a") {
            bool video = toks.size() >= 2 && toks[1] == "video";
            phone.answer(video);

        } else if (cmd == "hangup" || cmd == "h" || cmd == "bye" || cmd == "b") {
            phone.hangup();

        } else if (cmd == "register" || cmd == "reg") {
            if (toks.size() < 4) {
                std::cout << "Usage: register <sip:registrar> <user> <password> [realm]\n";
            } else {
                std::string realm = toks.size() >= 5 ? toks[4] : "*";
                phone.registerSip(toks[1], toks[2], toks[3], realm);
            }

        } else if (cmd == "unregister" || cmd == "unreg") {
            phone.unregisterSip();

        } else if (cmd == "devices" || cmd == "dev") {
            phone.listDevices();

        } else if (cmd == "volume" || cmd == "vol") {
            if (toks.size() == 1) {
                phone.printVolume();
            } else if (toks.size() >= 3 && (toks[1] == "out" || toks[1] == "in")) {
                try {
                    int lvl = std::stoi(toks[2]);
                    if (lvl < 0 || lvl > 100) {
                        std::cout << "Usage: volume out|in <0-100>\n";
                    } else {
                        phone.setVolume(toks[1] == "in", static_cast<unsigned>(lvl));
                    }
                } catch (...) {
                    std::cout << "Usage: volume out|in <0-100>\n";
                }
            } else {
                std::cout << "Usage: volume | volume out <0-100> | volume in <0-100>\n";
            }

        } else if (cmd == "video" || cmd == "v") {
            if (toks.size() < 2) {
                std::cout << "Usage: video add|remove|accept|reject\n";
            } else if (toks[1] == "add" || toks[1] == "on") {
                phone.addVideo();
            } else if (toks[1] == "remove" || toks[1] == "off") {
                phone.removeVideo();
            } else if (toks[1] == "accept" || toks[1] == "yes" || toks[1] == "y") {
                phone.acceptVideoUpgrade();
            } else if (toks[1] == "reject" || toks[1] == "no" || toks[1] == "n") {
                phone.rejectVideoUpgrade();
            } else if (toks[1] == "test") {
                int devId = -1;
                if (toks.size() >= 3) {
                    try { devId = std::stoi(toks[2]); } catch (...) {}
                }
                std::atomic<bool> previewStop{false};
                std::thread previewSnap([&previewStop]() {
                    pj_thread_desc td; pj_thread_t* self;
                    pj_thread_register("ipcall-prevsnap", td, &self);
                    constexpr int MAX_PIXELS = 1920 * 1080;
                    std::vector<uint8_t> buf((size_t)MAX_PIXELS * 4);
                    while (!previewStop) {
                        for (int i = 0; i < 20 && !previewStop; ++i)
                            std::this_thread::sleep_for(std::chrono::milliseconds(100));
                        if (previewStop) break;
                        int w = 0, h = 0;
                        if (lvgl_vid_dev_copy_frame(buf.data(), (int)buf.size(), &w, &h)) {
                            const auto snap = ipcall_tmp_path("ipcall_snapshot.png");
                            write_snapshot_png(snap.c_str(), buf.data(), w, h);
                            std::cout << "[preview] " << snap << " ("
                                      << w << "x" << h << ")\n" << std::flush;
                        }
                    }
                });
                phone.testVideo(devId);
                previewStop = true;
                previewSnap.join();
            } else {
                std::cout << "Usage: video add|remove|accept|reject|test [id]\n";
            }

        } else {
            std::cout << "Unknown command '" << cmd << "'. Type 'help'.\n";
        }
    }

    snapStop = true;
    if (snapThread.joinable()) snapThread.join();

    std::cout << "\n[Phone] Shutting down...\n";
    phone.hangup();
    return 0;
}
