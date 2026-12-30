// mydock (Linux): CLI entrypoint and single-instance IPC dispatcher.

#include "core/Version.hpp"
#include "platform/IpcServer.hpp"
#include "ui/NotchApp.hpp"

#include <cstring>
#include <iostream>
#include <string>

using namespace mydock::linux_app;

namespace {

void PrintHelp() {
    std::cout
        << "mydock " << kVersion << " — top-edge notch dock for Linux\n\n"
        << "Usage: mydock [OPTION]\n\n"
        << "Options:\n"
        << "  --toggle         Toggle expanded/collapsed state\n"
        << "  --show           Show and expand the notch\n"
        << "  --hide           Hide the notch window\n"
        << "  --launcher       Open the launcher overlay\n"
        << "  --clipboard      Open the Files & Clipboard slide (Clips tab)\n"
        << "  --lyrics         Toggle synced lyrics panel on the Music slide\n"
        << "  --mic-mute       Toggle microphone mute\n"
        << "  --dnd            Toggle Do Not Disturb\n"
        << "  --reload         Reload configuration from disk\n"
        << "  --check-update   Check GitHub Releases for a newer version\n"
        << "  --quit           Quit the running mydock instance\n"
        << "  --version, -v    Print version and exit\n"
        << "  --help, -h       Show this help message and exit\n";
}

}  // namespace

int main(int argc, char** argv) {
    std::string ipcCmd;
    InitialAction initial = InitialAction::None;

    if (argc > 1) {
        const std::string arg(argv[1]);
        if (arg == "--version" || arg == "-v") {
            std::cout << "mydock " << kVersion << "\n";
            return 0;
        }
        if (arg == "--help" || arg == "-h") {
            PrintHelp();
            return 0;
        }
        if (arg == "--toggle") {
            ipcCmd = "toggle";
            initial = InitialAction::Toggle;
        } else if (arg == "--show") {
            ipcCmd = "show";
            initial = InitialAction::Show;
        } else if (arg == "--hide") {
            ipcCmd = "hide";
        } else if (arg == "--launcher") {
            ipcCmd = "launcher";
            initial = InitialAction::Launcher;
        } else if (arg == "--clipboard") {
            ipcCmd = "clipboard";
            initial = InitialAction::Clipboard;
        } else if (arg == "--lyrics") {
            ipcCmd = "lyrics";
        } else if (arg == "--mic-mute") {
            ipcCmd = "mic-mute";
        } else if (arg == "--dnd") {
            ipcCmd = "dnd";
        } else if (arg == "--reload") {
            ipcCmd = "reload";
        } else if (arg == "--check-update") {
            ipcCmd = "check-update";
            initial = InitialAction::CheckUpdate;
        } else if (arg == "--quit") {
            ipcCmd = "quit";
        } else {
            std::cerr << "Unknown option: " << arg << "\nTry 'mydock --help'.\n";
            return 2;
        }
    }

    if (!ipcCmd.empty()) {
        std::string reply;
        if (IpcClientSend(ipcCmd, &reply, 600)) {
            if (!reply.empty() && reply != "ok") {
                std::cout << reply << "\n";
            }
            return 0;
        }
        if (ipcCmd == "reload" || ipcCmd == "quit" || ipcCmd == "hide" ||
            ipcCmd == "lyrics" || ipcCmd == "mic-mute" || ipcCmd == "dnd") {
            std::cerr << "mydock is not running.\n";
            return 1;
        }
    } else {
        // No flags: if already running, bring up the existing instance and exit cleanly.
        std::string reply;
        if (IpcClientSend("show", &reply, 300)) {
            return 0;
        }
    }

    NotchApp app(initial);
    return app.Run(argc, argv);
}
