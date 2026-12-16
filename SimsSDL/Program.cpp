// Program.cs: so far only `--scene scene.json --png out.png`, a still picture of an exported lot.
#include <SDL3/SDL_main.h>

#include <cstdio>
#include <string>

#include "Base/File.hpp"
#include "SimsSDL/Core/PngCodec.hpp"
#include "SimsSDL/LotRenderer.hpp"

namespace {

constexpr const char* Usage =
    "usage: SimsSDL --scene <scene.json> --png <out.png> [--width 1160] [--height 820]\n"
    "               [--zoom far|medium|near|closer|closest] [--scale 2] [--no-lighting] [--no-ambient]\n";

struct Options {
    std::string Scene, Png;
    int Width = 1160, Height = 820;
    SimsSDL::LotZoom Zoom = SimsSDL::LotZoom::Medium;
    float Scale = 2.0f;
    bool Lighting = true, Ambient = true;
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
        else throw Base::ArgumentException("unknown argument: " + name);
    }
    if (options.Scene.empty() || options.Png.empty()) throw Base::ArgumentException("--scene and --png are required");
    return options;
}

void RenderPng(const Options& options) {
    SimsSDL::GPUContext gpu;
    SimsSDL::LotRenderer renderer(gpu);
    renderer.UIScale = options.Scale;
    renderer.SetZoom(options.Zoom);
    renderer.LightingEnabled = options.Lighting;
    renderer.AmbientEnabled = options.Ambient;
    renderer.LoadScene(options.Scene);

    const auto color = gpu.MakeTexture(options.Width, options.Height, SimsSDL::GPUContext::ColorFormat,
                                       SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    const auto depth = gpu.MakeTexture(options.Width, options.Height, SimsSDL::GPUContext::DepthFormat,
                                       SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    SimsSDL::GPUTexturePtr msaaColor, msaaDepth;
    if (gpu.PreferredSampleCount > SDL_GPU_SAMPLECOUNT_1) {
        msaaColor = gpu.MakeTexture(options.Width, options.Height, SimsSDL::GPUContext::ColorFormat,
                                    SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, 1, gpu.PreferredSampleCount);
        msaaDepth = gpu.MakeTexture(options.Width, options.Height, SimsSDL::GPUContext::DepthFormat,
                                    SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, 1, gpu.PreferredSampleCount);
    }

    auto* command = SDL_AcquireGPUCommandBuffer(gpu.Device());
    if (!command) throw SimsSDL::SDLError("SDL_AcquireGPUCommandBuffer");
    renderer.Encode(command, *color, *depth, msaaColor.get(), msaaDepth.get());
    if (!SDL_SubmitGPUCommandBuffer(command)) throw SimsSDL::SDLError("SDL_SubmitGPUCommandBuffer");

    Base::WriteAllBytes(options.Png,
                        SimsSDL::PNGEncoder::Encode(gpu.ReadPixels(*color), options.Width, options.Height));
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const auto options = Parse(argc, argv);
        if (!SDL_Init(SDL_INIT_VIDEO)) throw SimsSDL::SDLError("SDL_Init");
        RenderPng(options);
        SDL_Quit();
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n%s", error.what(), Usage);
        return 1;
    }
}
