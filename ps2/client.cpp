// The game client on the PS2: what SimsSDL/Program.cpp does with a window, a mouse and a keyboard, done with the GS
// (ps2/gs.cpp) and a DualShock. The controller (LiveController) and the renderer (LotRenderer) are the desktop's.
//   sims_ps2 [<game> <workspace> [house]]        house 0 starts at the neighborhood map
// Left stick: pointer. D-pad and right stick: scroll. Cross: left button. Circle: right button. Triangle: cancel.
// Square: next Sim. L1/R1: zoom. L2/R2: turn the view. Start: pause. Select: walls up or down. R3: go to the Sim.
// A USB mouse moves the same pointer; its buttons are Cross and Circle, and its wheel zooms. A USB keyboard types
// names, and its keys are the desktop's. The game is saved to a memory card (ps2/memcard.hpp).
// Booted from the disc (ps2/make_iso.py) the game is read from its archives; otherwise from the two arguments.
#include <delaythread.h>
#include <kernel.h>
#include <libmouse.h>
#include <libpad.h>
#include <loadfile.h>
#include <malloc.h>
#include <pthread.h>
#include <sifrpc.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include "Base/Shortage.hpp"
#include "SimsEngine/Formats/AnimationCurves.hpp"
#include "SimsSDL/Core/Packs.hpp"
#include "SimsSDL/Core/BitmapAndFontDecoders.hpp"
#include "SimsSDL/GL1.hpp"
#include "SimsSDL/LiveController.hpp"
#include "ps2/overlay.hpp"
#include "SimsSDL/LotRenderer.hpp"
#include "SimsSimulation/SceneExporter.hpp"
#include "SimsSimulation/SimulationServer.hpp"
#include "ps2/gs.hpp"
#include "ps2/keyboard.hpp"
#include "ps2/memcard.hpp"
#include "ps2/oom.hpp"
#include "ps2/pool_malloc.hpp"
#include "ps2/savestore.hpp"
#include "ps2/vfs.hpp"

extern "C" char _end[];  // the end of the program's code, data and bss

Uint64 SDL_GetTicks() {
    static const auto start = std::chrono::steady_clock::now();
    return static_cast<Uint64>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}

// The one thread, which loads the lot (the main one steps the simulation afterwards; ps2/linkfile gives it the
// stack), gets a stack deep enough for that and the main one's priority. EE threads of one
// priority are not time-sliced and waking one does not preempt another, so they change over only where one blocks: at
// the blank for the main thread, and for the simulation in a sleep, a wait or a file call. newlib's float conversions
// share their buffers between threads, so one thread must not interrupt another.
namespace {

constexpr int ThreadPriority = 64;
constexpr std::size_t WorkerStack = 384 * 1024;

struct Start {
    void* (*Function)(void*);
    void* Argument;
};

void* Trampoline(void* data) {
    const Start start = *static_cast<Start*>(data);
    delete static_cast<Start*>(data);
    ChangeThreadPriority(GetThreadId(), ThreadPriority);
    return start.Function(start.Argument);
}

}  // namespace

// std::future needs it and libatomic for the EE has none; interrupts off is enough on the one processor.
bool TestAndSet(volatile void* flag, int) __asm__("__atomic_test_and_set");
bool TestAndSet(volatile void* flag, int) {
    const int on = DIntr();
    auto* byte = static_cast<volatile unsigned char*>(flag);
    const bool was = *byte != 0;
    *byte = 1;
    if (on) EIntr();
    return was;
}

extern "C" int __real_pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);
extern "C" int __wrap_pthread_create(pthread_t* thread, const pthread_attr_t* attributes, void* (*function)(void*),
                                     void* argument) {
    pthread_attr_t sized;
    pthread_attr_init(&sized);
    if (attributes) sized = *attributes;
    pthread_attr_setstacksize(&sized, WorkerStack);
    return __real_pthread_create(thread, &sized, Trampoline, new Start{function, argument});
}

namespace {

constexpr int ScreenWidth = 640, ScreenHeight = 448;
// Where the game starts: 0 is the neighbourhood, another number that house (test scripts, EXTRA_CXXFLAGS).
#ifndef SIMS_START_HOUSE
#define SIMS_START_HOUSE 0
#endif

// The sweep (docs/OPTIMIZATIONS.md): everything that can be made again is dropped at once and made again, between
// frames. It runs when no block of this size is to be had any more, and after a refusal the game can recover from.
#ifndef SIMS_SWEEP_BELOW_KB
#define SIMS_SWEEP_BELOW_KB 0  // 0: only after a refusal; 256 swept in long sessions where nothing was refused
#endif
constexpr unsigned SweepBelow = SIMS_SWEEP_BELOW_KB * 1024;
// A sweep freezes the game for seconds: not again soon, and less so if the last one did not help. A refusal this soon
// after one swept for ends the game.
constexpr Uint64 SweepRest = 120'000, VainSweepRest = 600'000, RefusalRest = 10'000;

void Report(const char* what) {
    const auto m = mallinfo();
    std::printf("MEM %-24s in use %6.2f MB, RAM used up to %6.2f MB (image ends at %.2f MB)\n", what,
                (m.uordblks + m.hblkhd + ps2::pool::Used()) / 1048576.0, reinterpret_cast<std::uintptr_t>(sbrk(0)) / 1048576.0,
                reinterpret_cast<std::uintptr_t>(_end) / 1048576.0);
    std::fflush(stdout);
}

void ReportRoom(const char* when) {
    const auto room = ps2::oom::Measure();
    std::printf("sweep: %-8s t %llu s, largest block %u KB in the heap and %u KB in the region, %u KB free in holes, "
                "%u KB unclaimed, %u KB in use\n",
                when, static_cast<unsigned long long>(SDL_GetTicks() / 1000), room.Heap / 1024, room.Region / 1024,
                room.Holes / 1024, room.Unclaimed / 1024, room.InUse / 1024);
}

// Drops it all and makes it again; false if there is no house to do it to. The picture shown stays.
bool Sweep(SimsSDL::LiveController& live) {
    ReportRoom("before");
    const Uint64 began = SDL_GetTicks();
    ps2::DropDrawBuffers();
    if (!live.DropRebuildable()) return false;
    ps2::DropCacheBlocks();
    SimsEngine::Formats::PackedCurves::ReleaseDecoded();
    ReportRoom("dropped");
    ps2::oom::ReleaseReserve();  // it may move as well
    ps2::oom::Recovered();       // from here on a refusal is the rebuild's
    live.RebuildDropped();
    if (ps2::oom::Rearm()) ps2::RestoreCache();
    ReportRoom("rebuilt");
    std::printf("sweep: took %llu ms\n", static_cast<unsigned long long>(SDL_GetTicks() - began));
    return true;
}

struct Pad {
    bool Ready = false;
    unsigned Held = 0, Pressed = 0, Released = 0;
    float LeftX = 0, LeftY = 0, RightX = 0, RightY = 0;

    void Open() {
        SifInitRpc(0);
        if (SifLoadModule("rom0:SIO2MAN", 0, nullptr) < 0 || SifLoadModule("rom0:PADMAN", 0, nullptr) < 0) {
            std::printf("pad: the controller modules did not load\n");
            return;
        }
        static char buffer[256] __attribute__((aligned(64)));
        padInit(0);
        Ready = padPortOpen(0, 0, buffer) != 0;
    }

    // `extra` are buttons held by the mouse.
    void Read(unsigned extra) {
        const unsigned before = Held;
        Held = 0;
        LeftX = LeftY = RightX = RightY = 0;
        const int state = Ready ? padGetState(0, 0) : PAD_STATE_DISCONN;
        if (state == PAD_STATE_STABLE || state == PAD_STATE_FINDCTP1) {
            static bool analog = false;
            if (!analog && state == PAD_STATE_STABLE) {
                padSetMainMode(0, 0, PAD_MMODE_DUALSHOCK, PAD_MMODE_LOCK);
                analog = true;
            }
            padButtonStatus buttons{};
            if (padRead(0, 0, &buttons) != 0) {
                Held = 0xFFFF ^ buttons.btns;
                if ((buttons.mode >> 4) == PAD_TYPE_DUALSHOCK) {
                    const auto axis = [](unsigned char raw) {
                        const float v = (static_cast<float>(raw) - 127.5f) / 127.5f;
                        return std::abs(v) < 0.25f ? 0.0f : (v - std::copysign(0.25f, v)) / 0.75f;
                    };
                    LeftX = axis(buttons.ljoy_h);
                    LeftY = axis(buttons.ljoy_v);
                    RightX = axis(buttons.rjoy_h);
                    RightY = axis(buttons.rjoy_v);
                }
            }
        }
        Held |= extra;
        Pressed = Held & ~before;
        Released = before & ~Held;
    }
};

// The mouse is read by its own thread, above the others, so that a click shorter than a slow frame is not missed. The
// thread does nothing but read and add up: no newlib, which another thread may be in the middle of.
struct Mouse {
    volatile int X = 0, Y = 0, Wheel = 0;
    volatile unsigned Buttons = 0, Clicked = 0;

    static void Poll(void* data) {
        auto& mouse = *static_cast<Mouse*>(data);
        for (;;) {
            PS2MouseData state{};
            if (PS2MouseRead(&state) >= 0) {
                DIntr();
                mouse.X += state.x;
                mouse.Y += state.y;
                mouse.Wheel += state.wheel;
                mouse.Buttons = state.buttons;
                mouse.Clicked |= state.buttons;
                EIntr();
            }
            DelayThread(10000);
        }
    }

    // The drivers come from the disc, or else from the program's own directory.
    void Open(bool disc) {
        SifInitRpc(0);
        const char* const usbd = disc ? "cdrom0:\\USBD.IRX;1" : "host:usbd.irx";
        const char* const driver = disc ? "cdrom0:\\PS2MOUSE.IRX;1" : "host:ps2mouse.irx";
        if (SifLoadModule(usbd, 0, nullptr) < 0 || SifLoadModule(driver, 0, nullptr) < 0 || PS2MouseInit() < 0) {
            std::printf("mouse: the USB drivers did not load\n");
            return;
        }
        PS2MouseSetReadMode(PS2MOUSE_READMODE_DIFF);
        static unsigned char stack[16 * 1024] __attribute__((aligned(16)));
        ee_thread_t thread{};
        thread.func = reinterpret_cast<void*>(&Poll);
        thread.stack = stack;
        thread.stack_size = sizeof stack;
        thread.gp_reg = &_gp;
        thread.initial_priority = ThreadPriority - 8;
        StartThread(CreateThread(&thread), this);
        std::printf("mouse: ready\n");
    }

    // What has happened since the last call. `buttons` includes clicks already over.
    void Take(int& x, int& y, int& wheel, unsigned& buttons) {
        DIntr();
        x = X;
        y = Y;
        wheel = Wheel;
        buttons = Buttons | Clicked;
        X = Y = Wheel = 0;
        Clicked = 0;
        EIntr();
    }
};

// The loading box from the game's own art: its dialog frame and font, and a disc that turns.
void MakeBusyArt(const std::string& game) {
    using namespace SimsSDL;
    const GameContent content(game);
    const SimsBitmap frame(content.Read("UIGraphics/CPanel/Backgrounds/PopupInfoTiles.bmp"));
    const SimsBitmapFont font(content.Read("UIGraphics/Fonts/variablesans_12.ffn"));
    constexpr int Width = 176, Height = 64;
    const int edge = frame.Width() / 3;
    Base::Bytes panel(Width * Height * 4);
    // Nine slices: corners as they are, edges and middle repeated.
    const auto slice = [edge](int at, int length) {
        return at < edge ? at : at >= length - edge ? 3 * edge - (length - at) : edge + (at - edge) % edge;
    };
    for (int y = 0; y < Height; y++)
        for (int x = 0; x < Width; x++) {
            const int from = (slice(y, Height) * frame.Width() + slice(x, Width)) * 4;
            std::memcpy(&panel[(y * Width + x) * 4], &frame.Rgba()[from], 3);
            panel[(y * Width + x) * 4 + 3] = 255;
        }
    const auto text = font.Rasterize("Loading...", 0xC3, 0xCD, 0xCD);
    const int left = 60, top = (Height - text.Height) / 2;
    for (int y = 0; y < text.Height; y++)
        for (int x = 0; x < text.Width; x++) {
            if (left + x >= Width || top + y < 0 || top + y >= Height) continue;
            const std::uint8_t* from = &text.Rgba[(y * text.Width + x) * 4];
            std::uint8_t* to = &panel[((top + y) * Width + left + x) * 4];
            for (int c = 0; c < 3; c++) to[c] = static_cast<std::uint8_t>((from[c] * from[3] + to[c] * (255 - from[3])) / 255);
        }

    // A silver disc with two bright sweeps, a frame to each sixteenth of a turn (it looks the same after half).
    constexpr int Side = 32, Frames = 8;
    Base::Bytes spinner(Side * Frames * Side * 4);
    for (int f = 0; f < Frames; f++)
        for (int y = 0; y < Side; y++)
            for (int x = 0; x < Side; x++) {
                int covered = 0;
                float shine = 0;
                for (int sy = 0; sy < 2; sy++)
                    for (int sx = 0; sx < 2; sx++) {
                        const float dx = x + 0.25f + 0.5f * sx - Side / 2.0f, dy = y + 0.25f + 0.5f * sy - Side / 2.0f;
                        const float r = std::sqrt(dx * dx + dy * dy);
                        if (r > 15.0f || r < 4.0f) continue;
                        const float angle = std::atan2(dy, dx) - f * 3.14159265f / Frames;
                        const float c = std::cos(angle);
                        covered++;
                        shine += c * c * c * c;
                    }
                std::uint8_t* to = &spinner[(y * Side * Frames + f * Side + x) * 4];
                const float light = covered ? shine / covered : 0.0f;
                to[0] = static_cast<std::uint8_t>(90 + 165 * light);
                to[1] = static_cast<std::uint8_t>(130 + 125 * light);
                to[2] = static_cast<std::uint8_t>(170 + 85 * light);
                to[3] = static_cast<std::uint8_t>(covered * 255 / 4);
            }
    ps2::SetBusyArt(panel.data(), Width, Height, spinner.data(), Side, Frames);
    // The same box for writing the memory card.
    const auto saving = font.Rasterize("Saving...", 0xC3, 0xCD, 0xCD);
    Base::Bytes other = panel;
    for (int y = 0; y < Height; y++)
        for (int x = left; x < Width - edge; x++) {
            const int from = (slice(y, Height) * frame.Width() + slice(x, Width)) * 4;
            std::memcpy(&other[(y * Width + x) * 4], &frame.Rgba()[from], 3);
        }
    for (int y = 0; y < saving.Height; y++)
        for (int x = 0; x < saving.Width; x++) {
            const int row = (Height - saving.Height) / 2 + y;
            if (left + x >= Width || row < 0 || row >= Height) continue;
            const std::uint8_t* from = &saving.Rgba[(y * saving.Width + x) * 4];
            std::uint8_t* to = &other[(row * Width + left + x) * 4];
            for (int c = 0; c < 3; c++) to[c] = static_cast<std::uint8_t>((from[c] * from[3] + to[c] * (255 - from[3])) / 255);
        }
    ps2::SetSavingArt(other.data());
}

void Run(const SimsSDL::LiveOptions& options, bool disc) {
    using namespace SimsSDL;
    Pad pad;
    pad.Open();
    static Mouse mouse;
    mouse.Open(disc);
    ps2::keyboard::Open(disc);
    // The card's save goes into the file table before anything reads the game's data.
    ps2::card::Open();
    std::string cardMessage = ps2::card::Load();
    GPUContext gpu({}, true);
    std::unique_ptr<LotRenderer> lot;
    std::unique_ptr<LiveController> live;
    const Base::Vector2 canvas{ScreenWidth, ScreenHeight};
    Base::Vector2 pointer{ScreenWidth / 2.0f, ScreenHeight / 2.0f};
    const float uiScale = LiveUI::AutomaticUIScale(ScreenWidth, ScreenHeight, 1.0f);
    std::printf("UI scale %.2f\n", static_cast<double>(uiScale));

    const auto start = [&](const LiveOptions& with, LotZoom zoom) {
        live.reset();
        lot = std::make_unique<LotRenderer>(gpu);
        lot->SetZoom(zoom);
        lot->UIScale = uiScale;
        live = std::make_unique<LiveController>(*lot, with);
        live->WarpPointer = [&pointer](Base::Vector2 at) { pointer = at; };
    };
    ps2::BusyBegin();
    start(options, LotZoom::Medium);
    ps2::BusyEnd();
    Report("controller started");

    const auto color = gpu.MakeTexture(ScreenWidth, ScreenHeight, GPUContext::ColorFormat,
                                       SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
    const auto depth = gpu.MakeTexture(ScreenWidth, ScreenHeight, GPUContext::DepthFormat,
                                       SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET);

    long long frames = 0;
    Uint64 last = SDL_GetTicks(), reported = last;
    int reportedFrames = 0;
    Uint64 tickTime = 0, drawTime = 0, longestFrame = 0;
    bool ready = false;
    int calm = 0;  // frames of nothing but the house
    // When the next sweep for want of room may come, when to look again, and until when a refusal is final.
    Uint64 nextSweep = 0, nextLook = 0, refusalFinal = 0;
    while (!live->QuitRequested()) {
        // Here the last frame's work is over, whether or not something in it swallowed a std::bad_alloc. One refused
        // where only the picture was being made is made good by a sweep; any other ends the game.
        const bool refused = ps2::oom::Failed();
        if (refused) {
            const char* final = !ps2::oom::Recoverable()         ? "not made only in drawing"
                                : !ready || !live->OnlyPlaying() ? "not while playing a house"
                                : SDL_GetTicks() < refusalFinal  ? "again, just after a sweep"
                                                                 : nullptr;
            if (final) {
                std::printf("sweep: none for a refusal %s\n", final);
                ps2::oom::Stop();
            }
        }
        // Whatever takes long is in what comes before the drawing: loading a lot, opening the catalog.
        ps2::BusyBegin();
        // Here none of the overlay's code is running, and a house being played needs none of it.
        calm = ready && live->OnlyPlaying() ? calm + 1 : 0;  // not while the loader thread runs
        if (calm > 30) ps2::overlay::Release();
        bool sweep = refused;
        if (!sweep && SweepBelow != 0 && calm > 30 && SDL_GetTicks() >= std::max(nextLook, nextSweep)) {
            nextLook = SDL_GetTicks() + 2000;
            sweep = ps2::oom::Largest(SweepBelow) < SweepBelow;
        }
        if (sweep) {
            if (refused) std::printf("sweep: after a refusal\n");
            if (!Sweep(*live)) {
                if (refused) ps2::oom::Stop();
            } else {
                const bool helped = ps2::oom::Largest(SweepBelow) >= SweepBelow;
                nextSweep = SDL_GetTicks() + (helped ? SweepRest : VainSweepRest);
                if (refused) refusalFinal = SDL_GetTicks() + RefusalRest;
            }
        }
        if (live->Next()) {
            const auto next = *live->Next();
            start(next, lot->Zoom());
        }
        const Uint64 now = SDL_GetTicks();
        longestFrame = std::max(longestFrame, now - last);
        const float dt = std::clamp(static_cast<float>(now - last) / 1000.0f, 0.0f, 0.1f);
        last = now;

        int mouseX = 0, mouseY = 0, wheel = 0;
        unsigned mouseButtons = 0;
        mouse.Take(mouseX, mouseY, wheel, mouseButtons);
        pad.Read((mouseButtons & PS2MOUSE_BTN1 ? PAD_CROSS : 0) | (mouseButtons & PS2MOUSE_BTN2 ? PAD_CIRCLE : 0));
        const Base::Vector2 before = pointer;
        pointer.X += mouseX;
        pointer.Y += mouseY;
        pointer.X = std::clamp(pointer.X + pad.LeftX * std::abs(pad.LeftX) * 420.0f * dt, 0.0f, canvas.X - 1);
        pointer.Y = std::clamp(pointer.Y + pad.LeftY * std::abs(pad.LeftY) * 420.0f * dt, 0.0f, canvas.Y - 1);
        Base::Vector2 scroll{pad.RightX, pad.RightY};
        if (pad.Held & PAD_LEFT) scroll.X -= 1;
        if (pad.Held & PAD_RIGHT) scroll.X += 1;
        if (pad.Held & PAD_UP) scroll.Y -= 1;
        if (pad.Held & PAD_DOWN) scroll.Y += 1;
        if (scroll.X != 0 || scroll.Y != 0) live->Pan(scroll * (-520.0f * dt));
        if (pad.Pressed || pad.Released)
            std::printf("pad %04x at %.0f,%.0f\n", pad.Held, static_cast<double>(pointer.X), static_cast<double>(pointer.Y));

        if (pad.Pressed & PAD_CROSS) {
            live->Hover(pointer);
            live->Press(pointer);
        }
        if (pad.Released & PAD_CROSS) live->Release(pointer);
        if (pad.Pressed & PAD_CIRCLE) live->RightDown(pointer);
        if (pad.Released & PAD_CIRCLE) live->RightUp(pointer);
        if (pointer.X != before.X || pointer.Y != before.Y || frames == 0) {
            if ((pad.Held & PAD_CROSS) && live->PrimaryGesture()) {
                live->Drag(pointer);
            } else {
                live->RightMove(pointer);
                live->Hover(pointer);
            }
        }
        const auto key = [&](unsigned button, SDL_Keycode code) {
            if (pad.Pressed & button) live->HandleKeyDown(code, false);
        };
        key(PAD_TRIANGLE, SDLK_ESCAPE);
        key(PAD_SQUARE, SDLK_TAB);
        key(PAD_L1, SDLK_MINUS);
        key(PAD_R1, SDLK_EQUALS);
        key(PAD_L2, SDLK_LEFTBRACKET);
        key(PAD_R2, SDLK_RIGHTBRACKET);
        key(PAD_START, SDLK_P);
        key(PAD_SELECT, SDLK_W);
        key(PAD_R3, SDLK_RETURN);
        if (wheel != 0) live->HandleKeyDown(wheel > 0 ? SDLK_EQUALS : SDLK_MINUS, false);
        for (const auto& typed : ps2::keyboard::Read()) {
            const bool text = typed.Text != 0 && live->AcceptsText();
            live->HandleKeyDown(typed.Code, typed.Shift);
            if (text && live->AcceptsText()) live->TextInput(std::string_view(&typed.Text, 1));
        }

        lot->StepSmoothZoom(dt);
        const Uint64 beforeTick = SDL_GetTicks();
        live->Tick(canvas);
        if (live->Failed()) throw Base::InvalidOperationException(*live->Failed());
        tickTime += SDL_GetTicks() - beforeTick;
        // What the game has written since the last frame goes to the card.
        const bool up = ready || live->OnNeighborhoodScreen();  // nothing is loading
        if (up && ps2::card::Pending()) {
            const auto problem = ps2::card::Flush(ps2::ShowSaving);
            if (!problem.empty()) cardMessage = problem;
        }
        if (up && !cardMessage.empty() && live->Notify("Memory card", cardMessage)) cardMessage.clear();

        // Until the first lot or the neighbourhood is up there is nothing to draw, and drawing would only hold up the
        // thread loading it.
        if (!ready && !live->SceneReady() && !live->NeighborhoodShown()) {
            ps2::BusyEnd();
            ps2::ShowBusy();
            DelayThread(100000);
            continue;
        }

        // Refused something in the tick: no picture, but straight back to the top.
        if (ps2::oom::Failed()) {
            ps2::BusyEnd();
            continue;
        }

        const Uint64 beforeDraw = SDL_GetTicks();
        lot->Overlay = live->Ui().Draws(canvas, uiScale, live->Speed());
        bool frameBegun = false;
        const bool drawn = Base::Redo([&] {
            if (!lot->Overlay.empty()) lot->UploadOverlay();
            ps2::BusyEnd();
            GL1::BeginFrame();
            frameBegun = true;
            lot->Encode(nullptr, *color, *depth);
        });
        if (frameBegun) GL1::EndFrame();
        if (!drawn) {
            ps2::BusyEnd();
            ps2::DropDrawBuffers();
            lot->DropRebuildable();  // half made
            continue;
        }
        ps2::DrawCursor(pointer.X, pointer.Y);
        drawTime += SDL_GetTicks() - beforeDraw;
        ps2::Present();

        frames++;
        if (!ready && live->SceneReady()) {
            ready = true;
            std::printf("scene ready after %llu ms\n", static_cast<unsigned long long>(SDL_GetTicks()));
            Report("scene ready");
            ps2::pool::Playing();
        }
        if (now - reported >= 5000) {
            const auto count = static_cast<int>(frames) - reportedFrames;
            std::printf("frame %lld: %.1f fps, tick %llu ms, draw %llu ms per frame; speed %d\n", frames,
                        count * 1000.0 / static_cast<double>(now - reported),
                        static_cast<unsigned long long>(tickTime / std::max(1, count)),
                        static_cast<unsigned long long>(drawTime / std::max(1, count)), live->Speed());
            std::printf("longest frame %llu ms; %s; clock %s\n", static_cast<unsigned long long>(longestFrame),
                        live->TakeStepReport().c_str(), live->Clock().c_str());
            longestFrame = 0;
            const auto menu = live->MenuLabels();
            std::printf("dialog %d, menu %d entries%s%s\n", live->DialogUp() ? 1 : 0, static_cast<int>(menu.size()),
                        menu.empty() ? "" : ", first ", menu.empty() ? "" : menu.front().c_str());
            GL1::PrintReport(stdout, ScreenWidth, ScreenHeight);
            Report("running");
            // After a shortage: give back what only a frame's end can, and hold the reserve again if it fits.
            if (ps2::oom::Low()) {
                lot->ReleaseUnusedTextures();
                if (ps2::oom::Rearm()) ps2::RestoreCache();
            }
            reported = now;
            reportedFrames = static_cast<int>(frames);
            tickTime = drawTime = 0;
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    SimsSimulation::SceneExporter::NearArt = false;
    SimsSimulation::SceneExporter::FarArt = false;
    SimsSimulation::SceneExporter::OverheadMaps = false;
    SimsSimulation::SceneExporter::PaletteArt = true;
    SimsSimulation::SceneExporter::HalfArt = true;
    SimsSimulation::SceneExporter::SurroundingPlants = false;
    SimsEngine::Formats::PackedCurves::Budget = 256 * 1024;  // of decoded animations not in use just now
    ChangeThreadPriority(GetThreadId(), ThreadPriority);
    ps2::InitScreen();
    ps2::oom::Init();
    // A save keeps one copy of what it writes, and a failed one is undone in memory.
    static const SimsSimulation::AtomicSaveCommitter::Transaction saves{ps2::store::Begin, ps2::store::Commit,
                                                                        ps2::store::Rollback};
    SimsSimulation::AtomicSaveCommitter::InPlace = &saves;
    SimsSimulation::SimulationServer::SlotCopies = false;
    // Cheapest to get back first.
    ps2::oom::Add("disc cache", ps2::DropCacheBlocks);
    ps2::oom::Add("decoded animations", SimsEngine::Formats::PackedCurves::ReleaseDecoded);
    ps2::oom::Add("decoded art", SimsSimulation::SceneExporter::ReleaseDecodedArt);
    Report("start");

    const bool disc = argc > 0 && std::strncmp(argv[0], "cdrom", 5) == 0;
    if (disc && !ps2::MountDisc()) std::printf("error: the disc's file index could not be read\n");
    ps2::overlay::Init(disc ? "cdrom0:\\OVL.BIN;1" : "host:ovl.bin");
    SimsSDL::LiveOptions options;
    options.Game = disc ? "pak:/game" : argc > 1 ? argv[1] : "host:game";
    options.Workspace = disc ? "pak:/work" : argc > 2 ? argv[2] : "host:work";
    options.DataRoot = options.Workspace;
    options.House = argc > 3 ? std::atoi(argv[3]) : SIMS_START_HOUSE;
    options.Speed = 1;
    // No thread for the simulation: each frame steps it for a while (30 ms) and reads the world.
    options.InlineBudget = 0.030;
    try {
        MakeBusyArt(options.Game);
    } catch (const std::exception& error) {
        std::printf("no art for the loading box: %s\n", error.what());
    }
    // A first picture, shown while the game loads.
    ps2::ShowBusy();
    try {
        Run(options, disc);
    } catch (const std::exception& error) {
        std::printf("error: %s\n", error.what());
        Report("failed");
        ps2::oom::Stop();
    }
    SleepThread();
    return 0;
}
