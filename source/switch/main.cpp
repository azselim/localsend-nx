#include <cstdio>
#include <cstring>
#include <switch.h>
#include <vector>

#include "app.hpp"
#include "core.hpp"
#include "nsp_install.hpp"
#include "platform.hpp"
#include "write_behind.hpp"

namespace {

class SwitchServices : public ui::Services {
public:
    bool editText(const std::string& header, const std::string& initial, std::string& out, size_t maxLen,
                  bool numeric) override {
        SwkbdConfig kbd;
        if (R_FAILED(swkbdCreate(&kbd, 0))) return false;
        swkbdConfigMakePresetDefault(&kbd);
        if (numeric) {
            swkbdConfigSetType(&kbd, SwkbdType_NumPad);
            // Lets the number pad also type IP addresses such as 192.168.1.20:53317.
            swkbdConfigSetLeftOptionalSymbolKey(&kbd, ".");
            swkbdConfigSetRightOptionalSymbolKey(&kbd, ":");
        }
        swkbdConfigSetHeaderText(&kbd, header.c_str());
        swkbdConfigSetGuideText(&kbd, header.c_str());
        swkbdConfigSetInitialText(&kbd, initial.c_str());
        swkbdConfigSetStringLenMax(&kbd, u32(maxLen));
        // Multi-line input keeps the return key for long text messages.
        if (maxLen > 256) swkbdConfigSetReturnButtonFlag(&kbd, 1);
        std::vector<char> buf(maxLen * 4 + 1);
        Result rc = swkbdShow(&kbd, buf.data(), buf.size());
        swkbdClose(&kbd);
        if (R_FAILED(rc)) return false;
        out = buf.data();
        return true;
    }

    bool installUpdate(const std::string& nroPath, std::string& error) override {
        if (selfPath.empty()) {
            error = "Can't tell where LocalSend NX is installed";
            return false;
        }
        // romfs keeps the running .nro open, which would block replacing it.
        romfsExit();
        std::string backup = selfPath + ".old";
        remove(backup.c_str());
        if (rename(selfPath.c_str(), backup.c_str()) != 0) {
            error = "Couldn't move the current version aside";
            romfsInit();
            return false;
        }
        if (rename(nroPath.c_str(), selfPath.c_str()) != 0) {
            rename(backup.c_str(), selfPath.c_str());
            error = "Couldn't move the new version into place";
            romfsInit();
            return false;
        }
        remove(backup.c_str());
        return true;
    }

    bool relaunch() override {
        if (selfPath.empty() || !envHasNextLoad()) return false;
        std::string argv = "\"" + selfPath + "\"";
        return R_SUCCEEDED(envSetNextLoad(selfPath.c_str(), argv.c_str()));
    }

    nsp::Installer* packageInstaller() override { return installer.get(); }

    // Path of the running .nro, from argv[0] as passed by the launcher.
    std::string selfPath;
    std::unique_ptr<nsp::Installer> installer;
};

// Results of the service initialization in userAppInit, logged once the log file is available.
Result g_socketRc, g_nifmRc, g_plRc, g_romfsRc;
bool g_bigSocketBuffers = false;

int loadSystemFonts(ui::Font& font) {
    const PlSharedFontType types[] = {
        PlSharedFontType_Standard, PlSharedFontType_NintendoExt, PlSharedFontType_ChineseSimplified,
        PlSharedFontType_ExtChineseSimplified, PlSharedFontType_ChineseTraditional, PlSharedFontType_KO,
    };
    int loaded = 0;
    for (PlSharedFontType type : types) {
        PlFontData data;
        if (R_SUCCEEDED(plGetSharedFontByType(&data, type)) && font.addFace(data.address, data.size)) loaded++;
    }
    return loaded;
}

uint32_t mapButtons(u64 b) {
    uint32_t out = 0;
    if (b & HidNpadButton_A) out |= ui::BtnA;
    if (b & HidNpadButton_B) out |= ui::BtnB;
    if (b & HidNpadButton_X) out |= ui::BtnX;
    if (b & HidNpadButton_Y) out |= ui::BtnY;
    if (b & HidNpadButton_L) out |= ui::BtnL;
    if (b & HidNpadButton_R) out |= ui::BtnR;
    if (b & HidNpadButton_ZL) out |= ui::BtnZL;
    if (b & HidNpadButton_ZR) out |= ui::BtnZR;
    if (b & HidNpadButton_Plus) out |= ui::BtnPlus;
    if (b & HidNpadButton_Minus) out |= ui::BtnMinus;
    if (b & (HidNpadButton_Up | HidNpadButton_StickLUp)) out |= ui::BtnUp;
    if (b & (HidNpadButton_Down | HidNpadButton_StickLDown)) out |= ui::BtnDown;
    if (b & (HidNpadButton_Left | HidNpadButton_StickLLeft)) out |= ui::BtnLeft;
    if (b & (HidNpadButton_Right | HidNpadButton_StickLRight)) out |= ui::BtnRight;
    return out;
}

} // namespace

extern "C" void userAppInit(void) {
    // The server, discovery and sender threads each block in poll() at the same time,
    // and every concurrent call needs its own BSD session.
    SocketInitConfig cfg = *socketGetDefaultInitConfig();
    cfg.tcp_tx_buf_size = 0x40000;
    cfg.tcp_rx_buf_size = 0x40000;
    cfg.tcp_tx_buf_max_size = 0x100000;
    cfg.tcp_rx_buf_max_size = 0x100000;
    cfg.sb_efficiency = 4;
    cfg.num_bsd_sessions = 14;
    // Launched as an application there is memory to spare, and a bigger receive window keeps fast senders going.
    SocketInitConfig roomy = cfg;
    roomy.tcp_rx_buf_max_size = 0x400000;
    if (plat::freeMemory() >= (1ull << 30) && R_SUCCEEDED(g_socketRc = socketInitialize(&roomy))) {
        g_bigSocketBuffers = true;
    } else {
        g_socketRc = socketInitialize(&cfg);
    }
    g_nifmRc = nifmInitialize(NifmServiceType_User);
    g_plRc = plInitialize(PlServiceType_User);
    g_romfsRc = romfsInit();
}

extern "C" void userAppExit(void) {
    romfsExit();
    plExit();
    nifmExit();
    socketExit();
}

int main(int argc, char** argv) {
    ls::Core core;
    core.log("LocalSend NX " APP_VERSION_STRING ", applet type %d", int(appletGetAppletType()));
    core.log("Init: socket 0x%x, nifm 0x%x, pl 0x%x, romfs 0x%x", g_socketRc, g_nifmRc, g_plRc, g_romfsRc);
    core.log("Memory: %lu MB free, %lu MB for transfer buffers, %s socket buffers", plat::freeMemory() >> 20,
             ls::BufferBudget::shared().limit() >> 20, g_bigSocketBuffers ? "large" : "normal");

    ui::Font font;
    core.log("Loaded %d system fonts", loadSystemFonts(font));

    std::string error;
    if (!core.start(&error)) core.log("Startup problem: %s", error.c_str());

    SwitchServices services;
    if (argc > 0 && argv[0] && strncmp(argv[0], "sdmc:/", 6) == 0) services.selfPath = argv[0];
    core.log("Running from %s", services.selfPath.empty() ? "an unknown path" : services.selfPath.c_str());
    services.installer = makeSwitchInstaller(core);
    core.setPackageInstaller(services.installer.get());
    ui::App app(core, font, services);
    if (!app.loadAssets("romfs:/")) core.log("Logo not found in romfs");

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    hidInitializeTouchScreen();

    Framebuffer fb;
    framebufferCreate(&fb, nwindowGetDefault(), ui::kScreenW, ui::kScreenH, PIXEL_FORMAT_RGBA_8888, 2);
    framebufferMakeLinear(&fb);
    core.log("Framebuffer ready");

    // Keeps the server and transfers running behind the HOME menu. Applet mode is always suspended there.
    if (appletGetAppletType() == AppletType_Application) {
        Result rc = appletSetFocusHandlingMode(AppletFocusHandlingMode_NoSuspend);
        core.log("Background mode 0x%x", rc);
    }

    ui::RepeatTracker repeat;
    bool keepAwake = false;
    bool firstFrame = true;

    while (appletMainLoop() && !app.exitRequested()) {
        if (appletGetFocusState() != AppletFocusState_InFocus) {
            app.update(ui::Input{}, plat::nowMs());
            bool busy = app.transferActive();
            if (busy != keepAwake) {
                plat::setKeepAwake(busy);
                keepAwake = busy;
            }
            plat::sleepMs(50);
            continue;
        }
        padUpdate(&pad);
        ui::Input in;
        in.held = mapButtons(padGetButtons(&pad));
        in.down = mapButtons(padGetButtonsDown(&pad));
        HidAnalogStickState right = padGetStickPos(&pad, 1);
        if (right.y > 8000 || right.y < -8000) in.scroll = -float(right.y) / float(JOYSTICK_MAX);

        HidTouchScreenState touch = {};
        if (hidGetTouchScreenStates(&touch, 1) && touch.count > 0) {
            in.touching = true;
            in.touchX = int(touch.touches[0].x);
            in.touchY = int(touch.touches[0].y);
        }

        uint64_t now = plat::nowMs();
        repeat.apply(in, now);
        app.update(in, now);

        bool busy = app.transferActive();
        if (busy != keepAwake) {
            plat::setKeepAwake(busy);
            keepAwake = busy;
        }

        u32 stride = 0;
        uint32_t* pixels = static_cast<uint32_t*>(framebufferBegin(&fb, &stride));
        ui::Canvas canvas(pixels, ui::kScreenW, ui::kScreenH, int(stride / sizeof(uint32_t)));
        app.render(canvas);
        framebufferEnd(&fb);
        if (firstFrame) {
            core.log("First frame shown");
            firstFrame = false;
        }
    }
    core.log("Exiting");

    if (keepAwake) plat::setKeepAwake(false);
    framebufferClose(&fb);
    core.stop();
    return 0;
}
