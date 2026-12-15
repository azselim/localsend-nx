// Headless driver for the LocalSend core, used to test the protocol on a desktop machine.
//
//   localsend-cli serve
//   localsend-cli send <ip> <port> <http|https> <fingerprint|-> <file-or-text>...
//
// Environment: LSNX_DATA (data directory), LSNX_PORT, LSNX_ALIAS, LSNX_QUICKSAVE=1|fav, LSNX_PIN,
// LSNX_ENCRYPT=1, LSNX_HIDDEN=1, LSNX_MCAST, LSNX_FAVORITE, LSNX_SUBFOLDER, LSNX_ASSETS (romfs, for the web page).

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "core.hpp"
#include "util.hpp"

static volatile sig_atomic_t g_quit = 0;

static void onSignal(int) {
    g_quit = 1;
}

static const char* outgoingName(ls::OutgoingState s) {
    switch (s) {
        case ls::OutgoingState::Idle: return "idle";
        case ls::OutgoingState::Waiting: return "waiting";
        case ls::OutgoingState::NeedPin: return "need-pin";
        case ls::OutgoingState::Sending: return "sending";
        case ls::OutgoingState::Finished: return "finished";
        case ls::OutgoingState::Declined: return "declined";
        case ls::OutgoingState::Busy: return "busy";
        case ls::OutgoingState::Failed: return "failed";
        case ls::OutgoingState::Canceled: return "canceled";
    }
    return "?";
}

static const char* incomingName(ls::IncomingState s) {
    switch (s) {
        case ls::IncomingState::Idle: return "idle";
        case ls::IncomingState::Pending: return "pending";
        case ls::IncomingState::Receiving: return "receiving";
        case ls::IncomingState::Finished: return "finished";
        case ls::IncomingState::Canceled: return "canceled";
        case ls::IncomingState::Failed: return "failed";
    }
    return "?";
}

int main(int argc, char** argv) {
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, onSignal);
    signal(SIGTERM, onSignal);
    if (argc < 2) {
        fprintf(stderr, "usage: %s serve | send <ip> <port> <http|https> <fingerprint|-> <path|text:...>...\n", argv[0]);
        return 2;
    }

    ls::Core core;
    std::string error;
    if (!core.start(&error)) {
        fprintf(stderr, "start failed: %s\n", error.c_str());
        return 1;
    }
    ls::Settings s = core.settings();
    if (const char* v = getenv("LSNX_ALIAS")) s.alias = v;
    if (const char* v = getenv("LSNX_PORT")) s.port = uint16_t(atoi(v));
    if (const char* v = getenv("LSNX_QUICKSAVE")) s.quickSave = strcmp(v, "1") == 0 ? ls::QuickSave::On : strcmp(v, "fav") == 0 ? ls::QuickSave::Favorites : ls::QuickSave::Off;
    if (const char* v = getenv("LSNX_SUBFOLDER")) s.saveSubfolder = v;
    if (const char* v = getenv("LSNX_ENCRYPT")) s.encryption = strcmp(v, "1") == 0;
    if (const char* v = getenv("LSNX_HIDDEN")) s.discoverable = strcmp(v, "1") != 0;
    if (const char* v = getenv("LSNX_MCAST")) s.multicastGroup = v;
    // LSNX_FAVORITE=<fingerprint>@<ip> replaces the favorites with that one device.
    if (const char* v = getenv("LSNX_FAVORITE")) {
        std::string spec = v;
        size_t at = spec.find('@');
        ls::FavoriteDevice fav;
        fav.fingerprint = spec.substr(0, at);
        fav.ip = at == std::string::npos ? "" : spec.substr(at + 1);
        s.favorites = {fav};
    }
    if (const char* v = getenv("LSNX_PIN")) {
        s.requirePin = true;
        s.pin = v;
    }
    core.applySettings(s);
    if (const char* v = getenv("LSNX_ASSETS")) core.setAssetDir(v);
    printf("alias=%s fingerprint=%s port=%u\n", s.alias.c_str(), core.self().fingerprint.c_str(), unsigned(s.port));
    fflush(stdout);

    std::string mode = argv[1];
    if (mode == "share" && argc >= 3) {
        // Shares the given files or text: items with the web page; visitors are allowed unless LSNX_DECLINE is set.
        std::vector<ls::SendItem> items;
        for (int i = 2; i < argc; i++) {
            ls::SendItem item;
            if (strncmp(argv[i], "text:", 5) == 0) {
                item.isText = true;
                item.text = argv[i] + 5;
            } else {
                item.path = argv[i];
            }
            items.push_back(item);
        }
        if (!core.startShare(items, &error)) {
            fprintf(stderr, "share failed: %s\n", error.c_str());
            return 1;
        }
        printf("SHARING at %s\n", core.webAddress().c_str());
        fflush(stdout);
        while (!g_quit) {
            for (const auto& v : core.share().visitors) {
                if (v.state != ls::VisitorState::Pending) continue;
                printf("VISITOR %s\n", v.ip.c_str());
                core.decideVisitor(v.ip, !getenv("LSNX_DECLINE"));
            }
            fflush(stdout);
            plat::sleepMs(100);
        }
        core.stop();
        return 0;
    }
    if (mode == "serve") {
        ls::IncomingState last = ls::IncomingState::Idle;
        size_t lastDevices = 0;
        while (!g_quit) {
            ls::ReceivedMessage msg;
            while (core.popMessage(msg)) printf("MESSAGE from %s: %s\n", msg.alias.c_str(), msg.text.c_str());
            auto devices = core.devices();
            if (devices.size() != lastDevices) {
                lastDevices = devices.size();
                for (const auto& d : devices) {
                    printf("DEVICE %s %s:%u %s %s\n", d.info.alias.c_str(), d.ip.c_str(), unsigned(d.info.port),
                           d.info.https ? "https" : "http", d.info.fingerprint.c_str());
                }
            }
            ls::Incoming in = core.incoming();
            if (in.state != last) {
                last = in.state;
                printf("INCOMING %s from %s files=%zu%s %s\n", incomingName(in.state), in.sender.alias.c_str(), in.files.size(),
                       in.autoAccepted ? " auto" : "", in.message.c_str());
                for (const auto& f : in.files) {
                    printf("  %s %llu bytes -> %s %s\n", f.dto.fileName.c_str(), (unsigned long long)f.dto.size, f.path.c_str(),
                           f.error.c_str());
                }
                if (in.state == ls::IncomingState::Pending && getenv("LSNX_DECLINE")) core.decideIncoming(false);
                else if (in.state == ls::IncomingState::Pending) core.decideIncoming(true);
            }
            fflush(stdout);
            plat::sleepMs(100);
        }
    } else if (mode == "send" && argc >= 7) {
        ls::Device target;
        target.ip = argv[2];
        target.info.alias = target.ip;
        target.info.port = uint16_t(atoi(argv[3]));
        target.info.https = strcmp(argv[4], "https") == 0;
        if (strcmp(argv[5], "-") != 0) target.info.fingerprint = argv[5];
        std::vector<ls::SendItem> items;
        for (int i = 6; i < argc; i++) {
            ls::SendItem item;
            if (strncmp(argv[i], "text:", 5) == 0) {
                item.isText = true;
                item.text = argv[i] + 5;
            } else {
                item.path = argv[i];
            }
            items.push_back(item);
        }
        if (!core.startSend(target, items, &error)) {
            fprintf(stderr, "send failed: %s\n", error.c_str());
            return 1;
        }
        ls::OutgoingState last = ls::OutgoingState::Idle;
        int rc = 1;
        while (!g_quit) {
            ls::Outgoing out = core.outgoing();
            if (out.state != last) {
                last = out.state;
                printf("OUTGOING %s %s\n", outgoingName(out.state), out.message.c_str());
                fflush(stdout);
            }
            if (out.state == ls::OutgoingState::NeedPin) {
                const char* pin = getenv("LSNX_SEND_PIN");
                if (pin) core.submitPin(pin);
                else core.cancelSend();
            }
            if (out.state == ls::OutgoingState::Finished) {
                rc = 0;
                break;
            }
            if (out.state != ls::OutgoingState::Waiting && out.state != ls::OutgoingState::Sending &&
                out.state != ls::OutgoingState::NeedPin) {
                break;
            }
            plat::sleepMs(50);
        }
        auto out = core.outgoing();
        for (const auto& f : out.files) {
            printf("  %s %llu/%llu %s\n", f.dto.fileName.c_str(), (unsigned long long)f.transferred,
                   (unsigned long long)f.dto.size, f.error.c_str());
        }
        core.stop();
        return rc;
    } else {
        fprintf(stderr, "bad arguments\n");
        return 2;
    }
    core.stop();
    return 0;
}
