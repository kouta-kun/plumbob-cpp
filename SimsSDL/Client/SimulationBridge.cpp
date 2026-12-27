#include "SimsSDL/Client/SimulationBridge.hpp"

#include <filesystem>
#include <limits>
#include <ostream>
#include <streambuf>
#include <utility>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "SimsSimulation/InMemorySessionAssets.hpp"
#include "SimsSimulation/Neighborhoods.hpp"
#include "SimsSimulation/ProfileBootstrap.hpp"
#include "SimsSimulation/SimulationServer.hpp"

namespace SimsSDL {

namespace {

using Exported = SimsSimulation::SceneExporter;

std::optional<LotScene::ZoomImage> ToZoomImage(const std::optional<Exported::ZoomImage>& z) {
    if (!z) return std::nullopt;
    return LotScene::ZoomImage{z->Texture, z->X, z->Y, z->Width, z->Height, z->DepthTexture};
}

SceneLighting ToLighting(const SimsSimulation::SceneLighting::State& state) {
    SceneLighting lighting;
    lighting.Outside = {state.Outside.R, state.Outside.G, state.Outside.B};
    for (const auto& r : state.Rooms)
        lighting.Rooms.push_back({r.Id, r.Outside, r.Ambient, r.Daylight, r.R, r.G, r.B});
    lighting.Minutes = state.Minutes;
    lighting.Phase = state.Phase;
    if (state.Lights) {
        lighting.Lights.emplace();
        for (const auto& l : *state.Lights)
            lighting.Lights->push_back({l.X, l.Y, l.Toward, l.Strength, l.Level, l.Fire});
    }
    if (state.Windows) {
        lighting.Windows.emplace();
        for (const auto& w : *state.Windows) lighting.Windows->push_back({w.X, w.Y, w.Level, w.Side});
    }
    lighting.Backdrop = SceneLighting::RGB{state.Backdrop.R, state.Backdrop.G, state.Backdrop.B};
    return lighting;
}

LotScene::Sprite ToSprite(const Exported::SceneSprite& s) {
    LotScene::Sprite sprite;
    sprite.Texture = s.Texture;
    sprite.X = s.X;
    sprite.Y = s.Y;
    sprite.Width = static_cast<float>(s.Width);
    sprite.Height = static_cast<float>(s.Height);
    sprite.Flip = s.Flip;
    if (s.ObjectID != 0) sprite.ObjectID = s.ObjectID;
    sprite.Depth = s.Depth;
    sprite.Layer = s.Layer;
    sprite.DepthTexture = s.DepthTexture;
    sprite.DepthNear = s.DepthNear;
    sprite.DepthFar = s.DepthFar;
    if (s.Wall) {
        const auto& w = *s.Wall;
        sprite.Wall = LotScene::WallSide{w.Cut, w.X, w.Y, w.Level, w.Direction, w.Edge, w.Side};
    }
    sprite.Level = s.Level;
    sprite.Room = s.Room;
    if (s.Junction) {
        const auto& j = *s.Junction;
        sprite.Junction = LotScene::WallJunction{j.X, j.Y, j.Level, j.Flags, j.Frame, j.Down, j.Roofed};
    }
    if (s.ArchitectureDepth) {
        const auto& d = *s.ArchitectureDepth;
        sprite.ArchitectureDepth = LotScene::WallDepth{d.X, d.Y, d.Level, d.Configuration};
    }
    sprite.Near = ToZoomImage(s.Near);
    sprite.Far = ToZoomImage(s.Far);
    sprite.HideAtFarZoom = s.HideAtFarZoom;
    sprite.DynamicShadow = s.DynamicShadow;
    sprite.Shadow = s.Shadow;
    sprite.ShadowBrightness = s.ShadowBrightness;
    sprite.FloorShadow = ToZoomImage(s.FloorShadow);
    sprite.FloorShadowNear = ToZoomImage(s.FloorShadowNear);
    sprite.FloorShadowFar = ToZoomImage(s.FloorShadowFar);
    return sprite;
}

// Copies out of the server's buffers, which it reuses for the next frame.
SceneAnimation ToAnimation(const Exported::DirectAnimationFrame& frame) {
    SceneAnimation animation;
    animation.BaseRevision = frame.BaseRevision;
    animation.Sequence = frame.Sequence;
    animation.TextureStart = frame.TextureStart;
    if (frame.Lighting) animation.Lighting = ToLighting(*frame.Lighting);
    for (const auto& t : frame.Textures) {
        LotScene::Texture texture{t.File, t.StoredWidth(), t.StoredHeight(), std::nullopt};
        if (!t.Encoding.empty()) texture.Encoding = t.Encoding;
        animation.Textures.push_back(std::move(texture));
    }
    animation.Sprites.reserve(frame.Sprites.size());
    for (const auto& sprite : frame.Sprites) animation.Sprites.push_back(ToSprite(sprite));
    animation.Meshes.reserve(frame.Meshes.size());
    for (const auto& m : frame.Meshes) {
        LotScene::Mesh mesh;
        mesh.Texture = m.Texture;
        mesh.ObjectID = m.ObjectID;
        mesh.Room = m.Room;
        mesh.Level = m.Level;
        mesh.FloorShadow = ToZoomImage(m.FloorShadow);
        mesh.FloorShadowNear = ToZoomImage(m.FloorShadowNear);
        mesh.FloorShadowFar = ToZoomImage(m.FloorShadowFar);
        mesh.Depth = m.Depth;
        mesh.Vertices.reserve(m.Vertices.size());
        for (const auto& v : m.Vertices)
            mesh.Vertices.push_back({v.X + m.ShiftX, v.Y + m.ShiftY, v.Z, v.U, v.V, v.Nx, v.Ny, v.Nz});
        mesh.Tint = m.Tint;
        mesh.Indicator = m.Indicator;
        animation.Meshes.push_back(std::move(mesh));
    }
    for (const auto& r : frame.CensorRects) animation.CensorRects.push_back({r.X, r.Y, r.Width, r.Height, r.Depth});
    animation.NonInteractiveObjectIds = frame.NonInteractiveObjectIds;
    return animation;
}

}  // namespace

// Collects what the server writes, one message a line.
class SimulationBridge::LineSink : public std::streambuf {
public:
    std::vector<std::string> Take() {
        std::lock_guard lock(sync_);
        return std::exchange(lines_, {});
    }
    void Add(std::string line) {
        std::lock_guard lock(sync_);
        lines_.push_back(std::move(line));
    }

protected:
    int_type overflow(int_type value) override {
        if (value != traits_type::eof()) Append(std::string_view(reinterpret_cast<const char*>(&value), 1));
        return traits_type::not_eof(value);
    }
    std::streamsize xsputn(const char* text, std::streamsize count) override {
        Append(std::string_view(text, static_cast<std::size_t>(count)));
        return count;
    }

private:
    void Append(std::string_view text) {
        for (std::size_t end = text.find('\n'); end != std::string_view::npos; end = text.find('\n')) {
            partial_.append(text.substr(0, end));
            Add(std::exchange(partial_, {}));
            text.remove_prefix(end + 1);
        }
        partial_.append(text);
    }

    std::string partial_;  // touched by the server thread only
    std::mutex sync_;
    std::vector<std::string> lines_;
};

SimulationBridge::SimulationBridge(std::string workspace, std::string dataRoot, std::string profileId,
                                   int neighborhood)
    : workspace_(std::move(workspace)),
      dataRoot_(std::move(dataRoot)),
      profileId_(std::move(profileId)),
      neighborhood_(neighborhood) {
    SimsSimulation::ProfileBootstrap::ValidateProfileId(profileId_);
    session_ = dataRoot_ + "/runtime/sessions/" + Base::NewGuidN();
}

SimulationBridge::~SimulationBridge() { Close(); }

void SimulationBridge::Start(const std::string& game, int house) {
    Close();
    std::filesystem::create_directories(session_);
    SimsSimulation::InMemorySessionAssets::EnableRoot(session_);
    input_ = std::make_shared<SimsSimulation::LineChannel>();
    sink_ = std::make_unique<LineSink>();
    thread_ = std::thread([this, game, house, input = input_] {
        try {
            const auto profile = dataRoot_ + "/runtime/profiles/" + profileId_;
            SimsSimulation::Neighborhoods::SetCurrent(neighborhood_);
            SimsSimulation::ProfileBootstrap::EnsureNeighborhoodImported(game, profile, neighborhood_);
            if (!Base::FileExists(SimsSimulation::Neighborhoods::UserData(profile) + "/Neighborhood.iff"))
                throw Base::InvalidOperationException("Neighborhood " + std::to_string(neighborhood_) +
                                                      " is not installed in this profile");

            output_ = std::make_unique<std::ostream>(sink_.get());
            SimsSimulation::SimulationServer::DefaultVoxelMap = false;  // the C++ renderer has no voxel map pass yet
            auto server = SimsSimulation::SimulationServer::Load(game, session_, profile,
                                                                 static_cast<std::int16_t>(house), *output_, 1, game);
            server->DirectAnimationSink = [this](const Exported::DirectAnimationFrame& frame) {
                auto animation = ToAnimation(frame);
                std::lock_guard lock(animationSync_);
                animation_ = std::move(animation);
                animationSent_ = std::chrono::steady_clock::now();
                animationWaiting_ = true;
            };
            server->DirectAnimationReady = [this] {
                std::lock_guard lock(animationSync_);
                return !animationWaiting_ ||
                       std::chrono::steady_clock::now() - animationSent_ >= std::chrono::milliseconds(250);
            };
            if (budget_ > 0) {
                server->DirectClient = true;
                server->Begin(input);
                server_ = std::move(server);
                loaded_ = true;
                return;
            }
            server->Run(input);
        } catch (const std::exception& error) {
            sink_->Add(Base::Json::Object({{"type", "error"}, {"error", std::string(error.what())}}).ToString());
        }
        input->Complete();
    });
}

std::string SimulationBridge::Send(const std::string& operation, Base::Json parameters) {
    auto id = std::to_string(++sequence_);
    parameters.Set("op", operation);
    parameters.Set("id", id);
    unsent_.push_back(parameters.ToString());
    Flush();
    return id;
}

void SimulationBridge::Flush() {
    while (input_ && !unsent_.empty() && input_->TryWrite(unsent_.front())) unsent_.pop_front();
}

SimsSimulation::SimulationServer* SimulationBridge::Server() {
    if (!loaded_) return nullptr;
    if (thread_.joinable()) thread_.join();  // frees the loader's stack
    return server_.get();
}

void SimulationBridge::Step(double budget) {
    if (!Server()) return;
    try {
        if (server_->Step(budget)) return;
        server_->End();
    } catch (const std::exception& error) {
        sink_->Add(Base::Json::Object({{"type", "error"}, {"error", std::string(error.what())}}).ToString());
    }
    input_->Complete();
    loaded_ = false;
    server_.reset();
}

std::vector<Base::Json> SimulationBridge::Poll() {
    Flush();
    if (budget_ > 0) Step(budget_);
    std::vector<Base::Json> messages;
    if (sink_)
        for (const auto& line : sink_->Take()) messages.push_back(Base::Json::Parse(line));
    return messages;
}

std::optional<SceneAnimation> SimulationBridge::TakeAnimation() {
    std::lock_guard lock(animationSync_);
    animationWaiting_ = false;
    return std::exchange(animation_, std::nullopt);
}

void SimulationBridge::Close() {
    if (!input_) return;
    if (budget_ > 0 && thread_.joinable()) thread_.join();
    Send("quit");
    if (budget_ > 0) {
        // Everything asked before "quit" (a save among it) is still done.
        while (server_) {
            Step(std::numeric_limits<double>::infinity());
            Flush();
        }
    } else {
        Flush();
        input_->Complete();
        thread_.join();
    }
    loaded_ = false;
    server_.reset();
    output_.reset();
    unsent_.clear();
    input_.reset();
    animation_.reset();
    animationWaiting_ = false;
    SimsSimulation::InMemorySessionAssets::DisableAndClearRoot(session_);
    std::error_code ignored;
    std::filesystem::remove_all(session_, ignored);
}

}  // namespace SimsSDL
