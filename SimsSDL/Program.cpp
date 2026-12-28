// Program.cs: the game in a window, from the neighborhood screen or from a house, or an exported lot, either in a window that can be panned and zoomed or,
// with --png, as a still picture.
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_opengl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <malloc.h>
#include <thread>
#include <memory>
#include <optional>
#include <string>

#include "Base/File.hpp"
#include "Base/MemMark.hpp"
#include "SimsSDL/Client/SaveManager.hpp"
#include "SimsSDL/Core/PngCodec.hpp"
#include "SimsSDL/InputScript.hpp"
#include "SimsSDL/LiveController.hpp"
#include "SimsSDL/GL1.hpp"
#include "SimsSDL/Gamepad.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/SceneExporter.hpp"
#include "SimsSDL/LotRenderer.hpp"

namespace {

constexpr const char* Usage =
    "usage: SimsSDL --scene <scene.json> [--png <out.png>] [--width 1160] [--height 820]\n"
    "               [--zoom far|medium|near|closer|closest] [--scale 2] [--no-lighting] [--no-ambient]\n"
    "       SimsSDL --game <dir> --workspace <dir> [--house <n>] [--data-root <dir>] [--profile player]\n"
    "               [--neighborhood 1] [--speed 0..3] [--script <file>] [--answer-dialogs]\n"
    "               [--no-edgescroll] [--gl1 [--depth-bits 16|24] [--gl1-report]]\n"
    "               [--no-autocenter] [--inline <milliseconds of simulation a frame>],\n"
    "               and the options above\n";

struct Options {
    std::string Scene, Png;
    int Width = 1160, Height = 820;
    SimsSDL::LotZoom Zoom = SimsSDL::LotZoom::Medium;
    std::optional<float> Scale;  // a window picks one from its size; a picture uses 2
    bool Lighting = true, Ambient = true;
    SimsSDL::LiveOptions Live;
    std::string Script;
#ifdef SIMS_GLES1
    bool GL1 = true;  // the only renderer of an ES 1.1 build
#else
    bool GL1 = false;  // fixed-function OpenGL 1.1 renderer (GL1.hpp)
#endif
    int DepthBits = 24;
    bool Report = false;  // print the GL1 figures on exit
};

SimsSDL::LotZoom ParseZoom(const std::string& name) {
    using SimsSDL::LotZoom;
    if (name == "farthest") return LotZoom::Farthest;
    if (name == "far") return LotZoom::Far;
    if (name == "medium") return LotZoom::Medium;
    if (name == "near") return LotZoom::Near;
    if (name == "closer") return LotZoom::Closer;
    if (name == "closest") return LotZoom::Closest;
    throw Base::ArgumentException("unknown zoom: " + name);
}

Options Parse(int argc, char** argv) {
    Options options;
    bool explicitNeighborhood = false;
    for (int i = 1; i < argc; i++) {
        const std::string name = argv[i];
        const auto value = [&]() -> std::string {
            if (++i >= argc) throw Base::ArgumentException("missing value for " + name);
            return argv[i];
        };
        if (name == "--scene") options.Scene = value();
        else if (name == "--png") options.Png = value();
        else if (name == "--width") options.Width = std::stoi(value());
        else if (name == "--height") options.Height = std::stoi(value());
        else if (name == "--zoom") options.Zoom = ParseZoom(value());
        else if (name == "--scale") options.Scale = std::stof(value());
        else if (name == "--no-lighting") options.Lighting = false;
        else if (name == "--no-ambient") options.Ambient = false;
        else if (name == "--game") options.Live.Game = value();
        else if (name == "--workspace") options.Live.Workspace = value();
        else if (name == "--data-root") options.Live.DataRoot = value();
        else if (name == "--profile") options.Live.Profile = value();
        else if (name == "--neighborhood") {
            options.Live.Neighborhood = std::stoi(value());
            explicitNeighborhood = true;
        }
        else if (name == "--house") options.Live.House = std::stoi(value());
        else if (name == "--speed") options.Live.Speed = std::stoi(value());
        else if (name == "--inline") options.Live.InlineBudget = std::stod(value()) / 1000.0;
        else if (name == "--script") options.Script = value();
        else if (name == "--answer-dialogs") options.Live.AnswerDialogs = true;
        else if (name == "--no-edgescroll") options.Live.EdgeScroll = false;
        else if (name == "--no-autocenter") options.Live.AutoCenter = false;
        else if (name == "--gl1") options.GL1 = true;
        else if (name == "--depth-bits") options.DepthBits = std::stoi(value());
        else if (name == "--gl1-report") options.Report = options.GL1 = true;
        else throw Base::ArgumentException("unknown argument: " + name);
    }
    if (options.Live.House > 0 || !options.Live.Game.empty()) {
        if (options.Live.Game.empty() || options.Live.Workspace.empty())
            throw Base::ArgumentException("the game needs --game and --workspace");
        if (options.Live.DataRoot.empty()) options.Live.DataRoot = options.Live.Workspace;
        if (!options.Scene.empty() || !options.Png.empty())
            throw Base::ArgumentException("--game does not go with --scene or --png");
        // The neighborhood last played, unless something asks for a particular one.
        if (!explicitNeighborhood && options.Script.empty() && options.Live.House == 0)
            options.Live.Neighborhood = SimsSDL::SaveManager::ResolveStoredNeighborhood(
                options.Live.DataRoot, options.Live.Profile, options.Live.Neighborhood, options.Live.Game);
    } else if (options.Scene.empty()) {
        throw Base::ArgumentException("--scene or --game is required");
    } else if (!options.Script.empty()) {
        throw Base::ArgumentException("--script needs --game");
    }
    return options;
}

struct RenderTargets {
    int Width, Height;
    SimsSDL::GPUTexturePtr Color, Depth, MsaaColor, MsaaDepth;

    RenderTargets(SimsSDL::GPUContext& gpu, int width, int height) : Width(width), Height(height) {
        using SimsSDL::GPUContext;
        Color = gpu.MakeTexture(width, height, GPUContext::ColorFormat,
                                SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
        Depth = gpu.MakeTexture(width, height, GPUContext::DepthFormat,
                                SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
        if (gpu.PreferredSampleCount > SDL_GPU_SAMPLECOUNT_1) {
            MsaaColor = gpu.MakeTexture(width, height, GPUContext::ColorFormat, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 1,
                                        gpu.PreferredSampleCount);
            MsaaDepth = gpu.MakeTexture(width, height, GPUContext::DepthFormat,
                                        SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, 1, gpu.PreferredSampleCount);
        }
    }

    void Encode(SimsSDL::LotRenderer& renderer, SDL_GPUCommandBuffer* command) const {
        renderer.Encode(command, *Color, *Depth, MsaaColor.get(), MsaaDepth.get());
    }
};

// A window with an OpenGL context for the GL1 renderer; hidden for a still picture.
struct GLWindow {
    SDL_Window* Handle = nullptr;
    SDL_GLContext Context = nullptr;
    GLWindow(int width, int height, int depthBits, bool hidden) {
#ifdef SIMS_GLES1
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 1);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#else
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
#endif
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, depthBits);
        SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        Handle = SDL_CreateWindow("Plumbob Engine (GL1)", width, height,
                                  SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | (hidden ? SDL_WINDOW_HIDDEN : 0u));
        if (!Handle) throw SimsSDL::SDLError("SDL_CreateWindow");
        Context = SDL_GL_CreateContext(Handle);
        if (!Context) throw SimsSDL::SDLError("SDL_GL_CreateContext");
        SDL_GL_SetSwapInterval(hidden ? 0 : 1);
    }
    ~GLWindow() {
        if (Context) SDL_GL_DestroyContext(Context);
        if (Handle) SDL_DestroyWindow(Handle);
    }
    GLWindow(const GLWindow&) = delete;
    GLWindow& operator=(const GLWindow&) = delete;
};

void RenderPng(const Options& options) {
    std::unique_ptr<GLWindow> glWindow;
    if (options.GL1) glWindow = std::make_unique<GLWindow>(options.Width, options.Height, options.DepthBits, true);
    SimsSDL::GPUContext gpu({}, options.GL1);
    SimsSDL::LotRenderer renderer(gpu);
    renderer.UIScale = options.Scale.value_or(2.0f);
    renderer.SetZoom(options.Zoom);
    renderer.LightingEnabled = options.Lighting;
    renderer.AmbientEnabled = options.Ambient;
    renderer.LoadScene(options.Scene);

    const RenderTargets targets(gpu, options.Width, options.Height);

    if (options.GL1) {
        SimsSDL::GL1::BeginFrame();
        targets.Encode(renderer, nullptr);
        SimsSDL::GL1::EndFrame();
#ifdef SIMS_HAS_GL1
        glFinish();
#endif
        if (options.Report) SimsSDL::GL1::PrintReport(stderr, options.Width, options.Height);
    } else {
    auto* command = SDL_AcquireGPUCommandBuffer(gpu.Device());
    if (!command) throw SimsSDL::SDLError("SDL_AcquireGPUCommandBuffer");
    targets.Encode(renderer, command);
    if (!SDL_SubmitGPUCommandBuffer(command)) throw SimsSDL::SDLError("SDL_SubmitGPUCommandBuffer");
    }

    Base::WriteAllBytes(options.Png,
                        SimsSDL::PNGEncoder::Encode(gpu.ReadPixels(*targets.Color), options.Width, options.Height));
}

float EffectiveDisplayScale(SDL_Window* window) {
    auto display = SDL_GetDisplayForWindow(window);
    if (!display) display = SDL_GetPrimaryDisplay();
    const float content = display ? SDL_GetDisplayContentScale(display) : 1.0f;
    return std::max({1.0f, SDL_GetWindowPixelDensity(window), content});
}

bool IsToggleFullscreenShortcut(SDL_Keycode key, SDL_Keymod mods) {
    if (key != SDLK_RETURN && key != SDLK_KP_ENTER) return false;
    const bool leftAltOnly = (mods & SDL_KMOD_LALT) && !(mods & (SDL_KMOD_CTRL | SDL_KMOD_SHIFT | SDL_KMOD_GUI));
    const bool rightAlt = (mods & SDL_KMOD_RALT) && !(mods & (SDL_KMOD_SHIFT | SDL_KMOD_GUI));
    return leftAltOnly || rightAlt;
}

SDL_Window* CreateGameWindow(int width, int height) {
    auto* window = SDL_CreateWindow("Plumbob Engine", width, height,
                                    SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) throw SimsSDL::SDLError("SDL_CreateWindow");
    return window;
}

// Owns a window that the GPUContext has already claimed.
struct Window {
    SDL_Window* Handle;
    SDL_GPUDevice* Device;

    Window(SDL_GPUDevice* device, SDL_Window* handle) : Handle(handle), Device(device) {
        if (SDL_WindowSupportsGPUSwapchainComposition(Device, Handle, SDL_GPU_SWAPCHAINCOMPOSITION_SDR_LINEAR))
            SDL_SetGPUSwapchainParameters(Device, Handle, SDL_GPU_SWAPCHAINCOMPOSITION_SDR_LINEAR,
                                          SDL_GPU_PRESENTMODE_VSYNC);
    }
    ~Window() {
        SDL_WaitForGPUIdle(Device);
        SDL_ReleaseWindowFromGPUDevice(Device, Handle);
        SDL_DestroyWindow(Handle);
    }
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;
};

void RunWindow(const Options& options) {
    using SimsSDL::LotZoom;
    constexpr std::array<LotZoom, 6> Zooms{LotZoom::Farthest, LotZoom::Far,    LotZoom::Medium,
                                           LotZoom::Near,     LotZoom::Closer, LotZoom::Closest};
    constexpr double BackgroundFrameSeconds = 1.0 / 30.0;
    long long glFrames = 0, sceneFrames = 0;  // frames drawn, and of those with a lot loaded
    int lastW = 0, lastH = 0;
    Base::MemMark("RunWindow begin");

    std::unique_ptr<GLWindow> glWindow;
    if (options.GL1) glWindow = std::make_unique<GLWindow>(options.Width, options.Height, options.DepthBits, false);
    Base::MemMark("GL window created");
    SDL_Window* gameWindow = options.GL1 ? nullptr : CreateGameWindow(options.Width, options.Height);
    SimsSDL::GPUContext gpu({}, options.GL1, gameWindow);
    Base::MemMark("GPU context created");
    // Made anew for each house or map.
    std::unique_ptr<SimsSDL::LotRenderer> lot;
    const auto makeRenderer = [&](LotZoom zoom) {
        lot = std::make_unique<SimsSDL::LotRenderer>(gpu);
        lot->SetZoom(zoom);
        lot->LightingEnabled = options.Lighting;
        lot->AmbientEnabled = options.Ambient;
    };
    makeRenderer(options.Zoom);
    if (options.Live.Game.empty()) lot->LoadScene(options.Scene);

    std::unique_ptr<Window> sdlWindow;
    if (!options.GL1) sdlWindow = std::make_unique<Window>(gpu.Device(), gameWindow);
    struct WindowRef {
        SDL_Window* Handle;
    } const window{options.GL1 ? glWindow->Handle : sdlWindow->Handle};
    std::unique_ptr<RenderTargets> targets;
    float chosenScale = options.Scale.value_or(0.0f);  // 0: from the window's size
    bool running = true, dragging = false, leftDown = false, windowCloseRequested = false;
    Uint64 lastFrame = SDL_GetTicksNS();
    std::unique_ptr<SimsSDL::InputScript> script;
    if (!options.Script.empty()) script = std::make_unique<SimsSDL::InputScript>(options.Script);
    std::unique_ptr<SimsSDL::LiveController> live;
    SimsSDL::Gamepad pad;
    const auto startLive = [&](const SimsSDL::LiveOptions& with) {
        live = std::make_unique<SimsSDL::LiveController>(*lot, with);
        live->WarpPointer = [&window, &pad](Base::Vector2 at) {
            pad.Pointer = at;
            const float density = std::max(SDL_GetWindowPixelDensity(window.Handle), 0.01f);
            SDL_WarpMouseInWindow(window.Handle, at.X / density, at.Y / density);
        };
        // The options panel's UI scale and fullscreen switch.
        live->UIScaleChangeRequested = [&chosenScale](std::optional<float> scale) { chosenScale = scale.value_or(0.0f); };
        live->FullscreenChangeRequested = [&window](bool on) { SDL_SetWindowFullscreen(window.Handle, on); };
        if (!options.Scale && live->PlayOptions().UIScale) chosenScale = *live->PlayOptions().UIScale;
    };
    Base::MemMark("before live controller");
    if (!options.Live.Game.empty()) startLive(options.Live);
    Base::MemMark("live controller started");

    const auto moveBy = [&](Base::Vector2 delta) { lot->SetPan(lot->Pan() + delta); };
    const auto onKey = [&](const SDL_KeyboardEvent& key) {
        auto& renderer = *lot;
        if (IsToggleFullscreenShortcut(key.key, key.mod)) {
            if (!key.repeat) {
                const bool on = !(SDL_GetWindowFlags(window.Handle) & SDL_WINDOW_FULLSCREEN);
                SDL_SetWindowFullscreen(window.Handle, on);
                if (live) live->SyncFullscreenFromWindow(on, true);
            }
            return;
        }
        if (live && !(SDL_GetModState() & (SDL_KMOD_GUI | SDL_KMOD_CTRL)) &&
            live->HandleKeyDown(key.key, (SDL_GetModState() & SDL_KMOD_SHIFT) != 0))
            return;
        if (SDL_GetModState() & (SDL_KMOD_GUI | SDL_KMOD_CTRL)) {
            const auto step = [&](float by) {
                chosenScale = std::nearbyint(std::clamp(renderer.UIScale + by, 0.75f, 3.5f) * 100.0f) / 100.0f;
                if (live) live->SyncUIScaleFromShortcut(chosenScale, chosenScale);
            };
            if (key.key == SDLK_MINUS || key.key == SDLK_KP_MINUS) return step(-0.15f);
            if (key.key == SDLK_EQUALS || key.key == SDLK_PLUS || key.key == SDLK_KP_PLUS) return step(0.15f);
            if (key.key == SDLK_0 || key.key == SDLK_KP_0) {
                chosenScale = 0.0f;
                if (live) live->SyncUIScaleFromShortcut(std::nullopt, renderer.UIScale);
                return;
            }
        }
        // With a game running Escape must not drop what has not been saved.
        if (key.key == SDLK_ESCAPE && !live) running = false;
    };

    while (running) {
        if (live && live->Next()) {
            const auto next = *live->Next();
            const auto zoom = lot->Zoom();
            const float scale = lot->UIScale;
            live.reset();
            makeRenderer(zoom);
            lot->UIScale = scale;
            startLive(next);
        }
        auto& renderer = *lot;
        const auto flags = SDL_GetWindowFlags(window.Handle);
        if (!script && ((flags & SDL_WINDOW_OCCLUDED) || !(flags & SDL_WINDOW_INPUT_FOCUS))) {
            const double remaining = BackgroundFrameSeconds - (SDL_GetTicksNS() - lastFrame) * 1e-9;
            if (remaining >= 0.001) SDL_Delay(static_cast<Uint32>(remaining * 1000.0));
        }
        // A script counts frames, so they must not run faster than a screen would show them.
        if (script) {
            const Uint64 next = lastFrame + SDL_NS_PER_SECOND / 60, at = SDL_GetTicksNS();
            if (at < next) SDL_DelayNS(next - at);
        }
        const Uint64 now = SDL_GetTicksNS();
        const double dt = std::clamp((now - lastFrame) * 1e-9, 0.0, 0.1);
        lastFrame = now;
        const float density = std::max(SDL_GetWindowPixelDensity(window.Handle), 0.01f);

        if (live && live->AcceptsText() != SDL_TextInputActive(window.Handle)) {
            if (live->AcceptsText())
                SDL_StartTextInput(window.Handle);
            else
                SDL_StopTextInput(window.Handle);
        }

        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (script && event.type != SDL_EVENT_QUIT && event.type != SDL_EVENT_WINDOW_CLOSE_REQUESTED) continue;
            pad.Handle(event, live.get());
            switch (event.type) {
                case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                    if (live) {
                        windowCloseRequested = true;
                        live->ConfirmQuit();
                    } else {
                        running = false;
                    }
                    break;
                // SDL follows the closing of the last window with this; by itself it is a signal to stop.
                case SDL_EVENT_QUIT:
                    if (windowCloseRequested)
                        windowCloseRequested = false;
                    else
                        running = false;
                    break;
                case SDL_EVENT_WINDOW_FOCUS_GAINED:
                    if (live) live->SetWindowActive(true);
                    break;
                case SDL_EVENT_KEY_DOWN: onKey(event.key); break;
                case SDL_EVENT_TEXT_INPUT:
                    if (live) live->TextInput(event.text.text);
                    break;
                case SDL_EVENT_MOUSE_WHEEL: {
                    const auto at = std::find(Zooms.begin(), Zooms.end(), renderer.Zoom()) - Zooms.begin();
                    const int delta = event.wheel.y > 0 ? 1 : event.wheel.y < 0 ? -1 : 0;
                    if (live && live->Wheel(Base::Vector2{event.wheel.mouse_x, event.wheel.mouse_y} * density, delta))
                        break;
                    renderer.SetZoom(Zooms[static_cast<std::size_t>(std::clamp<long>(at + delta, 0, 5))], false);
                    break;
                }
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                case SDL_EVENT_MOUSE_BUTTON_UP:
                    if (live && event.button.button == SDL_BUTTON_RIGHT) {
                        const auto at = Base::Vector2{event.button.x, event.button.y} * density;
                        if (event.button.down)
                            live->RightDown(at);
                        else
                            live->RightUp(at);
                    } else if (live && event.button.button == SDL_BUTTON_LEFT) {
                        const auto at = Base::Vector2{event.button.x, event.button.y} * density;
                        leftDown = event.button.down;
                        if (event.button.down) {
                            live->Hover(at);
                            live->Press(at);
                        } else {
                            live->Release(at);
                        }
                    } else if (event.button.button == SDL_BUTTON_MIDDLE || event.button.button == SDL_BUTTON_RIGHT) {
                        dragging = event.button.down;
                    }
                    break;
                case SDL_EVENT_MOUSE_MOTION:
                    if (dragging) moveBy(Base::Vector2{event.motion.xrel, event.motion.yrel} * density);
                    if (live) {
                        const auto at = Base::Vector2{event.motion.x, event.motion.y} * density;
                        if (leftDown && live->PrimaryGesture()) {
                            live->Drag(at);
                        } else {
                            live->RightMove(at);
                            live->Hover(at);
                        }
                    }
                    break;
                case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                case SDL_EVENT_WINDOW_FOCUS_LOST:
                    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST && live) live->SetWindowActive(false);
                    dragging = false;
                    leftDown = false;
                    if (live) live->Leave();
                    break;
                default: break;
            }
        }

        const bool* keys = SDL_GetKeyboardState(nullptr);
        Base::Vector2 arrows{static_cast<float>(keys[SDL_SCANCODE_LEFT]) - keys[SDL_SCANCODE_RIGHT],
                             static_cast<float>(keys[SDL_SCANCODE_UP]) - keys[SDL_SCANCODE_DOWN]};
        if ((arrows.X != 0.0f || arrows.Y != 0.0f) && !(live && (SDL_GetModState() & SDL_KMOD_SHIFT))) {
            if (arrows.X != 0.0f && arrows.Y != 0.0f) arrows = arrows * 0.70710678f;
            const auto seconds = static_cast<float>(std::min(dt, 0.05));
            moveBy(arrows * (520.0f * std::max(1.0f, renderer.UIScale) * seconds));
        }
        renderer.StepSmoothZoom(dt);
        if (pad.Pad && !script) {
            int pixelWidth = 0, pixelHeight = 0;
            SDL_GetWindowSizeInPixels(window.Handle, &pixelWidth, &pixelHeight);
            const auto scroll = pad.Update(live.get(), static_cast<float>(std::min(dt, 0.05)),
                                           static_cast<float>(pixelWidth), static_cast<float>(pixelHeight),
                                           renderer.UIScale);
            if (scroll.X != 0.0f || scroll.Y != 0.0f) moveBy(scroll);
        }

        std::optional<std::string> shot;
        if (live) {
            int pixelWidth = 0, pixelHeight = 0;
            SDL_GetWindowSizeInPixels(window.Handle, &pixelWidth, &pixelHeight);
            live->Tick({static_cast<float>(pixelWidth), static_cast<float>(pixelHeight)});
            if (script && live->Failed()) throw Base::InvalidOperationException(*live->Failed());
            if (live->QuitRequested()) running = false;
        }
        if (script) {
            int pixelWidth = 0, pixelHeight = 0;
            SDL_GetWindowSizeInPixels(window.Handle, &pixelWidth, &pixelHeight);
            const auto result = script->Step(live.get(), renderer,
                                             {static_cast<float>(pixelWidth), static_cast<float>(pixelHeight)});
            shot = result.Shot;
            if (result.Quit) running = false;
        }

        SDL_GPUCommandBuffer* command = nullptr;
        SDL_GPUTexture* swapchain = nullptr;
        Uint32 width = 0, height = 0;
        if (options.GL1) {
            int pixelWidth = 0, pixelHeight = 0;
            SDL_GetWindowSizeInPixels(window.Handle, &pixelWidth, &pixelHeight);
            width = static_cast<Uint32>(std::max(0, pixelWidth));
            height = static_cast<Uint32>(std::max(0, pixelHeight));
            if (width == 0 || height == 0) {
                SDL_Delay(16);
                continue;
            }
        } else {
            command = SDL_AcquireGPUCommandBuffer(gpu.Device());
            if (!command) throw SimsSDL::SDLError("SDL_AcquireGPUCommandBuffer");
            if (!SDL_WaitAndAcquireGPUSwapchainTexture(command, window.Handle, &swapchain, &width, &height))
                throw SimsSDL::SDLError("SDL_WaitAndAcquireGPUSwapchainTexture");
            if (!swapchain || width == 0 || height == 0) {  // minimised
                SDL_SubmitGPUCommandBuffer(command);
                SDL_Delay(16);
                continue;
            }
        }

        const int w = static_cast<int>(width), h = static_cast<int>(height);
        renderer.UIScale = chosenScale > 0.0f ? chosenScale : SimsSDL::LiveUI::AutomaticUIScale(w, h, EffectiveDisplayScale(window.Handle));
        if (!targets || targets->Width != w || targets->Height != h) targets = std::make_unique<RenderTargets>(gpu, w, h);
        if (live) {
            renderer.Overlay = live->Ui().Draws({static_cast<float>(w), static_cast<float>(h)}, renderer.UIScale,
                                                live->Speed());
            if (script && script->HideUi()) renderer.Overlay.clear();
            if (!renderer.Overlay.empty())
                gpu.BatchingUploads([&] { renderer.UploadOverlay(); }, command);
        }
        if (options.GL1) {
            const bool trace = std::getenv("SIMS_MEM_TRACE") && glFrames >= 48 && glFrames <= 51;
            if (trace) Base::MemMark("frame: before BeginFrame");
            SimsSDL::GL1::BeginFrame();
            if (trace) Base::MemMark("frame: after BeginFrame");
            targets->Encode(renderer, nullptr);
            if (trace) Base::MemMark("frame: after Encode");
            SimsSDL::GL1::EndFrame();
            if (trace) Base::MemMark("frame: after EndFrame");
            if (pad.Pad) SimsSDL::GL1::DrawCursor(pad.Pointer.X, pad.Pointer.Y, w, h);
            if (shot)
                Base::WriteAllBytes(*shot, SimsSDL::PNGEncoder::Encode(gpu.ReadPixels(*targets->Color), w, h));
            SDL_GL_SwapWindow(window.Handle);
            if (trace) Base::MemMark("frame: after swap");
            ++glFrames;
            if (std::getenv("SIMS_MEM_TRACE") && (glFrames <= 3 || glFrames > 40)) {
                char what[64];
                std::snprintf(what, sizeof what, "frame %lld (textures %llu)", static_cast<long long>(glFrames),
                              static_cast<unsigned long long>(SimsSDL::GL1::GetStats().Textures));
                Base::MemMark(what);
            }
            // For heap profiling (the count is of frames with a lot on screen): leave without running destructors, so what is live shows as leaked.
            if (SimsSDL::GL1::GetStats().Textures > 300) sceneFrames++;  // the lot, not the map
            if (const char* at = std::getenv("SIMS_GL1_EXIT_AT_FRAME"); at && sceneFrames == std::atoll(at)) {
                SimsSDL::GL1::PrintReport(stderr, w, h);
                if (std::getenv("SIMS_MEM_TRACE")) malloc_info(0, stderr);
                std::fflush(nullptr);
                std::_Exit(0);
            }
            if (options.Report && glFrames % 300 == 0) SimsSDL::GL1::PrintReport(stderr, w, h);
            lastW = w;
            lastH = h;
            continue;
        }
        targets->Encode(renderer, command);

        SDL_GPUBlitInfo blit{};
        blit.source.texture = targets->Color->Handle;
        blit.source.w = width;
        blit.source.h = height;
        blit.destination.texture = swapchain;
        blit.destination.w = width;
        blit.destination.h = height;
        blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
        blit.filter = SDL_GPU_FILTER_NEAREST;
        SDL_BlitGPUTexture(command, &blit);
        if (!SDL_SubmitGPUCommandBuffer(command)) throw SimsSDL::SDLError("SDL_SubmitGPUCommandBuffer");
        if (shot)
            Base::WriteAllBytes(*shot, SimsSDL::PNGEncoder::Encode(gpu.ReadPixels(*targets->Color), w, h));
    }
    if (options.GL1 && options.Report) SimsSDL::GL1::PrintReport(stderr, lastW, lastH);
    if (script && script->Failed()) throw Base::InvalidOperationException("script failed: " + *script->Failed());
}

}  // namespace

// SIMS_MEM_TRACE=1: print malloc and RSS figures four times a second, to line up heap growth with the log.
static void StartMemTrace() {
    if (!std::getenv("SIMS_MEM_TRACE")) return;
    std::thread([] {
        const auto t0 = std::chrono::steady_clock::now();
        for (;;) {
            const auto m = Base::MallocInfo();
            long rss = 0;
            if (std::FILE* f = std::fopen("/proc/self/statm", "r")) {
                long total = 0;
                if (std::fscanf(f, "%ld %ld", &total, &rss) != 2) rss = 0;
                std::fclose(f);
            }
            const auto assets = SimsSimulation::InMemorySessionAssets::AllTotals();
            std::fprintf(stderr, "MEMTRACE assets %lld entries %.1f MB bytes, %lld payloads\n", assets.Entries,
                         static_cast<double>(assets.Bytes) / 1048576.0, assets.Payloads);
            std::fprintf(stderr, "MEMTRACE %6.2fs inuse %7.1f MB (mmap %6.1f) held %7.1f MB rss %7.1f MB\n",
                         std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(),
                         static_cast<double>(m.uordblks + m.hblkhd) / 1048576.0, static_cast<double>(m.hblkhd) / 1048576.0,
                         static_cast<double>(m.arena + m.hblkhd) / 1048576.0, static_cast<double>(rss) * 4096.0 / 1048576.0);
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    }).detach();
}

int main(int argc, char** argv) {
    SimsSimulation::SceneExporter::NearArt = false;
    SimsSimulation::SceneExporter::FarArt = false;
    SimsSimulation::SceneExporter::SurroundingPlants = false;
    StartMemTrace();
    Options options;
    try {
        options = Parse(argc, argv);
        SimsSDL::GL1::SetDepthBits(options.DepthBits);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n%s", error.what(), Usage);
        return 1;
    }
    try {
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) throw SimsSDL::SDLError("SDL_Init");
        if (options.Png.empty())
            RunWindow(options);
        else
            RenderPng(options);
        SDL_Quit();
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
